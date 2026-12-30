/* Achievements client and PS1 disc fingerprint tests (system/achievements.c, cd/verify.c).
 *
 * Uses only synthetic ISO images, synthetic memory addresses, synthetic achievement
 * rules, and a local loopback server bound to 127.0.0.1 (XG_HTTP_LOCAL=1). Never
 * contacts any external host and contains no real game conditions or addresses. */
#ifdef _WIN32
#include <process.h>
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET Socket;
#define NO_SOCKET INVALID_SOCKET
#define closeSocket closesocket
#define testPid() ((unsigned long)_getpid())
#else
#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#ifdef XG_PENDING_PROCESS_TEST
#include <sys/wait.h>
#endif
#include <unistd.h>
typedef int Socket;
#define NO_SOCKET (-1)
#define closeSocket close
#define testPid() ((unsigned long)getpid())
#endif

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cd/cd.h"
#include "cd/verify.h"
#include "main/memory.h"
#include "rc_error.h"
#include "rhash/md5.h"
#include "system/achievements.h"
#include "system/arena.h"
#include "system/gauntlet.h"
#include "system/http.h"
#include "system/savestate.h"

static int checks;
static int failures;
#include "test/check.h"

/* ---- Stubs for optional platform hooks (weak in achievements.c) ---- */

static int stubJapanese;
static int stubSchemaReady = 1;
static int stubStateKept;
static int stubArenaPhase = ARENA_PHASE_IDLE;
static int stubVersusPhase = ARENA_PHASE_IDLE;
static int stubArenaMatchPhase = ARENA_PHASE_IDLE;
static int stubGauntletState = PC_GAUNTLET_IDLE;
static int stubGauntletLaunch;
static int stubNetplay;
static int stubSceneReplay;
static int stubDebugMenu;
static int stubPhoto;
static int stubForgetCount;

int cdDiscIsJapanese(void) { return stubJapanese; }
int retailMemReady(char* why, size_t size) {
    if (!stubSchemaReady) {
        if (why != NULL && size > 0) snprintf(why, size, "no schema in test");
        return 0;
    }
    return 1;
}
void retailMemForget(void) { stubForgetCount++; }
int stateKept(void) { return stubStateKept; }
int pcArenaPhase(void) { return stubArenaPhase; }
int pcVersusPhase(int* table, int* config) {
    (void)table;
    (void)config;
    return stubVersusPhase;
}
int pcArenaMatchPhase(int* kind) {
    (void)kind;
    return stubArenaMatchPhase;
}
int pcGauntletState(void) { return stubGauntletState; }
int pcGauntletLaunchActive(void) { return stubGauntletLaunch; }
int netplayActive(void) { return stubNetplay; }
int portSceneReplayActive(void) { return stubSceneReplay; }
int portDebugMenuActive(void) { return stubDebugMenu; }
int photoActive(void) { return stubPhoto; }
const char* releaseVersion(void) { return "2026.12.25.0"; }

/* ---- Synthetic disc image for fingerprint tests ---- */

#define SYNTH_SECTORS 40
static uint8_t synthDisc[SYNTH_SECTORS * CD_RAW_SECTOR];

static void put32le(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

static uint8_t* synthUser(int lba, int mode) {
    uint8_t* raw = synthDisc + lba * CD_RAW_SECTOR;
    raw[15] = (uint8_t)mode;
    raw[18] = 0;
    return mode == 1 ? raw + 16 : raw + 24;
}

static int synthReadRaw(void* ctx, int lba, uint8_t out[CD_RAW_SECTOR]) {
    (void)ctx;
    if (lba < 0 || lba >= SYNTH_SECTORS) return 0;
    memcpy(out, synthDisc + lba * CD_RAW_SECTOR, CD_RAW_SECTOR);
    return 1;
}

static void addDirEntry(uint8_t* dir, unsigned* pos, const char* name, uint32_t lba, uint32_t size) {
    size_t len = strlen(name);
    unsigned recLen = (unsigned)(33 + len + ((len & 1) == 0 ? 1 : 0));
    uint8_t* e = dir + *pos;
    e[0] = (uint8_t)recLen;
    put32le(e + 2, lba);
    put32le(e + 10, size);
    e[32] = (uint8_t)len;
    memcpy(e + 33, name, len);
    *pos += recLen;
}

static void computeExpectedMd5(const char* name, const uint8_t* data, size_t n, char out[33]) {
    md5_state_t md5;
    md5_byte_t digest[16];
    static const char HEX[] = "0123456789abcdef";
    md5_init(&md5);
    md5_append(&md5, (const md5_byte_t*)name, (int)strlen(name));
    md5_append(&md5, data, (int)n);
    md5_finish(&md5, digest);
    for (int i = 0; i < 16; i++) {
        out[2 * i] = HEX[digest[i] >> 4];
        out[2 * i + 1] = HEX[digest[i] & 0x0F];
    }
    out[32] = '\0';
}

static void buildSynthIso(int mode, const char* cnfText, const char* exeIsoName, int psxHeader, uint32_t headerBodySize,
                          uint32_t isoFileSize, uint8_t* expectedExeOut, size_t expectedExeCap) {
    memset(synthDisc, 0, sizeof synthDisc);
    for (int i = 0; i < SYNTH_SECTORS; i++) synthUser(i, mode);

    uint8_t* pvd = synthUser(16, mode);
    pvd[0] = 1;
    memcpy(pvd + 1, "CD001", 5);
    put32le(pvd + 158, 18); /* root directory LBA */
    put32le(pvd + 166, 2048);

    uint8_t* dir = synthUser(18, mode);
    unsigned pos = 0;
    if (cnfText != NULL) {
        size_t cnfLen = strlen(cnfText);
        addDirEntry(dir, &pos, "SYSTEM.CNF;1", 20, (uint32_t)cnfLen);
        memcpy(synthUser(20, mode), cnfText, cnfLen);
    }
    if (exeIsoName != NULL) {
        addDirEntry(dir, &pos, exeIsoName, 22, isoFileSize);
        uint32_t totalSectors = (isoFileSize + 2047u) / 2048u;
        for (uint32_t s = 0; s < totalSectors && 22 + (int)s < SYNTH_SECTORS; s++) {
            uint8_t* u = synthUser(22 + (int)s, mode);
            for (size_t i = 0; i < 2048; i++) u[i] = (uint8_t)((s * 37u + i * 13u + 7u) & 0xFFu);
            if (s == 0 && psxHeader) {
                memcpy(u, "PS-X EXE", 8);
                put32le(u + 28, headerBodySize);
            }
            if (expectedExeOut != NULL && (size_t)s * 2048u < expectedExeCap) {
                size_t copy = expectedExeCap - (size_t)s * 2048u;
                if (copy > 2048) copy = 2048;
                memcpy(expectedExeOut + (size_t)s * 2048u, u, copy);
            }
        }
    }
}

static void testDiscFingerprint(void) {
    uint8_t exeBytes[6144];
    char got[33], expected[33];

    /* 1. Standard Mode 2 Form 1 ISO with SYSTEM.CNF and PS-X EXE whose header size (2048) < ISO size (6144). */
    buildSynthIso(2, "BOOT = cdrom:\\TEST_001.01;1\r\nTCB = 4\r\n", "TEST_001.01;1", 1, 2048, 6144, exeBytes,
                  sizeof exeBytes);
    computeExpectedMd5("TEST_001.01", exeBytes, 2048 + 2048, expected);
    EXPECT(cdFingerprintSectors(synthReadRaw, NULL, SYNTH_SECTORS, got) == 1);
    EXPECTF(strcmp(got, expected) == 0, "standard PS-X EXE: got %s expected %s", got, expected);

    /* 2. Leading backslashes and blank before semicolon produce the identical hash. */
    char gotBlank[33];
    buildSynthIso(2, "  BOOT=cdrom:\\\\TEST_001.01  ;1\n", "TEST_001.01;1", 1, 2048, 6144, NULL, 0);
    EXPECT(cdFingerprintSectors(synthReadRaw, NULL, SYNTH_SECTORS, gotBlank) == 1);
    EXPECTF(strcmp(gotBlank, expected) == 0, "blank/slash parsing: got %s expected %s", gotBlank, expected);

    /* 3. Missing SYSTEM.CNF falls back to PSX.EXE; non-PS-X EXE hashes the whole ISO file size. */
    buildSynthIso(2, NULL, "PSX.EXE;1", 0, 0, 3000, exeBytes, sizeof exeBytes);
    computeExpectedMd5("PSX.EXE", exeBytes, 3000, expected);
    EXPECT(cdFingerprintSectors(synthReadRaw, NULL, SYNTH_SECTORS, got) == 1);
    EXPECTF(strcmp(got, expected) == 0, "PSX.EXE fallback: got %s expected %s", got, expected);

    /* 4. Mode 1 raw sector layout works too. */
    buildSynthIso(1, "BOOT = cdrom:\\MODE1.EXE;1\r\n", "MODE1.EXE;1", 1, 1024, 4096, exeBytes, sizeof exeBytes);
    computeExpectedMd5("MODE1.EXE", exeBytes, 2048 + 1024, expected);
    EXPECT(cdFingerprintSectors(synthReadRaw, NULL, SYNTH_SECTORS, got) == 1);
    EXPECTF(strcmp(got, expected) == 0, "Mode 1 ISO: got %s expected %s", got, expected);

    /* 5. Malformed disc (missing PVD) is refused cleanly. */
    memset(synthDisc, 0, sizeof synthDisc);
    EXPECT(cdFingerprintSectors(synthReadRaw, NULL, SYNTH_SECTORS, got) == 0);
    EXPECT(got[0] == '\0');

    /* 6. cdImageFingerprint on a synthetic raw .bin file on disk. */
    buildSynthIso(2, "BOOT = cdrom:\\DISK_001.02;1\r\n", "DISK_001.02;1", 1, 2048, 4096, exeBytes, sizeof exeBytes);
    computeExpectedMd5("DISK_001.02", exeBytes, 2048 + 2048, expected);
    char binPath[512];
    const char* tmp = SDL_getenv("TMPDIR");
#ifdef _WIN32
    if (tmp == NULL || tmp[0] == '\0') tmp = SDL_getenv("TEMP");
    if (tmp == NULL || tmp[0] == '\0') tmp = SDL_getenv("TMP");
    if (tmp == NULL || tmp[0] == '\0') tmp = ".";
#else
    if (tmp == NULL || tmp[0] == '\0') tmp = "/tmp";
#endif
    snprintf(binPath, sizeof binPath, "%s/xg_ach_synth_%lu_%llu.bin", tmp, testPid(),
             (unsigned long long)SDL_GetPerformanceCounter());
    FILE* fp = fopen(binPath, "wb");
    if (fp != NULL) {
        size_t wrote = fwrite(synthDisc, 1, sizeof synthDisc, fp);
        fclose(fp);
        EXPECT(wrote == sizeof synthDisc);
        EXPECT(cdImageFingerprint(binPath, got) == 1);
        EXPECTF(strcmp(got, expected) == 0, "cdImageFingerprint: got %s expected %s", got, expected);
        remove(binPath);
    }
}

/* ---- Local loopback fake HTTP server (127.0.0.1 only) ---- */

#define FAKE_DISC1_HASH "11111111111111111111111111111111"
#define FAKE_DISC2_HASH "22222222222222222222222222222222"
#define FAKE_UNKNOWN_HASH "99999999999999999999999999999999"

static struct {
    Socket listener;
    int port;
    SDL_Mutex* lock;
    int stallAll;
    int failAwards;
    int expireAwardToken;
    int sessionUnlocked101;
    int totalRequests;
    int badgeRequests;
    int sawRedirectTarget;
    int awardCount;
    int awardAttempts;
    char awardAttemptUsers[32][64];
    uint32_t awardedIds[32];
    int awardedHardcore[32];
    uint32_t awardedOffsets[32];
    char awardedHashes[32][64];
    int startSessionHardcore;
    int sawStartSession;
    int gameIdCalls;
    char lastGameIdHash[64];
    char lastUserAgent[256];
    int sawNonLoopbackOrBadAgent;
    Socket held[8];
    int heldCount;
} S;

static void sendAll(Socket s, const char* data, size_t n) {
    while (n > 0) {
        int sent = (int)send(s, data, (int)n, 0);
        if (sent <= 0) return;
        data += sent;
        n -= (size_t)sent;
    }
}

static void sendJson(Socket s, int status, const char* statusText, const char* json) {
    char head[256];
    size_t len = strlen(json);
    snprintf(head, sizeof head,
             "HTTP/1.1 %d %s\r\nContent-Type: application/json\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n",
             status, statusText, len);
    sendAll(s, head, strlen(head));
    sendAll(s, json, len);
}

static int readHttpRequest(Socket s, char* buf, size_t cap) {
    size_t n = 0, want = 0;
    while (n + 1 < cap && (want == 0 || n < want)) {
        int got = (int)recv(s, buf + n, (int)(cap - 1 - n), 0);
        if (got <= 0) break;
        n += (size_t)got;
        buf[n] = '\0';
        const char* end = strstr(buf, "\r\n\r\n");
        if (end == NULL) continue;
        const char* cl = strstr(buf, "Content-Length: ");
        if (cl == NULL) cl = strstr(buf, "content-length: ");
        want = (size_t)(end + 4 - buf) + (cl != NULL && cl < end ? (size_t)atoi(cl + 16) : 0);
    }
    return n > 0;
}

static int formParam(const char* body, const char* key, char* out, size_t cap) {
    size_t klen = strlen(key);
    const char* p = body;
    while (p != NULL && *p != '\0') {
        if (strncmp(p, key, klen) == 0 && p[klen] == '=') {
            const char* v = p + klen + 1;
            size_t n = 0;
            while (v[n] != '\0' && v[n] != '&' && n + 1 < cap) {
                out[n] = v[n];
                n++;
            }
            out[n] = '\0';
            return 1;
        }
        p = strchr(p, '&');
        if (p != NULL) p++;
    }
    if (cap > 0) out[0] = '\0';
    return 0;
}

static void extractHeader(const char* req, const char* name, char* out, size_t cap) {
    if (cap > 0) out[0] = '\0';
    size_t nlen = strlen(name);
    const char* line = strstr(req, "\r\n");
    while (line != NULL && strncmp(line, "\r\n\r\n", 4) != 0) {
        line += 2;
        if (SDL_strncasecmp(line, name, nlen) == 0 && line[nlen] == ':') {
            const char* v = line + nlen + 1;
            while (*v == ' ' || *v == '\t') v++;
            size_t n = 0;
            while (v[n] != '\0' && v[n] != '\r' && v[n] != '\n' && n + 1 < cap) {
                out[n] = v[n];
                n++;
            }
            out[n] = '\0';
            return;
        }
        line = strstr(line, "\r\n");
    }
}

/* Completely synthetic 4-achievement test set (synthetic addresses and conditions only). */
static const char SYNTH_SETS_JSON[] =
    "{"
    "\"Success\":true,"
    "\"GameId\":99901,"
    "\"Title\":\"Synthetic Test Game\","
    "\"ConsoleId\":12,"
    "\"ImageIconUrl\":\"http://127.0.0.1/game.png\","
    "\"RichPresencePatch\":\"\","
    "\"Sets\":[{"
    "  \"AchievementSetId\":5001,"
    "  \"GameId\":99901,"
    "  \"Title\":\"Synthetic Test Game\","
    "  \"Type\":\"core\","
    "  \"ImageIconUrl\":\"http://127.0.0.1/set.png\","
    "  \"Achievements\":["
    "    {\"ID\":101,\"Title\":\"First Synthetic\",\"Description\":\"Byte equals 42\",\"Flags\":3,\"Points\":5,"
    "     \"MemAddr\":\"0xH001000=42\",\"Author\":\"test\",\"BadgeName\":\"00101\",\"Created\":1700000000,"
    "     \"Modified\":1700000000,\"Type\":\"\"},"
    "    {\"ID\":102,\"Title\":\"Three Frames\",\"Description\":\"Hold 7 for 3 frames\",\"Flags\":3,\"Points\":10,"
    "     \"MemAddr\":\"0xH001004=7.3.\",\"Author\":\"test\",\"BadgeName\":\"00102\",\"Created\":1700000000,"
    "     \"Modified\":1700000000,\"Type\":\"\"},"
    "    {\"ID\":103,\"Title\":\"Scratchpad Check\",\"Description\":\"Scratch byte equals 99\",\"Flags\":3,\"Points\":15,"
    "     \"MemAddr\":\"0xH200010=99\",\"Author\":\"test\",\"BadgeName\":\"00103\",\"Created\":1700000000,"
    "     \"Modified\":1700000000,\"Type\":\"\"},"
    "    {\"ID\":104,\"Title\":\"Unserved Check\",\"Description\":\"Unserved address\",\"Flags\":3,\"Points\":5,"
    "     \"MemAddr\":\"0xH000100=1\",\"Author\":\"test\",\"BadgeName\":\"00104\",\"Created\":1700000000,"
    "     \"Modified\":1700000000,\"Type\":\"\"}"
    "  ],"
    "  \"Leaderboards\":[]"
    "}]"
    "}";

static const uint8_t SYNTH_BADGE_PNG[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52,
    0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x08, 0x08, 0x06, 0x00, 0x00, 0x00, 0xc4, 0x0f, 0xbe,
    0x8b, 0x00, 0x00, 0x00, 0x33, 0x49, 0x44, 0x41, 0x54, 0x78, 0xda, 0x63, 0x50, 0x53, 0xb2, 0xfb,
    0x0f, 0xc3, 0x5b, 0x7a, 0x2c, 0xc0, 0x18, 0x59, 0x8c, 0x01, 0x59, 0xf2, 0xcb, 0x85, 0x04, 0x30,
    0x46, 0x56, 0xc4, 0x80, 0x2e, 0x89, 0xae, 0x88, 0x01, 0x9b, 0x24, 0xb2, 0x22, 0xc2, 0x0a, 0x08,
    0x5a, 0x41, 0x94, 0x23, 0xf1, 0x79, 0x13, 0x00, 0xd9, 0xc3, 0x97, 0x31, 0xcc, 0x9c, 0x6b, 0x91,
    0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82,
};

static void sendBytes(Socket s, int status, const char* statusText, const char* contentType, const uint8_t* data,
                      size_t len) {
    char head[256];
    snprintf(head, sizeof head,
             "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n", status,
             statusText, contentType, len);
    sendAll(s, head, strlen(head));
    sendAll(s, (const char*)data, len);
}

static int SDLCALL fakeServerThread(void* unused) {
    (void)unused;
    for (;;) {
        Socket s = accept(S.listener, NULL, NULL);
        if (s == NO_SOCKET) return 0;

        char req[8192];
        memset(req, 0, sizeof req);
        if (!readHttpRequest(s, req, sizeof req)) {
            closeSocket(s);
            continue;
        }

        char ua[256];
        extractHeader(req, "User-Agent", ua, sizeof ua);

        SDL_LockMutex(S.lock);
        S.totalRequests++;
        snprintf(S.lastUserAgent, sizeof S.lastUserAgent, "%s", ua);
        if (strncmp(ua, "ProjectExodus-Xenogears/", 24) != 0 || strstr(ua, "rcheevos/") == NULL) {
            S.sawNonLoopbackOrBadAgent = 1;
        }
        int shouldStall = S.stallAll;
        if (shouldStall && S.heldCount < (int)SDL_arraysize(S.held)) {
            S.held[S.heldCount++] = s;
            SDL_UnlockMutex(S.lock);
            continue;
        }
        SDL_UnlockMutex(S.lock);

        const char* body = strstr(req, "\r\n\r\n");
        body = body != NULL ? body + 4 : "";

        if (strncmp(req, "GET /redirect-target", 20) == 0 || strncmp(req, "POST /redirect-target", 21) == 0) {
            SDL_LockMutex(S.lock);
            S.sawRedirectTarget = 1;
            SDL_UnlockMutex(S.lock);
            sendJson(s, 200, "OK", "{\"Success\":true}");
            shutdown(s, 1);
            closeSocket(s);
            continue;
        }
        if (strncmp(req, "GET /Badge/", 11) == 0) {
            SDL_LockMutex(S.lock);
            S.badgeRequests++;
            SDL_UnlockMutex(S.lock);
            if (strncmp(req, "GET /Badge/00101.png ", 21) == 0) {
                sendBytes(s, 200, "OK", "image/png", SYNTH_BADGE_PNG, sizeof SYNTH_BADGE_PNG);
            } else if (strncmp(req, "GET /Badge/corrupt.png ", 23) == 0) {
                static const uint8_t BAD[] = "not-a-valid-png-payload";
                sendBytes(s, 200, "OK", "image/png", BAD, sizeof BAD - 1);
            } else if (strncmp(req, "GET /Badge/redir.png ", 21) == 0) {
                char redir[256];
                snprintf(redir, sizeof redir,
                         "HTTP/1.1 302 Found\r\nLocation: http://127.0.0.1:%d/redirect-target\r\n"
                         "Content-Length: 0\r\nConnection: close\r\n\r\n",
                         S.port);
                sendAll(s, redir, strlen(redir));
            } else if (strncmp(req, "GET /Badge/stall.png ", 21) == 0) {
                SDL_LockMutex(S.lock);
                if (S.heldCount < (int)SDL_arraysize(S.held)) S.held[S.heldCount++] = s;
                else closeSocket(s);
                SDL_UnlockMutex(S.lock);
                continue;
            } else {
                sendJson(s, 404, "Not Found", "{\"Success\":false}");
            }
            shutdown(s, 1);
            char drain[64];
            while (recv(s, drain, sizeof drain, 0) > 0) {}
            closeSocket(s);
            continue;
        }

        char r[64], u[64], p[64], t[64], m[64], a[32], h[16], o[32];
        formParam(body, "r", r, sizeof r);
        formParam(body, "u", u, sizeof u);
        formParam(body, "p", p, sizeof p);
        formParam(body, "t", t, sizeof t);
        formParam(body, "m", m, sizeof m);
        formParam(body, "a", a, sizeof a);
        formParam(body, "h", h, sizeof h);
        formParam(body, "o", o, sizeof o);

        if (strcmp(r, "login2") == 0) {
            if (strcmp(u, "rediruser") == 0) {
                char redir[256];
                snprintf(redir, sizeof redir,
                         "HTTP/1.1 302 Found\r\nLocation: http://127.0.0.1:%d/redirect-target\r\n"
                         "Content-Length: 0\r\nConnection: close\r\n\r\n",
                         S.port);
                sendAll(s, redir, strlen(redir));
            } else if (strcmp(u, "tester") == 0 && strcmp(p, "goodpass") == 0) {
                sendJson(s, 200, "OK",
                         "{\"Success\":true,\"User\":\"Tester\",\"Token\":\"tok-synth-9876\","
                         "\"Score\":0,\"SoftcoreScore\":25,\"Messages\":0}");
            } else if (strcmp(u, "tester") == 0 && strcmp(t, "tok-synth-9876") == 0) {
                sendJson(s, 200, "OK",
                         "{\"Success\":true,\"User\":\"Tester\",\"Token\":\"tok-synth-9876\","
                         "\"Score\":0,\"SoftcoreScore\":25,\"Messages\":0}");
            } else if (strcmp(u, "Alice") == 0 && strcmp(t, "tok-alice") == 0) {
                sendJson(s, 200, "OK",
                         "{\"Success\":true,\"User\":\"Alice\",\"Token\":\"tok-alice\","
                         "\"Score\":0,\"SoftcoreScore\":0,\"Messages\":0}");
            } else if (strcmp(u, "Bob") == 0 && strcmp(t, "tok-bob") == 0) {
                sendJson(s, 200, "OK",
                         "{\"Success\":true,\"User\":\"Bob\",\"Token\":\"tok-bob\","
                         "\"Score\":0,\"SoftcoreScore\":0,\"Messages\":0}");
            } else if (strcmp(t, "expired-tok") == 0) {
                sendJson(s, 401, "Unauthorized",
                         "{\"Success\":false,\"Error\":\"Token expired\",\"Code\":\"expired_token\"}");
            } else {
                sendJson(s, 401, "Unauthorized",
                         "{\"Success\":false,\"Error\":\"Invalid credentials\",\"Code\":\"invalid_credentials\"}");
            }
        } else if (strcmp(r, "gameid") == 0) {
            SDL_LockMutex(S.lock);
            S.gameIdCalls++;
            snprintf(S.lastGameIdHash, sizeof S.lastGameIdHash, "%s", m);
            SDL_UnlockMutex(S.lock);
            if (strcmp(m, FAKE_DISC1_HASH) == 0 || strcmp(m, FAKE_DISC2_HASH) == 0) {
                sendJson(s, 200, "OK", "{\"Success\":true,\"GameID\":99901}");
            } else {
                sendJson(s, 200, "OK", "{\"Success\":true,\"GameID\":0}");
            }
        } else if (strcmp(r, "achievementsets") == 0) {
            if (strcmp(m, FAKE_DISC1_HASH) == 0 || strcmp(m, FAKE_DISC2_HASH) == 0) {
                sendJson(s, 200, "OK", SYNTH_SETS_JSON);
            } else {
                sendJson(s, 404, "Not Found",
                         "{\"Success\":false,\"Error\":\"Unknown game\",\"Code\":\"not_found\"}");
            }
        } else if (strcmp(r, "startsession") == 0) {
            SDL_LockMutex(S.lock);
            S.sawStartSession = 1;
            S.startSessionHardcore = atoi(h);
            int unlocked = S.sessionUnlocked101;
            SDL_UnlockMutex(S.lock);
            char resp[256];
            snprintf(resp, sizeof resp,
                     "{\"Success\":true,\"Unlocks\":[%s],\"HardcoreUnlocks\":[],\"ServerNow\":1700000100}",
                     unlocked ? "{\"ID\":101,\"When\":1700000000}" : "");
            sendJson(s, 200, "OK", resp);
        } else if (strcmp(r, "awardachievement") == 0) {
            uint32_t id = (uint32_t)strtoul(a, NULL, 10);
            int hc = atoi(h);
            uint32_t off = o[0] != '\0' ? (uint32_t)strtoul(o, NULL, 10) : 0u;
            SDL_LockMutex(S.lock);
            if (S.awardAttempts < (int)SDL_arraysize(S.awardAttemptUsers)) {
                snprintf(S.awardAttemptUsers[S.awardAttempts], sizeof S.awardAttemptUsers[0], "%s", u);
            }
            S.awardAttempts++;
            int failNow = S.failAwards;
            int expired = S.expireAwardToken;
            if (!failNow && !expired && S.awardCount < (int)SDL_arraysize(S.awardedIds)) {
                S.awardedIds[S.awardCount] = id;
                S.awardedHardcore[S.awardCount] = hc;
                S.awardedOffsets[S.awardCount] = off;
                snprintf(S.awardedHashes[S.awardCount], sizeof S.awardedHashes[0], "%s", m);
                S.awardCount++;
            }
            SDL_UnlockMutex(S.lock);
            if (expired) {
                sendJson(s, 401, "Unauthorized",
                         "{\"Success\":false,\"Error\":\"Token expired\",\"Code\":\"expired_token\"}");
            } else if (failNow) {
                sendJson(s, 503, "Service Unavailable", "{\"Success\":false,\"Error\":\"Temporarily offline\"}");
            } else {
                char resp[256];
                snprintf(resp, sizeof resp,
                         "{\"Success\":true,\"Score\":0,\"SoftcoreScore\":30,\"AchievementID\":%u,"
                         "\"AchievementsRemaining\":2}",
                         (unsigned)id);
                sendJson(s, 200, "OK", resp);
            }
        } else if (strcmp(r, "ping") == 0) {
            sendJson(s, 200, "OK", "{\"Success\":true}");
        } else {
            sendJson(s, 404, "Not Found", "{\"Success\":false,\"Error\":\"Unknown action\"}");
        }

        shutdown(s, 1);
        char drain[64];
        while (recv(s, drain, sizeof drain, 0) > 0) {}
        closeSocket(s);
    }
}

static int startFakeServer(void) {
#ifdef _WIN32
    WSADATA data;
    CHECK(WSAStartup(MAKEWORD(2, 2), &data) == 0);
#endif
    S.lock = SDL_CreateMutex();
    CHECK(S.lock != NULL);
    struct sockaddr_in at;
    socklen_t n = sizeof at;
    memset(&at, 0, sizeof at);
    at.sin_family = AF_INET;
    at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    S.listener = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(S.listener != NO_SOCKET);
    CHECK(bind(S.listener, (struct sockaddr*)&at, sizeof at) == 0 && listen(S.listener, 8) == 0);
    CHECK(getsockname(S.listener, (struct sockaddr*)&at, &n) == 0);
    S.port = ntohs(at.sin_port);
    SDL_Thread* t = SDL_CreateThread(fakeServerThread, "ach-fake-server", NULL);
    CHECK(t != NULL);
    SDL_DetachThread(t);
    return 0;
}

/* ---- Synthetic memory reader for client tests ---- */

static uint8_t fakeRam[0x2000];
static uint8_t fakeScratch[0x400];

static uint32_t fakeReadMem(uint32_t ps1Address, uint8_t* out, uint32_t n) {
    if (ps1Address >= 0x80001000u && ps1Address + n <= 0x80002000u) {
        memcpy(out, fakeRam + (ps1Address - 0x80000000u), n);
        return n;
    }
    if (ps1Address >= (uint32_t)PSX_SCRATCH_BASE && ps1Address + n <= (uint32_t)PSX_SCRATCH_BASE + 0x400u) {
        memcpy(out, fakeScratch + (ps1Address - (uint32_t)PSX_SCRATCH_BASE), n);
        return n;
    }
    /* Everything else (including 0x80000100) is refused. */
    return 0;
}

/* ---- Callback and event tracking ---- */

typedef struct {
    int done;
    AchievementsResult result;
    int rawCode;
    char msg[128];
} WaitState;

static void onWaitDone(AchievementsResult result, int rawCode, const char* msg, void* user) {
    WaitState* w = (WaitState*)user;
    w->result = result;
    w->rawCode = rawCode;
    snprintf(w->msg, sizeof w->msg, "%s", msg != NULL ? msg : "");
    w->done = 1;
}

static int waitAsync(WaitState* w) {
    Uint64 start = SDL_GetTicks();
    while (!w->done && SDL_GetTicks() - start < 5000) {
        achievementsPoll();
        SDL_Delay(5);
    }
    return w->done;
}

static struct {
    int unlockedCount;
    uint32_t unlockedIds[16];
    char lastTitle[128];
    char lastBadgeUrl[256];
} EV;

static void onEvent(const AchievementsEvent* ev, void* user) {
    (void)user;
    if (ev->type == ACHIEVEMENTS_EVENT_UNLOCKED && EV.unlockedCount < (int)SDL_arraysize(EV.unlockedIds)) {
        EV.unlockedIds[EV.unlockedCount++] = ev->id;
        snprintf(EV.lastTitle, sizeof EV.lastTitle, "%s", ev->title != NULL ? ev->title : "");
        snprintf(EV.lastBadgeUrl, sizeof EV.lastBadgeUrl, "%s", ev->badgeUrl != NULL ? ev->badgeUrl : "");
    }
}

static int waitAwardCount(int want) {
    Uint64 start = SDL_GetTicks();
    while (SDL_GetTicks() - start < 5000) {
        achievementsPoll();
        SDL_LockMutex(S.lock);
        int got = S.awardCount;
        SDL_UnlockMutex(S.lock);
        if (got >= want) return 1;
        SDL_Delay(5);
    }
    return 0;
}

static int waitGameIdCalls(int want) {
    Uint64 start = SDL_GetTicks();
    while (SDL_GetTicks() - start < 5000) {
        achievementsPoll();
        SDL_LockMutex(S.lock);
        int got = S.gameIdCalls;
        SDL_UnlockMutex(S.lock);
        if (got >= want) return 1;
        SDL_Delay(5);
    }
    return 0;
}

/* ---- Test cases ---- */

static void testNoClientInAutomatedRuns(void) {
    char why[256];
    static const char* const DEV_VARS[] = {
        "XG_HEADLESS", "XG_BOOT_MODE", "XG_FIELD", "XG_PRESET", "XG_PARTY", "XG_GAMESTATE", "XG_MUSIC", "XG_VERSUS",
        "XG_ARENA", "XG_ARENA_MATCH", "XG_GAUNTLET_AUTOSTART", "XG_MOVIE", "XG_SLOWDOWN", "XG_SLOWDOWN_PAD",
        "XG_PAD_SCRIPT", "XG_PAD_SCRIPT2", "XG_UI_SCRIPT", "XG_EXTRAS_SCRIPT", "XG_CAMERA_SCRIPT", "XG_TOUCH_SCRIPT",
        "XG_STATE_LOAD", "XG_STATE_SAVE", "XG_STATE_EVERY", "XG_QUIT_AT", "XG_SETTINGS",
        "XG_WM_GEAR", "XG_WM_MODE", "XG_WM_PARTY", "XG_WM_POKE", "XG_WM_POS", "XG_WM_SCENARIO", "XG_WM_VEHICLE",
    };

    /* Clear all switches first. */
    SDL_Environment* env = SDL_GetEnvironment();
    for (size_t i = 0; i < SDL_arraysize(DEV_VARS); i++) {
        SDL_UnsetEnvironmentVariable(env, DEV_VARS[i]);
    }
    stubJapanese = 0;
    stubSchemaReady = 1;

    /* Clean environment: US build is available (do NOT call achievementsInit without a local host, so nothing
     * external runs); JP build always refuses achievements. */
#ifdef VERSION_JP
    EXPECTF(achievementsAvailable(why, sizeof why) == 0 && strstr(why, "US") != NULL,
            "JP build must refuse achievements: %s", why);
#else
    EXPECTF(achievementsAvailable(why, sizeof why) == 1, "clean env should be available: %s", why);
#endif

    /* Each automated/dev/replay switch must refuse achievementsInit cleanly. */
    static const struct { const char* name; const char* val; } CASES[] = {
        {"XG_HEADLESS", "1"},
        {"XG_SETTINGS", "none"},
        {"XG_BOOT_MODE", "1"},
        {"XG_FIELD", "2"},
        {"XG_PRESET", "disc2"},
        {"XG_PARTY", "0,1,2"},
        {"XG_GAMESTATE", "0x1930=3"},
        {"XG_VERSUS", "1,0"},
        {"XG_SLOWDOWN", "/tmp/replay.txt"},
        {"XG_PAD_SCRIPT", "/tmp/pad.txt"},
        {"XG_QUIT_AT", "100"},
    };
    for (size_t i = 0; i < SDL_arraysize(CASES); i++) {
        SDL_SetEnvironmentVariable(env, CASES[i].name, CASES[i].val, true);
        EXPECTF(achievementsAvailable(why, sizeof why) == 0, "%s=%s must disable achievements", CASES[i].name,
                CASES[i].val);
        EXPECTF(achievementsInit(why, sizeof why) == 0 && !achievementsActive(), "%s=%s must not start client",
                CASES[i].name, CASES[i].val);
        SDL_UnsetEnvironmentVariable(env, CASES[i].name);
    }

    /* JP disc refused. */
    stubJapanese = 1;
    EXPECT(achievementsAvailable(why, sizeof why) == 0 && strstr(why, "US") != NULL);
    EXPECT(achievementsInit(why, sizeof why) == 0 && !achievementsActive());
    stubJapanese = 0;

    /* Missing state schema refused. */
    stubSchemaReady = 0;
    EXPECT(achievementsAvailable(why, sizeof why) == 0 && why[0] != '\0');
    EXPECT(achievementsInit(why, sizeof why) == 0 && !achievementsActive());
    stubSchemaReady = 1;

    /* Test hook itself refuses non-loopback hosts and missing XG_HTTP_LOCAL. */
    SDL_UnsetEnvironmentVariable(env, "XG_HTTP_LOCAL");
    EXPECT(achievementsInitForTest("http://127.0.0.1:8080", fakeReadMem, why, sizeof why) == 0);
    SDL_SetEnvironmentVariable(env, "XG_HTTP_LOCAL", "1", true);
    EXPECT(achievementsInitForTest("https://example.invalid", fakeReadMem, why, sizeof why) == 0);
    EXPECT(achievementsInitForTest("http://localhost:8080", fakeReadMem, why, sizeof why) == 0);
    EXPECT(achievementsInitForTest("http://127.0.0.1:pass@localhost:8080", fakeReadMem, why, sizeof why) == 0);
    EXPECT(!achievementsActive());
}

static void testStandingStillHooks(void) {
    achievementsSetStandingStillForTest(-1);
    stubStateKept = 0;
    stubArenaPhase = ARENA_PHASE_IDLE;
    stubVersusPhase = ARENA_PHASE_IDLE;
    stubArenaMatchPhase = ARENA_PHASE_IDLE;
    stubGauntletState = PC_GAUNTLET_IDLE;
    stubGauntletLaunch = 0;
    stubNetplay = 0;
    stubSceneReplay = 0;
    EXPECT(achievementsStandingStill() == 0);

    stubStateKept = 1;
    EXPECT(achievementsStandingStill() == 1);
    stubStateKept = 0;

    stubArenaPhase = ARENA_PHASE_IN;
    EXPECT(achievementsStandingStill() == 1);
    stubArenaPhase = ARENA_PHASE_IDLE;

    stubVersusPhase = ARENA_PHASE_IN;
    EXPECT(achievementsStandingStill() == 1);
    stubVersusPhase = ARENA_PHASE_IDLE;

    stubArenaMatchPhase = ARENA_PHASE_IN;
    EXPECT(achievementsStandingStill() == 1);
    stubArenaMatchPhase = ARENA_PHASE_IDLE;

    stubGauntletState = PC_GAUNTLET_RUNNING;
    EXPECT(achievementsStandingStill() == 1);
    stubGauntletState = PC_GAUNTLET_IDLE;

    stubGauntletLaunch = 1;
    EXPECT(achievementsStandingStill() == 1);
    stubGauntletLaunch = 0;

    stubNetplay = 1;
    EXPECT(achievementsStandingStill() == 1);
    stubNetplay = 0;

    stubSceneReplay = 1;
    EXPECT(achievementsStandingStill() == 1);
    stubSceneReplay = 0;

    stubDebugMenu = 1;
    EXPECT(achievementsStandingStill() == 1);
    stubDebugMenu = 0;

    EXPECT(achievementsStandingStill() == 0);
}

static void testClientEndToEnd(void) {
    char host[64], why[256];
    snprintf(host, sizeof host, "http://127.0.0.1:%d", S.port);
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_HTTP_LOCAL", "1", true);

    memset(fakeRam, 0, sizeof fakeRam);
    memset(fakeScratch, 0, sizeof fakeScratch);
    memset(&EV, 0, sizeof EV);

    EXPECTF(achievementsInitForTest(host, fakeReadMem, why, sizeof why) == 1, "init failed: %s", why);
    EXPECT(achievementsActive() == 1);
    /* Casual mode ONLY invariant. */
    EXPECT(achievementsHardcoreEnabledForTest() == 0);
    /* Exact User-Agent format check. */
    EXPECTF(strncmp(achievementsUserAgent(), "ProjectExodus-Xenogears/2026.12.25.0 (", 38) == 0 &&
                strstr(achievementsUserAgent(), ") rcheevos/") != NULL,
            "unexpected User-Agent: %s", achievementsUserAgent());
    achievementsSetEventHandler(onEvent, NULL);

    /* 1. Bad credentials -> ACHIEVEMENTS_ERR_INVALID_CREDS. */
    WaitState w = {0};
    EXPECT(achievementsLoginPassword("tester", "wrongpass", onWaitDone, &w) == 1);
    EXPECT(waitAsync(&w) == 1);
    EXPECTF(w.result == ACHIEVEMENTS_ERR_INVALID_CREDS && w.rawCode == RC_INVALID_CREDENTIALS,
            "bad creds: result=%d raw=%d", (int)w.result, w.rawCode);
    EXPECT(!achievementsSignedIn());

    /* 2. Expired token -> ACHIEVEMENTS_ERR_EXPIRED_TOKEN. */
    memset(&w, 0, sizeof w);
    EXPECT(achievementsLoginToken("tester", "expired-tok", onWaitDone, &w) == 1);
    EXPECT(waitAsync(&w) == 1);
    EXPECTF(w.result == ACHIEVEMENTS_ERR_EXPIRED_TOKEN && w.rawCode == RC_EXPIRED_TOKEN,
            "expired token: result=%d raw=%d", (int)w.result, w.rawCode);
    EXPECT(!achievementsSignedIn());

    /* 2b. Redirects are never followed on requests carrying credentials or tokens. */
    SDL_LockMutex(S.lock);
    int reqsBeforeRedir = S.totalRequests;
    S.sawRedirectTarget = 0;
    SDL_UnlockMutex(S.lock);
    memset(&w, 0, sizeof w);
    EXPECT(achievementsLoginPassword("rediruser", "secret", onWaitDone, &w) == 1);
    EXPECT(waitAsync(&w) == 1);
    EXPECT(w.result != ACHIEVEMENTS_OK && !achievementsSignedIn());
    SDL_LockMutex(S.lock);
    EXPECT(S.totalRequests == reqsBeforeRedir + 1 && S.sawRedirectTarget == 0);
    SDL_UnlockMutex(S.lock);

    /* 3. Valid password login returns token, then logout, then token login succeeds. */
    memset(&w, 0, sizeof w);
    EXPECT(achievementsLoginPassword("tester", "goodpass", onWaitDone, &w) == 1);
    EXPECT(waitAsync(&w) == 1);
    EXPECTF(w.result == ACHIEVEMENTS_OK, "password login failed: %d (%s)", w.rawCode, w.msg);
    EXPECT(achievementsSignedIn() == 1);

    AchievementsUser user;
    EXPECT(achievementsUserInfo(&user) == 1);
    EXPECT(strcmp(user.username, "Tester") == 0 && strcmp(user.token, "tok-synth-9876") == 0 && user.scoreCasual == 25);

    achievementsLogout();
    EXPECT(achievementsSignedIn() == 0);

    memset(&w, 0, sizeof w);
    EXPECT(achievementsLoginToken("tester", user.token, onWaitDone, &w) == 1);
    EXPECT(waitAsync(&w) == 1);
    EXPECTF(w.result == ACHIEVEMENTS_OK && achievementsSignedIn() == 1, "token login failed: %d", w.rawCode);

    /* 4. Unrecognized disc returns ACHIEVEMENTS_ERR_NO_GAME. */
    memset(&w, 0, sizeof w);
    EXPECT(achievementsLoadGame(FAKE_UNKNOWN_HASH, onWaitDone, &w) == 1);
    EXPECT(waitAsync(&w) == 1);
    EXPECTF(w.result == ACHIEVEMENTS_ERR_NO_GAME && w.rawCode == RC_NO_GAME_LOADED,
            "unknown disc: result=%d raw=%d", (int)w.result, w.rawCode);

    /* 5. Load recognized synthetic set -> verifies casual mode (h=0), refused address logged, list populated. */
    memset(&w, 0, sizeof w);
    EXPECT(achievementsLoadGame(FAKE_DISC1_HASH, onWaitDone, &w) == 1);
    EXPECT(waitAsync(&w) == 1);
    EXPECTF(w.result == ACHIEVEMENTS_OK, "load game failed: %d (%s)", w.rawCode, w.msg);

    SDL_LockMutex(S.lock);
    EXPECT(S.sawStartSession == 1 && S.startSessionHardcore == 0);
    EXPECT(S.sawNonLoopbackOrBadAgent == 0);
    SDL_UnlockMutex(S.lock);

    AchievementsSummary sum;
    EXPECT(achievementsSummary(&sum) == 1);
    EXPECTF(sum.gameLoaded == 1 && sum.gameId == 99901 && sum.coreTotal == 4 && sum.unsupported == 1,
            "summary: loaded=%d id=%u core=%u unsup=%u", sum.gameLoaded, sum.gameId, sum.coreTotal, sum.unsupported);
    EXPECT(achievementsRefusedCount() >= 1);

    AchievementsEntry* entries = NULL;
    int entryCount = achievementsList(&entries);
    EXPECT(entryCount == 4 && entries != NULL);
    achievementsFreeList(entries);

    /* 6. Evaluate frames: one initial false frame arms triggers from WAITING -> ACTIVE,
     *    then setting synthetic RAM (101) and scratchpad (103) unlocks both. */
    achievementsVBlank(0);
    EXPECT(EV.unlockedCount == 0);
    fakeRam[0x1000] = 42;
    fakeScratch[0x10] = 99;
    achievementsVBlank(1);
    EXPECT(waitAwardCount(2) == 1);
    EXPECT(EV.unlockedCount == 2);
    EXPECT((EV.unlockedIds[0] == 101 && EV.unlockedIds[1] == 103) ||
           (EV.unlockedIds[0] == 103 && EV.unlockedIds[1] == 101));

    SDL_LockMutex(S.lock);
    EXPECT(S.awardCount == 2);
    EXPECT(S.awardedHardcore[0] == 0 && S.awardedHardcore[1] == 0);
    SDL_UnlockMutex(S.lock);

    /* 7. Standing still: accumulate 2 of 3 frames for achievement 102, enter extra mode, mutate memory,
     *    verify NO unlock during standing still, exit standing still, verify 1 more frame unlocks 102! */
    achievementsSetStandingStillForTest(0);
    fakeRam[0x1004] = 7;
    achievementsVBlank(2);
    achievementsVBlank(3);
    EXPECT(EV.unlockedCount == 2); /* 2/3 hits so far */

    /* Progress serialization check (slice 6 API). */
    size_t progSize = achievementsProgressSize();
    EXPECT(progSize > 0);
    uint8_t* progBuf = (uint8_t*)malloc(progSize);
    EXPECT(progBuf != NULL && achievementsSaveProgress(progBuf, progSize) == 1);
    EXPECT(achievementsRestoreProgress(progBuf, progSize) == 1);
    free(progBuf);

    /* Enter standing still: snapshot is taken, memory jumps MUST NOT trigger achievement 102. */
    achievementsSetStandingStillForTest(1);
    for (uint32_t v = 4; v < 14; v++) {
        fakeRam[0x1004] = 7;
        achievementsVBlank(v);
    }
    EXPECT(EV.unlockedCount == 2);
    SDL_LockMutex(S.lock);
    EXPECT(S.awardCount == 2);
    SDL_UnlockMutex(S.lock);

    /* Transient disc swap while standing still (e.g. minigame swapping discs) is ignored. */
    SDL_LockMutex(S.lock);
    int gameIdsBefore = S.gameIdCalls;
    SDL_UnlockMutex(S.lock);
    achievementsSetDiscHashForTest(FAKE_DISC2_HASH);
    achievementsDiscChanged();
    achievementsPoll();
    SDL_LockMutex(S.lock);
    EXPECT(S.gameIdCalls == gameIdsBefore);
    SDL_UnlockMutex(S.lock);

    /* Exit standing still: memory is back, retailMemForget called, 2/3 hits restored! */
    stubForgetCount = 0;
    fakeRam[0x1004] = 0;
    achievementsSetStandingStillForTest(0);
    achievementsVBlank(14);
    EXPECT(stubForgetCount == 1);
    EXPECT(EV.unlockedCount == 2);

    /* One more frame with 7 completes 3/3 and unlocks achievement 102! */
    fakeRam[0x1004] = 7;
    achievementsVBlank(15);
    EXPECT(waitAwardCount(3) == 1);
    EXPECT(EV.unlockedCount == 3 && EV.unlockedIds[2] == 102);

    /* 8. Real disc change while playing calls rc_client_begin_change_media. */
    achievementsDiscChanged();
    EXPECT(waitGameIdCalls(gameIdsBefore + 1) == 1);
    SDL_LockMutex(S.lock);
    EXPECTF(strcmp(S.lastGameIdHash, FAKE_DISC2_HASH) == 0, "disc change hash: %s", S.lastGameIdHash);
    SDL_UnlockMutex(S.lock);
    achievementsSetDiscHashForTest(NULL);
    achievementsSetStandingStillForTest(-1);

    /* 9. Progress reset API (state without achievements chunk). */
    EXPECT(achievementsRestoreProgress(NULL, 0) == 1);

    /* 10. Shutdown while server stalls: must cancel promptly and never hang. */
    SDL_LockMutex(S.lock);
    S.stallAll = 1;
    SDL_UnlockMutex(S.lock);
    memset(&w, 0, sizeof w);
    EXPECT(achievementsChangeMedia(FAKE_DISC1_HASH, onWaitDone, &w) == 1);
    SDL_Delay(50); /* let the worker enter httpSend on the stalled socket */

    Uint64 t0 = SDL_GetTicks();
    achievementsShutdown();
    Uint64 elapsed = SDL_GetTicks() - t0;
    EXPECTF(elapsed < 3000, "stalled shutdown took %llu ms", (unsigned long long)elapsed);
    EXPECT(!achievementsActive());

    SDL_LockMutex(S.lock);
    S.stallAll = 0;
    for (int i = 0; i < S.heldCount; i++) closeSocket(S.held[i]);
    S.heldCount = 0;
    SDL_UnlockMutex(S.lock);
}

/* ---- Minimal XgState harness (strong over savestate.h weak declarations) ---- */

struct XgState {
    int mode; /* 0=SAVE/LIST, 1=VERIFY, 2=LOAD */
    uint8_t* blob;
    size_t size;
    int hasChunk;
};

int xgStateSaving(const XgState* s) { return s != NULL && s->mode == 0; }
int xgStateLoading(const XgState* s) { return s != NULL && s->mode == 2; }
int xgStateOptionalIo(XgState* s, const char* name, const void* saveData, size_t saveSize, size_t maxSize,
                      uint8_t** loadData, size_t* loadSize) {
    (void)name;
    if (loadData != NULL) *loadData = NULL;
    if (loadSize != NULL) *loadSize = 0;
    if (s == NULL) return 0;
    if (s->mode == 0) {
        free(s->blob);
        s->blob = NULL;
        s->size = 0;
        s->hasChunk = 0;
        if (saveData != NULL && saveSize > 0) {
            s->blob = (uint8_t*)malloc(saveSize);
            if (s->blob == NULL) return 0;
            memcpy(s->blob, saveData, saveSize);
            s->size = saveSize;
            s->hasChunk = 1;
        }
        return 1;
    }
    if (!s->hasChunk) return 1;
    if (s->size > maxSize) return 0;
    if (s->mode == 2 && loadData != NULL && s->size > 0) {
        uint8_t* copy = (uint8_t*)malloc(s->size);
        if (copy == NULL) return 0;
        memcpy(copy, s->blob, s->size);
        *loadData = copy;
    }
    if (loadSize != NULL) *loadSize = s->size;
    return 1;
}

static void photoRoundTrip(void) {
    XgState photo = {0};
    stubPhoto = 1;
    achievementsStateIo(&photo);
    photo.mode = 2;
    for (int i = 0; i < 3; i++) { /* enter, redraw, leave */
        achievementsStateIo(&photo);
        achievementsStateLoaded();
    }
    stubPhoto = 0;
    free(photo.blob);
}

static void makeTempDir(char* out, size_t cap, const char* tag) {
    const char* tmp = SDL_getenv("TMPDIR");
#ifdef _WIN32
    if (tmp == NULL || tmp[0] == '\0') tmp = SDL_getenv("TEMP");
    if (tmp == NULL || tmp[0] == '\0') tmp = SDL_getenv("TMP");
    if (tmp == NULL || tmp[0] == '\0') tmp = ".";
#else
    if (tmp == NULL || tmp[0] == '\0') tmp = "/tmp";
#endif
    snprintf(out, cap, "%s/xg_ach_%s_%lu_%llu", tmp, tag, testPid(),
             (unsigned long long)SDL_GetPerformanceCounter());
    SDL_CreateDirectory(out);
}

/* Only after all clients using this test directory have stopped. */
static void removePendingDir(const char* dir) {
    char path[600];
    snprintf(path, sizeof path, "%s/achievements-pending.txt.lock", dir);
    SDL_RemovePath(path);
    SDL_RemovePath(dir);
}

static int waitPendingCount(int want) {
    Uint64 start = SDL_GetTicks();
    while (SDL_GetTicks() - start < 5000) {
        achievementsPoll();
        if (achievementsPendingCount() == want) return 1;
        SDL_Delay(5);
    }
    return 0;
}

static void testStateRewindRetryAndPending(void) {
    char host[64], why[256], dir[512], pendPath[600];
    snprintf(host, sizeof host, "http://127.0.0.1:%d", S.port);
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_HTTP_LOCAL", "1", true);

    makeTempDir(dir, sizeof dir, "slice6");
    snprintf(pendPath, sizeof pendPath, "%s/achievements-pending.txt", dir);
    achievementsSetDataDirForTest(dir);

    /* Inactive client writes 0 bytes (omits achievements chunk). */
    XgState inactiveSave = {.mode = 0};
    achievementsStateIo(&inactiveSave);
    EXPECT(inactiveSave.hasChunk == 0 && inactiveSave.size == 0);
    free(inactiveSave.blob);

    /* Fresh client + login + load synthetic set. */
    memset(fakeRam, 0, sizeof fakeRam);
    memset(fakeScratch, 0, sizeof fakeScratch);
    memset(&EV, 0, sizeof EV);
    SDL_LockMutex(S.lock);
    S.failAwards = 0;
    S.awardCount = 0;
    SDL_UnlockMutex(S.lock);

    EXPECTF(achievementsInitForTest(host, fakeReadMem, why, sizeof why) == 1, "slice6 init: %s", why);
    achievementsSetEventHandler(onEvent, NULL);
    achievementsSetStandingStillForTest(0);

    WaitState w = {0};
    EXPECT(achievementsLoginToken("tester", "tok-synth-9876", onWaitDone, &w) == 1 && waitAsync(&w) == 1 &&
           w.result == ACHIEVEMENTS_OK);
    memset(&w, 0, sizeof w);
    EXPECT(achievementsLoadGame(FAKE_DISC1_HASH, onWaitDone, &w) == 1 && waitAsync(&w) == 1 &&
           w.result == ACHIEVEMENTS_OK);

    /* Arm triggers with 1 false frame. */
    achievementsVBlank(0);

    /* 1. Save-state round trip preserving 2/3 hit counter on achievement 102. */
    fakeRam[0x1004] = 7;
    achievementsVBlank(1);
    achievementsVBlank(2);
    EXPECT(EV.unlockedCount == 0);

    XgState saved2of3 = {.mode = 0};
    achievementsStateIo(&saved2of3);
    EXPECT(saved2of3.hasChunk == 1 && saved2of3.size > 0);

    /* Reset progress so live hit counter goes back to 0/3. */
    achievementsReset();
    fakeRam[0x1004] = 0;
    achievementsVBlank(3);

    /* Load saved 2/3 progress via VERIFY + LOAD + achievementsStateLoaded. */
    saved2of3.mode = 1;
    achievementsStateIo(&saved2of3);
    saved2of3.mode = 2;
    achievementsStateIo(&saved2of3);
    achievementsStateLoaded();

    /* 1 more frame with 7 must complete 3/3 and unlock achievement 102! */
    fakeRam[0x1004] = 7;
    achievementsVBlank(4);
    EXPECT(waitAwardCount(1) == 1);
    EXPECT(EV.unlockedCount == 1 && EV.unlockedIds[0] == 102);

    /* Pending file must be cleaned up once server confirms the award. */
    EXPECT(waitPendingCount(0) == 1);
    EXPECT(!SDL_GetPathInfo(pendPath, NULL));

    /* 2. Loading a state WITHOUT an achievements chunk (older release) resets stale hit counters cleanly. */
    achievementsUnloadGame();
    memset(&w, 0, sizeof w);
    EXPECT(achievementsLoadGame(FAKE_DISC1_HASH, onWaitDone, &w) == 1 && waitAsync(&w) == 1 &&
           w.result == ACHIEVEMENTS_OK);
    memset(&EV, 0, sizeof EV);
    fakeRam[0x1004] = 0;
    achievementsVBlank(10); /* arm */
    fakeRam[0x1004] = 7;
    achievementsVBlank(11);
    achievementsVBlank(12); /* 2/3 hits */
    EXPECT(EV.unlockedCount == 0);

    XgState olderState = {.mode = 2, .blob = NULL, .size = 0, .hasChunk = 0};
    achievementsStateIo(&olderState);
    achievementsStateLoaded();

    /* After loading an older state with no achievements chunk, 1 frame MUST NOT unlock (counter was reset to 0). */
    fakeRam[0x1004] = 7;
    achievementsVBlank(13);
    EXPECT(EV.unlockedCount == 0);
    /* 2 more frames (total 3 since reset) unlock 102. */
    achievementsVBlank(14);
    achievementsVBlank(15);
    EXPECT(waitAwardCount(2) == 1);
    EXPECT(EV.unlockedCount == 1 && EV.unlockedIds[0] == 102);
    EXPECT(waitPendingCount(0) == 1);

    /* 3. Rewind restores earlier hit-counter progress (capture at 1/3, capture at 2/3, rewind to 1/3 -> needs 2 more!). */
    achievementsUnloadGame();
    memset(&w, 0, sizeof w);
    EXPECT(achievementsLoadGame(FAKE_DISC1_HASH, onWaitDone, &w) == 1 && waitAsync(&w) == 1 &&
           w.result == ACHIEVEMENTS_OK);
    memset(&EV, 0, sizeof EV);
    fakeRam[0x1004] = 0;
    achievementsVBlank(20); /* arm */
    fakeRam[0x1004] = 7;
    achievementsVBlank(21); /* 1/3 hits */
    XgState rewindCap1 = {.mode = 0};
    achievementsStateIo(&rewindCap1);
    EXPECT(rewindCap1.hasChunk == 1 && rewindCap1.size > 0);
    achievementsVBlank(22); /* 2/3 hits */
    EXPECT(EV.unlockedCount == 0);

    /* Rewind back to capture 1 (1/3 hits). */
    rewindCap1.mode = 2;
    achievementsStateIo(&rewindCap1);
    achievementsStateLoaded();
    achievementsVBlank(23); /* 2/3 hits -> still not unlocked */
    EXPECT(EV.unlockedCount == 0);
    achievementsVBlank(24); /* 3/3 hits -> unlocks! */
    EXPECT(waitAwardCount(3) == 1);
    EXPECT(EV.unlockedCount == 1 && EV.unlockedIds[0] == 102);
    EXPECT(waitPendingCount(0) == 1);
    free(rewindCap1.blob);

    /* 4. Battle Retry: checkpoint at 1/3 -> advance to 2/3 during battle -> retry restores 1/3
     *    (1 more frame stays locked at 2/3, 2nd frame completes 3/3)! */
    achievementsUnloadGame();
    memset(&w, 0, sizeof w);
    EXPECT(achievementsLoadGame(FAKE_DISC1_HASH, onWaitDone, &w) == 1 && waitAsync(&w) == 1 &&
           w.result == ACHIEVEMENTS_OK);
    memset(&EV, 0, sizeof EV);
    fakeRam[0x1004] = 0;
    achievementsVBlank(28); /* arm */
    fakeRam[0x1004] = 7;
    achievementsVBlank(29);
    achievementsVBlank(30); /* 2/3 in an earlier battle */
    achievementsBattleCheckpoint(1);
    achievementsStateIo(&saved2of3);
    achievementsStateLoaded();
    achievementsBattleRetry(); /* a real load must invalidate the old 2/3 checkpoint */
    achievementsVBlank(31); /* 1/3 */
    achievementsBattleCheckpoint(1);
    achievementsVBlank(32); /* 2/3 during lost battle attempt */
    EXPECT(EV.unlockedCount == 0);
    photoRoundTrip();
    achievementsBattleRetry(); /* restores back to 1/3 */
    achievementsVBlank(33); /* 2/3 -> still not unlocked */
    EXPECT(EV.unlockedCount == 0);
    achievementsVBlank(34); /* 3/3 -> unlocks! */
    EXPECT(waitAwardCount(4) == 1);
    EXPECT(EV.unlockedCount == 1 && EV.unlockedIds[0] == 102);
    EXPECT(waitPendingCount(0) == 1);
    free(saved2of3.blob);

    /* 5. Offline unsent unlocks: server fails award (HTTP 503) -> unlock writes achievements-pending.txt
     *    -> shutdown simulates crash/exit -> fresh client signs in -> replays unlock with hardcore=0
     *    -> server confirms -> pending file deleted! */
    achievementsUnloadGame();
    SDL_LockMutex(S.lock);
    S.failAwards = 1;
    S.awardCount = 0;
    SDL_UnlockMutex(S.lock);
    memset(&w, 0, sizeof w);
    EXPECT(achievementsLoadGame(FAKE_DISC1_HASH, onWaitDone, &w) == 1 && waitAsync(&w) == 1 &&
           w.result == ACHIEVEMENTS_OK);
    memset(&EV, 0, sizeof EV);
    fakeRam[0x1000] = 0;
    achievementsVBlank(40); /* arm */
    fakeRam[0x1000] = 42;
    achievementsVBlank(41); /* unlocks 101 while award endpoint returns 503 */
    EXPECT(EV.unlockedCount == 1 && EV.unlockedIds[0] == 101);
    SDL_Delay(60);
    achievementsPoll();

    /* Pending file MUST exist on disk with disc hash + id, and MUST NOT contain token or password. */
    EXPECT(achievementsPendingCount() == 1);
    size_t pendLen = 0;
    char* pendText = (char*)SDL_LoadFile(pendPath, &pendLen);
    EXPECT(pendText != NULL && pendLen > 0);
    if (pendText != NULL) {
        EXPECT(strstr(pendText, FAKE_DISC1_HASH) != NULL);
        EXPECT(strstr(pendText, " 101 ") != NULL);
        EXPECT(strstr(pendText, "tok-synth-9876") == NULL);
        EXPECT(strstr(pendText, "goodpass") == NULL);
        SDL_free(pendText);
    }

    /* Also append an expired entry (> 14 days old) to verify 14-day pruning on next start. */
    FILE* pf = fopen(pendPath, "ab");
    if (pf != NULL) {
        long long expiredTs = (long long)time(NULL) - (15LL * 86400LL);
        fprintf(pf, "%s 103 %lld Tester\n", FAKE_DISC1_HASH, expiredTs);
        fclose(pf);
    }

    /* Simulate shutdown / crash before server recovered. */
    achievementsShutdown();
    EXPECT(SDL_GetPathInfo(pendPath, NULL)); /* file persists across shutdown! */

    /* Server recovers; fresh client starts and signs in -> replays pending unlock 101 (prunes expired 103). */
    SDL_LockMutex(S.lock);
    S.failAwards = 0;
    S.awardCount = 0;
    SDL_UnlockMutex(S.lock);

    EXPECTF(achievementsInitForTest(host, fakeReadMem, why, sizeof why) == 1, "slice6 restart: %s", why);
    memset(&w, 0, sizeof w);
    EXPECT(achievementsLoginToken("tester", "tok-synth-9876", onWaitDone, &w) == 1 && waitAsync(&w) == 1 &&
           w.result == ACHIEVEMENTS_OK);

    EXPECT(waitAwardCount(1) == 1);
    /* Drain replay completion on game thread so pending file is cleaned up. */
    Uint64 t0 = SDL_GetTicks();
    while (achievementsPendingCount() > 0 && SDL_GetTicks() - t0 < 3000) {
        achievementsPoll();
        SDL_Delay(5);
    }
    SDL_LockMutex(S.lock);
    EXPECTF(S.awardCount == 1 && S.awardedIds[0] == 101 && S.awardedHardcore[0] == 0 &&
                strcmp(S.awardedHashes[0], FAKE_DISC1_HASH) == 0,
            "replayed award: count=%d id=%u hc=%d hash=%s", S.awardCount, S.awardedIds[0], S.awardedHardcore[0],
            S.awardedHashes[0]);
    SDL_UnlockMutex(S.lock);
    EXPECT(achievementsPendingCount() == 0);
    EXPECT(!SDL_GetPathInfo(pendPath, NULL));

    achievementsShutdown();
    achievementsSetStandingStillForTest(-1);
    achievementsSetDataDirForTest(NULL);
    SDL_RemovePath(pendPath);
    removePendingDir(dir);
}

static void testDebugMenuAndResetIsolation(void) {
    char host[64], why[256];
    snprintf(host, sizeof host, "http://127.0.0.1:%d", S.port);
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_HTTP_LOCAL", "1", true);

    memset(fakeRam, 0, sizeof fakeRam);
    memset(fakeScratch, 0, sizeof fakeScratch);
    memset(&EV, 0, sizeof EV);
    SDL_LockMutex(S.lock);
    S.failAwards = 0;
    S.awardCount = 0;
    SDL_UnlockMutex(S.lock);

    EXPECTF(achievementsInitForTest(host, fakeReadMem, why, sizeof why) == 1, "debug iso init: %s", why);
    achievementsSetEventHandler(onEvent, NULL);
    achievementsSetStandingStillForTest(-1);
    stubStateKept = 0;
    stubSceneReplay = 0;
    stubDebugMenu = 0;
    EXPECT(achievementsHardcoreEnabledForTest() == 0);

    WaitState w = {0};
    EXPECT(achievementsLoginToken("tester", "tok-synth-9876", onWaitDone, &w) == 1 && waitAsync(&w) == 1 &&
           w.result == ACHIEVEMENTS_OK);
    memset(&w, 0, sizeof w);
    EXPECT(achievementsLoadGame(FAKE_DISC1_HASH, onWaitDone, &w) == 1 && waitAsync(&w) == 1 &&
           w.result == ACHIEVEMENTS_OK);

    /* 1. Entering the Debug menu via soft reset pauses achievements and drops prior hits. */
    achievementsVBlank(0); /* arm */
    fakeRam[0x1004] = 7;
    achievementsVBlank(1);
    achievementsVBlank(2); /* 2/3 hits */
    EXPECT(EV.unlockedCount == 0);

    stubDebugMenu = 1;
    achievementsReset();
    achievementsVBlank(3);
    achievementsVBlank(4);
    achievementsVBlank(5);
    EXPECT(EV.unlockedCount == 0); /* must not unlock while in the Debug menu */

    /* Leaving the Debug menu via soft reset starts fresh: prior 2/3 hits must not leak back. */
    stubDebugMenu = 0;
    achievementsReset();
    fakeRam[0x1004] = 0;
    achievementsVBlank(6); /* arm */
    fakeRam[0x1004] = 7;
    achievementsVBlank(7); /* 1/3 */
    achievementsVBlank(8); /* 2/3 */
    EXPECT(EV.unlockedCount == 0);
    achievementsVBlank(9); /* 3/3 -> unlocks */
    EXPECT(waitAwardCount(1) == 1);
    EXPECT(EV.unlockedCount == 1 && EV.unlockedIds[0] == 102);

    /* 2. Soft reset into a non-kept standing-still mode (Scene replay) also drops stale hits. */
    achievementsUnloadGame();
    memset(&w, 0, sizeof w);
    EXPECT(achievementsLoadGame(FAKE_DISC1_HASH, onWaitDone, &w) == 1 && waitAsync(&w) == 1 &&
           w.result == ACHIEVEMENTS_OK);
    memset(&EV, 0, sizeof EV);
    fakeRam[0x1004] = 0;
    achievementsVBlank(10); /* arm */
    fakeRam[0x1004] = 7;
    achievementsVBlank(11);
    achievementsVBlank(12); /* 2/3 */
    stubSceneReplay = 1;
    achievementsReset();
    achievementsVBlank(13);
    stubSceneReplay = 0;
    achievementsReset();
    fakeRam[0x1004] = 0;
    achievementsVBlank(14); /* arm */
    fakeRam[0x1004] = 7;
    achievementsVBlank(15); /* 1/3 */
    achievementsVBlank(16); /* 2/3 */
    EXPECT(EV.unlockedCount == 0);
    achievementsVBlank(17); /* 3/3 -> unlocks */
    EXPECT(waitAwardCount(2) == 1);
    EXPECT(EV.unlockedCount == 1 && EV.unlockedIds[0] == 102);

    /* 3. A kept extra mode (stateKept == 1) still preserves saved progress across its soft resets. */
    achievementsUnloadGame();
    memset(&w, 0, sizeof w);
    EXPECT(achievementsLoadGame(FAKE_DISC1_HASH, onWaitDone, &w) == 1 && waitAsync(&w) == 1 &&
           w.result == ACHIEVEMENTS_OK);
    memset(&EV, 0, sizeof EV);
    fakeRam[0x1004] = 0;
    achievementsVBlank(20); /* arm */
    fakeRam[0x1004] = 7;
    achievementsVBlank(21);
    achievementsVBlank(22); /* 2/3 */
    stubStateKept = 1;
    achievementsVBlank(23); /* snapshots 2/3 while kept */
    achievementsReset();    /* match rematch soft reset keeps saved progress */
    achievementsVBlank(24);
    stubStateKept = 0;
    achievementsVBlank(25); /* restores 2/3 and takes 3rd hit -> unlocks */
    EXPECT(waitAwardCount(3) == 1);
    EXPECT(EV.unlockedCount == 1 && EV.unlockedIds[0] == 102);

    /* 4. Leaving the Debug menu without a soft reset (title screen via Game Over,
     * Movie, Field, or Menu > Load Game) clears standing-still, forgets cached
     * retail-memory reads, resets rc_client without restoring stale hits, and
     * resumes counting cleanly. */
    achievementsUnloadGame();
    memset(&w, 0, sizeof w);
    EXPECT(achievementsLoadGame(FAKE_DISC1_HASH, onWaitDone, &w) == 1 && waitAsync(&w) == 1 &&
           w.result == ACHIEVEMENTS_OK);
    memset(&EV, 0, sizeof EV);
    fakeRam[0x1004] = 0;
    achievementsVBlank(30); /* arm */
    fakeRam[0x1004] = 7;
    achievementsVBlank(31);
    achievementsVBlank(32); /* 2/3 hits before entering Debug menu */
    stubDebugMenu = 1;
    achievementsReset(); /* soft reset into Debug menu drops saved progress */
    achievementsVBlank(33);
    achievementsVBlank(34);
    EXPECT(EV.unlockedCount == 0);
    int forgetsBefore = stubForgetCount;
    stubDebugMenu = 0; /* cleared by portDebugMenuOnMode without achievementsReset */
    fakeRam[0x1004] = 0;
    achievementsVBlank(35); /* transitions wasStanding 1 -> 0, calls retailMemForget + rc_client_reset */
    EXPECT(stubForgetCount > forgetsBefore);
    fakeRam[0x1004] = 7;
    achievementsVBlank(36); /* 1/3 */
    achievementsVBlank(37); /* 2/3 */
    EXPECT(EV.unlockedCount == 0);
    achievementsVBlank(38); /* 3/3 -> unlocks */
    EXPECT(waitAwardCount(4) == 1);
    EXPECT(EV.unlockedCount == 1 && EV.unlockedIds[0] == 102);

    /* A direct slot load must restore the one saved hit. Two before
     * Debug and three inside it must not advance or replace that hit. */
    achievementsUnloadGame();
    memset(&w, 0, sizeof w);
    EXPECT(achievementsLoadGame(FAKE_DISC1_HASH, onWaitDone, &w) == 1 && waitAsync(&w) == 1 &&
           w.result == ACHIEVEMENTS_OK);
    memset(&EV, 0, sizeof EV);
    fakeRam[0x1004] = 0;
    achievementsVBlank(40);
    fakeRam[0x1004] = 7;
    achievementsVBlank(41);
    XgState slot = {.mode = 0};
    achievementsStateIo(&slot);
    EXPECT(slot.hasChunk && slot.size);
    achievementsVBlank(42);
    stubDebugMenu = 1;
    achievementsReset();
    achievementsVBlank(43);
    achievementsVBlank(44);
    achievementsVBlank(45);
    slot.mode = 1;
    achievementsStateIo(&slot); /* verify while Debug is still active */
    EXPECT(!EV.unlockedCount);
    stubDebugMenu = 0;
    slot.mode = 2;
    achievementsStateIo(&slot);
    achievementsStateLoaded();
    free(slot.blob);
    achievementsVBlank(46);
    EXPECT(!EV.unlockedCount);
    achievementsVBlank(47);
    EXPECT(waitAwardCount(5) == 1);
    EXPECT(EV.unlockedCount == 1 && EV.unlockedIds[0] == 102);

    achievementsShutdown();
    achievementsSetStandingStillForTest(-1);
}

static void testTokenFileAndSignInFlow(void) {
    char host[64], why[256], dir[512], keyPath[600], user[128], tok[128];
    snprintf(host, sizeof host, "http://127.0.0.1:%d", S.port);
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_HTTP_LOCAL", "1", true);

    makeTempDir(dir, sizeof dir, "slice5");
    snprintf(keyPath, sizeof keyPath, "%s/achievements.key", dir);
    achievementsSetDataDirForTest(dir);

    /* 1. Absent token file. */
    EXPECT(achievementsTokenExists() == 0);
    EXPECT(achievementsTokenLoad(user, sizeof user, tok, sizeof tok) == 0);

    /* 2. Save token file, verify mode 0600 on POSIX, verify round-trip, verify no password stored. */
    EXPECT(achievementsTokenSave("Tester", "tok-synth-9876") == 1);
    EXPECT(achievementsTokenExists() == 1);
#ifndef _WIN32
    {
        struct stat st;
        EXPECT(lstat(keyPath, &st) == 0 && S_ISREG(st.st_mode));
        EXPECTF((st.st_mode & 0777) == 0600, "token file mode was 0%o, expected 0600", (unsigned)(st.st_mode & 0777));
    }
#endif
    memset(user, 0, sizeof user);
    memset(tok, 0, sizeof tok);
    EXPECT(achievementsTokenLoad(user, sizeof user, tok, sizeof tok) == 1);
    EXPECT(strcmp(user, "Tester") == 0 && strcmp(tok, "tok-synth-9876") == 0);

    /* Raw contents never contain control chars or any password. */
    size_t rawLen = 0;
    char* raw = (char*)SDL_LoadFile(keyPath, &rawLen);
    EXPECT(raw != NULL && strstr(raw, "Tester") != NULL && strstr(raw, "tok-synth-9876") != NULL);
    EXPECT(raw != NULL && strstr(raw, "goodpass") == NULL);
    SDL_free(raw);

#ifndef _WIN32
    /* 3. Overly permissive token file (0644) is refused on POSIX. */
    EXPECT(chmod(keyPath, 0644) == 0);
    EXPECT(achievementsTokenLoad(user, sizeof user, tok, sizeof tok) == 0);
    EXPECT(chmod(keyPath, 0600) == 0);
    EXPECT(achievementsTokenLoad(user, sizeof user, tok, sizeof tok) == 1);

    /* 4. Symlink at token path is refused (O_NOFOLLOW). */
    char targetPath[600];
    snprintf(targetPath, sizeof targetPath, "%s/other.txt", dir);
    FILE* tf = fopen(targetPath, "wb");
    if (tf != NULL) {
        fprintf(tf, "v1\nTester\ntok-synth-9876\n");
        fclose(tf);
    }
    EXPECT(chmod(targetPath, 0600) == 0);
    achievementsTokenDelete();
    EXPECT(symlink(targetPath, keyPath) == 0);
    EXPECT(achievementsTokenExists() == 0);
    EXPECT(achievementsTokenLoad(user, sizeof user, tok, sizeof tok) == 0);
    unlink(keyPath);
    unlink(targetPath);
#endif

    /* 5. Control-character injection refused on save. */
    EXPECT(achievementsTokenSave("bad\nuser", "tok") == 0);
    EXPECT(achievementsTokenSave("user", "bad\ntok") == 0);
    EXPECT(achievementsTokenSave("", "tok") == 0);

    /* 6. Managed sign-in (achievementsSignIn) saves token (never password), loads disc set, and sign-out deletes it. */
    achievementsTokenDelete();
    EXPECT(achievementsTokenExists() == 0);
    EXPECTF(achievementsInitForTest(host, fakeReadMem, why, sizeof why) == 1, "slice5 init: %s", why);
    achievementsSetDiscHashForTest(FAKE_DISC1_HASH);

    /* Bad password -> error status, no token written. */
    EXPECT(achievementsSignIn("tester", "wrongpass") == 1);
    {
        Uint64 t0 = SDL_GetTicks();
        AchievementsStatus st;
        do {
            achievementsPoll();
            achievementsStatus(&st);
            if (st.kind != ACHIEVEMENTS_STATUS_SIGNING_IN && st.kind != ACHIEVEMENTS_STATUS_LOADING_GAME) break;
            SDL_Delay(5);
        } while (SDL_GetTicks() - t0 < 5000);
        EXPECT(st.kind == ACHIEVEMENTS_STATUS_ERROR && st.lastError == ACHIEVEMENTS_ERR_INVALID_CREDS);
        EXPECT(st.signedIn == 0 && st.hasSavedToken == 0);
    }
    EXPECT(achievementsTokenExists() == 0);

    /* Good password -> saves token file with mode 0600, loads game, ready status! */
    EXPECT(achievementsSignIn("tester", "goodpass") == 1);
    {
        Uint64 t0 = SDL_GetTicks();
        AchievementsStatus st;
        do {
            achievementsPoll();
            achievementsStatus(&st);
            if (st.kind != ACHIEVEMENTS_STATUS_SIGNING_IN && st.kind != ACHIEVEMENTS_STATUS_LOADING_GAME) break;
            SDL_Delay(5);
        } while (SDL_GetTicks() - t0 < 5000);
        EXPECTF(st.kind == ACHIEVEMENTS_STATUS_READY && st.signedIn == 1 && st.gameLoaded == 1 &&
                    st.hasSavedToken == 1 && strcmp(st.username, "Tester") == 0,
                "managed sign-in: kind=%d err=%d signed=%d loaded=%d tok=%d user=%s", (int)st.kind, (int)st.lastError,
                st.signedIn, st.gameLoaded, st.hasSavedToken, st.username);
    }
    raw = (char*)SDL_LoadFile(keyPath, &rawLen);
    EXPECT(raw != NULL && strstr(raw, "tok-synth-9876") != NULL && strstr(raw, "goodpass") == NULL);
    SDL_free(raw);
#ifndef _WIN32
    {
        struct stat st;
        EXPECT(lstat(keyPath, &st) == 0 && (st.st_mode & 0777) == 0600);
    }
#endif

    /* Sign out deletes token file, stops the client, and logs out cleanly. */
    achievementsSignOut();
    EXPECT(achievementsActive() == 0);
    EXPECT(achievementsSignedIn() == 0);
    EXPECT(achievementsTokenExists() == 0);
    {
        AchievementsStatus st;
        achievementsStatus(&st);
        EXPECT(st.kind == ACHIEVEMENTS_STATUS_IDLE && st.signedIn == 0 && st.hasSavedToken == 0 &&
               st.pendingUnlocks == 0);
    }

    achievementsShutdown();
    achievementsSetDiscHashForTest(NULL);
    achievementsSetDataDirForTest(NULL);
    SDL_RemovePath(keyPath);
    removePendingDir(dir);
}

static int waitAwardAttempts(int want) {
    Uint64 start = SDL_GetTicks();
    while (SDL_GetTicks() - start < 5000) {
        achievementsPoll();
        SDL_LockMutex(S.lock);
        int got = S.awardAttempts;
        SDL_UnlockMutex(S.lock);
        if (got >= want) return 1;
        SDL_Delay(5);
    }
    return 0;
}

typedef struct {
    char dir[512];
    char path[600];
} PendingTest;

static void makePendingDir(PendingTest* t) {
    makeTempDir(t->dir, sizeof t->dir, "pending");
    snprintf(t->path, sizeof t->path, "%s/achievements-pending.txt", t->dir);
}

static void setupPendingClient(const PendingTest* t) {
    achievementsSetDataDirForTest(t->dir);
    achievementsSetStandingStillForTest(0);
    achievementsSetDiscHashForTest(FAKE_DISC1_HASH);
    memset(fakeRam, 0, sizeof fakeRam);
    memset(fakeScratch, 0, sizeof fakeScratch);
    memset(&EV, 0, sizeof EV);
    achievementsSetEventHandler(onEvent, NULL);
    SDL_LockMutex(S.lock);
    S.awardAttempts = S.awardCount = 0;
    SDL_UnlockMutex(S.lock);
}

static void beginPendingTest(PendingTest* t) {
    makePendingDir(t);
    setupPendingClient(t);
}

static void endPendingTest(const PendingTest* t) {
    achievementsShutdown();
    achievementsSetStandingStillForTest(-1);
    achievementsSetDiscHashForTest(NULL);
    achievementsSetDataDirForTest(NULL);
    SDL_RemovePath(t->path);
    removePendingDir(t->dir);
    SDL_LockMutex(S.lock);
    S.failAwards = S.expireAwardToken = S.sessionUnlocked101 = 0;
    S.awardAttempts = S.awardCount = 0;
    SDL_UnlockMutex(S.lock);
}

static void loginTester(void) {
    WaitState w = {0};
    EXPECT(achievementsLoginToken("tester", "tok-synth-9876", onWaitDone, &w) && waitAsync(&w) &&
           w.result == ACHIEVEMENTS_OK);
}

static void startPendingClient(void) {
    char host[64], why[256];
    snprintf(host, sizeof host, "http://127.0.0.1:%d", S.port);
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_HTTP_LOCAL", "1", true);
    EXPECTF(achievementsInitForTest(host, fakeReadMem, why, sizeof why), "pending init failed %s", why);
    loginTester();
}

static void loadDiscOne(void) {
    WaitState w = {0};
    EXPECT(achievementsLoadGame(NULL, onWaitDone, &w) && waitAsync(&w) && w.result == ACHIEVEMENTS_OK);
}

/* Each poll delivers one batch of replies. Stop between login and set
 * activation without relying on how quickly the worker answers. */
static int waitForStatus(AchievementsStatusKind want) {
    Uint64 start = SDL_GetTicks();
    do {
        AchievementsStatus st;
        achievementsStatus(&st);
        if (st.kind == want) return 1;
        if (st.kind != ACHIEVEMENTS_STATUS_SIGNING_IN && st.kind != ACHIEVEMENTS_STATUS_LOADING_GAME) return 0;
        achievementsPoll();
        SDL_Delay(5);
    } while (SDL_GetTicks() - start < 5000);
    return 0;
}

static void startManagedClient(void) {
    char host[64], why[256];
    snprintf(host, sizeof host, "http://127.0.0.1:%d", S.port);
    EXPECTF(achievementsInitForTest(host, fakeReadMem, why, sizeof why), "startup init failed %s", why);
    EXPECT(achievementsActive() && achievementsSignIn("tester", "goodpass"));
}

static void testStateDuringStartup(void) {
    PendingTest t;
    beginPendingTest(&t);
    startPendingClient();
    loadDiscOne();
    achievementsVBlank(0); /* arm 102 */
    fakeRam[0x1004] = 7;
    achievementsVBlank(1);
    achievementsVBlank(2);
    XgState saved = {0};
    achievementsStateIo(&saved);
    EXPECT(saved.hasChunk && saved.size > 0 && EV.unlockedCount == 0);
    saved.mode = 2;
    achievementsShutdown();

    static const struct {
        AchievementsStatusKind when;
        enum { KEEP_HITS, PHOTO, NO_CHUNK, SIGN_OUT, SOFT_RESET, UNLOAD_GAME, CHANGE_DISC, STAND_STILL, RETRY } action;
        const char* name;
    } cases[] = {
        {ACHIEVEMENTS_STATUS_SIGNING_IN, KEEP_HITS, "signing in"},
        {ACHIEVEMENTS_STATUS_LOADING_GAME, KEEP_HITS, "loading set"},
        {ACHIEVEMENTS_STATUS_READY, KEEP_HITS, "ready"},
        {ACHIEVEMENTS_STATUS_LOADING_GAME, PHOTO, "photo before the set is ready"},
        {ACHIEVEMENTS_STATUS_LOADING_GAME, NO_CHUNK, "newer state without progress"},
        {ACHIEVEMENTS_STATUS_SIGNING_IN, SIGN_OUT, "sign-out"},
        {ACHIEVEMENTS_STATUS_LOADING_GAME, SOFT_RESET, "reset"},
        {ACHIEVEMENTS_STATUS_SIGNING_IN, UNLOAD_GAME, "unload"},
        {ACHIEVEMENTS_STATUS_SIGNING_IN, CHANGE_DISC, "disc change during login"},
        {ACHIEVEMENTS_STATUS_LOADING_GAME, CHANGE_DISC, "disc change during set load"},
        {ACHIEVEMENTS_STATUS_LOADING_GAME, STAND_STILL, "standing still at activation"},
        {ACHIEVEMENTS_STATUS_LOADING_GAME, RETRY, "battle retry after activation"},
    };
    for (size_t i = 0; i < SDL_arraysize(cases); i++) {
        int action = cases[i].action;
        memset(&EV, 0, sizeof EV);
        fakeRam[0x1004] = 0;
        achievementsSetDiscHashForTest(FAKE_DISC1_HASH);
        startManagedClient();
        EXPECTF(waitForStatus(cases[i].when), "%s", cases[i].name);
        achievementsStateIo(&saved);
        achievementsStateLoaded();
        if (action == PHOTO) {
            photoRoundTrip();
        } else if (action == NO_CHUNK) {
            XgState empty = {.mode = 2};
            achievementsStateIo(&empty);
            achievementsStateLoaded();
        } else if (action == SIGN_OUT) {
            achievementsSignOut();
            startManagedClient();
        } else if (action == SOFT_RESET) {
            achievementsReset();
        } else if (action == UNLOAD_GAME) {
            achievementsUnloadGame();
        } else if (action == CHANGE_DISC) {
            achievementsSetDiscHashForTest(FAKE_DISC2_HASH);
            achievementsDiscChanged();
        } else if (action == STAND_STILL) {
            achievementsSetStandingStillForTest(1);
        }

        EXPECT(waitForStatus(ACHIEVEMENTS_STATUS_READY));
        EXPECT(EV.unlockedCount == 0);
        if (action == STAND_STILL) {
            fakeRam[0x1004] = 7;
            achievementsVBlank(0);
            EXPECT(EV.unlockedCount == 0);
            achievementsSetStandingStillForTest(0);
        } else if (action == RETRY) {
            achievementsBattleCheckpoint(1);
            EXPECT(achievementsRestoreProgress(NULL, 0));
            achievementsBattleRetry();
        } else if (action != KEEP_HITS && action != PHOTO) {
            achievementsVBlank(0); /* a fresh rule must arm and take all three hits */
            fakeRam[0x1004] = 7;
            achievementsVBlank(1);
            achievementsVBlank(2);
            EXPECTF(EV.unlockedCount == 0, "%s retained saved hits", cases[i].name);
        }
        fakeRam[0x1004] = 7;
        achievementsVBlank(3);
        EXPECTF(EV.unlockedCount == 1 && EV.unlockedIds[0] == 102, "%s", cases[i].name);
        achievementsVBlank(4);
        EXPECTF(EV.unlockedCount == 1, "%s", cases[i].name);
        EXPECT(waitPendingCount(0));
        achievementsSignOut();
    }
    free(saved.blob);
    endPendingTest(&t);
}

static void trigger101(void) {
    achievementsVBlank(0); /* arm */
    fakeRam[0x1000] = 42;
    achievementsVBlank(1);
    EXPECT(EV.unlockedCount == 1 && EV.unlockedIds[0] == 101);
    EXPECT(achievementsPendingCount() == 1);
}

static int changeDiscAndWait(const char* hash, int gameIdCalls) {
    achievementsSetDiscHashForTest(hash);
    achievementsDiscChanged();
    if (!waitGameIdCalls(gameIdCalls)) return 0;
    Uint64 start = SDL_GetTicks();
    while (SDL_GetTicks() - start < 5000) {
        AchievementsSummary sum;
        achievementsPoll();
        if (achievementsSummary(&sum) && strcmp(sum.discHash, hash) == 0) return 1;
        SDL_Delay(5);
    }
    return 0;
}

static int pendingFileEquals(const char* path, const char* expected) {
    char* actual = SDL_LoadFile(path, NULL);
    int same = actual != NULL && expected != NULL && strcmp(actual, expected) == 0;
    SDL_free(actual);
    return same;
}

static void expectReplayed101(const PendingTest* t) {
    EXPECT(waitPendingCount(0));
    SDL_LockMutex(S.lock);
    EXPECTF(S.awardAttempts == 1 && S.awardCount == 1 && S.awardedIds[0] == 101 && S.awardedHardcore[0] == 0 &&
                strcmp(S.awardedHashes[0], FAKE_DISC1_HASH) == 0,
            "expected one casual replay of 101 on disc 1, got %d attempts and %d awards", S.awardAttempts, S.awardCount);
    SDL_UnlockMutex(S.lock);
    EXPECT(!SDL_GetPathInfo(t->path, NULL));
}

static void testPendingAcrossDiscChanges(void) {
    PendingTest t;
    beginPendingTest(&t);
    SDL_LockMutex(S.lock);
    S.failAwards = 1;
    int gameIdCalls = S.gameIdCalls;
    SDL_UnlockMutex(S.lock);
    startPendingClient();
    loadDiscOne();
    trigger101();
    EXPECT(waitAwardAttempts(2)); /* 503 on the initial send and immediate retry */
    char* original = SDL_LoadFile(t.path, NULL);
    long long when = 0;
    char user[128];
    EXPECT(original != NULL && sscanf(original, "# achievements pending 1\n" FAKE_DISC1_HASH " 101 %lld %127s",
                                      &when, user) == 2 && when > 0 && strcmp(user, "Tester") == 0);

    EXPECT(changeDiscAndWait(FAKE_DISC2_HASH, gameIdCalls + 1));
    EXPECT(achievementsPendingCount() == 1);
    EXPECT(pendingFileEquals(t.path, original));
    /* Disc 1 is cached, so the return does not need a second gameid request. */
    EXPECT(changeDiscAndWait(FAKE_DISC1_HASH, gameIdCalls + 1));
    EXPECT(achievementsPendingCount() == 1);
    EXPECT(pendingFileEquals(t.path, original));
    achievementsShutdown();
    EXPECT(pendingFileEquals(t.path, original));
    SDL_free(original);

    SDL_LockMutex(S.lock);
    EXPECT(S.awardCount == 0);
    S.failAwards = 0;
    S.awardAttempts = 0;
    SDL_UnlockMutex(S.lock);
    startPendingClient();
    expectReplayed101(&t);
    endPendingTest(&t);
}

static void unlock101WithExpiredToken(void) {
    /* A 401 leaves the row pending without scheduling a retry in rcheevos. */
    SDL_LockMutex(S.lock);
    S.expireAwardToken = 1;
    SDL_UnlockMutex(S.lock);
    startPendingClient();
    loadDiscOne();
    trigger101();
    EXPECT(waitAwardAttempts(1));
    SDL_LockMutex(S.lock);
    S.expireAwardToken = 0;
    S.awardAttempts = 0;
    SDL_UnlockMutex(S.lock);
}

static void testPendingOnRepeatLogin(void) {
    PendingTest t;
    beginPendingTest(&t);
    unlock101WithExpiredToken();
    loginTester();
    AchievementsSummary sum;
    EXPECT(achievementsSummary(&sum) && sum.unlocked == 1);
    expectReplayed101(&t);
    endPendingTest(&t);
}

static void testPendingOnGameReload(void) {
    PendingTest t;
    beginPendingTest(&t);
    unlock101WithExpiredToken();

    /* A full reload replaces the local flags with this session's unlocks. */
    AchievementsSummary sum;
    loadDiscOne();
    EXPECT(achievementsSummary(&sum) && sum.unlocked == 0);
    EXPECT(achievementsPendingCount() == 1 && SDL_GetPathInfo(t.path, NULL));
    SDL_LockMutex(S.lock);
    S.sessionUnlocked101 = 1;
    SDL_UnlockMutex(S.lock);
    loadDiscOne();
    EXPECT(achievementsSummary(&sum) && sum.unlocked == 1);
    EXPECT(achievementsPendingCount() == 0);
    EXPECT(!SDL_GetPathInfo(t.path, NULL));
    endPendingTest(&t);
}

static void testPendingAlreadyEarned(void) {
    PendingTest t;
    beginPendingTest(&t);
    char file[128];
    snprintf(file, sizeof file, "# achievements pending 1\n%s 101 %lld Tester\n", FAKE_DISC1_HASH,
             (long long)time(NULL));
    EXPECT(SDL_SaveFile(t.path, file, strlen(file)));
    SDL_LockMutex(S.lock);
    S.failAwards = 1;
    S.sessionUnlocked101 = 1;
    SDL_UnlockMutex(S.lock);
    startPendingClient();
    EXPECT(waitAwardAttempts(1));
    EXPECT(achievementsPendingCount() == 1);
    EXPECT(pendingFileEquals(t.path, file));
    loadDiscOne();
    AchievementsSummary sum;
    EXPECT(achievementsSummary(&sum) && sum.unlocked == 1);
    SDL_LockMutex(S.lock);
    EXPECT(S.awardAttempts == 1 && S.awardCount == 0);
    SDL_UnlockMutex(S.lock);
    EXPECT(achievementsPendingCount() == 0);
    EXPECT(!SDL_GetPathInfo(t.path, NULL));
    endPendingTest(&t);
}

static void trigger103(void) {
    achievementsVBlank(0);
    fakeScratch[0x10] = 99;
    achievementsVBlank(1);
    EXPECT(EV.unlockedCount == 1 && EV.unlockedIds[0] == 103);
}

/* Fail the client's file operations even when the test can bypass file
 * permissions. The test can still check the actual bytes in the directory. */
static void beginBlockedRead(PendingTest* t, char* file, size_t size) {
    beginPendingTest(t);
    snprintf(file, size, "# achievements pending 1\n%s 101 %lld Tester\n", FAKE_DISC1_HASH,
             (long long)time(NULL));
    EXPECT(SDL_SaveFile(t->path, file, strlen(file)));
    achievementsSetFileFailuresForTest(1, 0);
}

static void testPendingReadRecovery(int earnWhileBlocked) {
    PendingTest t;
    char file[128];
    beginBlockedRead(&t, file, sizeof file);
    SDL_LockMutex(S.lock);
    S.expireAwardToken = 1; /* 401 leaves 103 pending without automatic retries. */
    SDL_UnlockMutex(S.lock);
    startPendingClient();
    loadDiscOne();
    EXPECT(achievementsPendingCount() == 0);
    EXPECT(pendingFileEquals(t.path, file));

    if (!earnWhileBlocked) achievementsSetFileFailuresForTest(0, 0);
    trigger103();
    EXPECT(waitAwardAttempts(1));
    if (earnWhileBlocked) {
        EXPECT(achievementsPendingCount() == 1);
        EXPECT(pendingFileEquals(t.path, file));
        achievementsSetFileFailuresForTest(0, 0);
    }
    EXPECTF(achievementsPendingCount() == 2, "read recovered %s earning 103", earnWhileBlocked ? "after" : "before");
    achievementsShutdown();
    SDL_LockMutex(S.lock);
    EXPECT(S.awardAttempts == 1 && S.awardCount == 0);
    S.expireAwardToken = 0;
    SDL_UnlockMutex(S.lock);

    setupPendingClient(&t);
    startPendingClient();
    achievementsFlushPending(); /* Neither replay should be queued twice. */
    EXPECT(waitPendingCount(0));
    loadDiscOne(); /* Drain any extra requests before checking the totals. */
    SDL_LockMutex(S.lock);
    EXPECTF(S.awardAttempts == 2 && S.awardCount == 2 &&
                ((S.awardedIds[0] == 101 && S.awardedIds[1] == 103) ||
                 (S.awardedIds[0] == 103 && S.awardedIds[1] == 101)),
            "expected one replay each of 101 and 103, got %d awards", S.awardCount);
    SDL_UnlockMutex(S.lock);
    EXPECT(!SDL_GetPathInfo(t.path, NULL));
    endPendingTest(&t);
}

static void testPendingBlockedConfirmation(int atGameLoad) {
    PendingTest t;
    char file[128];
    beginBlockedRead(&t, file, sizeof file);
    SDL_LockMutex(S.lock);
    S.sessionUnlocked101 = atGameLoad;
    SDL_UnlockMutex(S.lock);
    startPendingClient();
    loadDiscOne();
    if (!atGameLoad) {
        trigger101();
        EXPECT(waitAwardCount(1));
        EXPECT(waitPendingCount(0));
    }
    EXPECT(pendingFileEquals(t.path, file));
    achievementsSetFileFailuresForTest(0, 0);
    EXPECT(achievementsPendingCount() == 0);
    achievementsShutdown();
    EXPECT(!SDL_GetPathInfo(t.path, NULL));
    endPendingTest(&t);
}

static void testPendingWriteRecovery(void) {
    PendingTest t;
    beginPendingTest(&t);
    SDL_LockMutex(S.lock);
    S.failAwards = 1;
    SDL_UnlockMutex(S.lock);
    startPendingClient();
    loadDiscOne();
    achievementsSetFileFailuresForTest(0, 1);
    trigger101();
    EXPECT(waitAwardAttempts(2)); /* 503 on the initial send and immediate retry */
    EXPECT(!SDL_GetPathInfo(t.path, NULL));
    achievementsSetFileFailuresForTest(0, 0);
    achievementsShutdown(); /* No further unlock, poll or queue access. */
    EXPECT(SDL_GetPathInfo(t.path, NULL));

    SDL_LockMutex(S.lock);
    EXPECT(S.awardCount == 0);
    S.failAwards = 0;
    SDL_UnlockMutex(S.lock);
    setupPendingClient(&t);
    startPendingClient();
    expectReplayed101(&t);
    endPendingTest(&t);
}

static void testPendingStorageRecovery(void) {
    testPendingReadRecovery(0);
    testPendingReadRecovery(1);
    testPendingWriteRecovery();
    testPendingBlockedConfirmation(0);
    testPendingBlockedConfirmation(1);
}

#ifdef XG_PENDING_PROCESS_TEST
/* These pending tests script responses on the real HTTP worker. The
 * loopback tests still go through the normal transport. */
static int scriptedWindow;
int __real_httpSend(const HttpRequest* req, HttpAnswer* answer, char* why, size_t whySize);

int __wrap_httpSend(const HttpRequest* req, HttpAnswer* answer, char* why, size_t whySize) {
    if (!scriptedWindow) return __real_httpSend(req, answer, why, whySize);
    const char* body = req->body;
    char op[32], award[160];
    const char* json;
    if (!formParam(body, "r", op, sizeof op)) return 0;
    answer->status = 200;
    if (strcmp(op, "login2") == 0) {
        json = "{\"Success\":true,\"User\":\"Tester\",\"Token\":\"tok-synth-9876\",\"Score\":0,\"Messages\":0}";
    } else if (strcmp(op, "gameid") == 0) {
        json = "{\"Success\":true,\"GameID\":99901}";
    } else if (strcmp(op, "achievementsets") == 0) {
        json = SYNTH_SETS_JSON;
    } else if (strcmp(op, "startsession") == 0) {
        SDL_LockMutex(S.lock);
        json = S.sessionUnlocked101
                   ? "{\"Success\":true,\"Unlocks\":[{\"ID\":101,\"When\":1700000000}],"
                     "\"HardcoreUnlocks\":[],\"ServerNow\":1700000100}"
                   : "{\"Success\":true,\"Unlocks\":[],\"HardcoreUnlocks\":[],\"ServerNow\":1700000100}";
        SDL_UnlockMutex(S.lock);
    } else if (strcmp(op, "awardachievement") == 0) {
        char a[16], h[16], m[64];
        formParam(body, "a", a, sizeof a);
        formParam(body, "h", h, sizeof h);
        formParam(body, "m", m, sizeof m);
        unsigned id = (unsigned)strtoul(a, NULL, 10);
        SDL_LockMutex(S.lock);
        S.awardAttempts++;
        if (S.expireAwardToken) {
            /* A 401 keeps the row pending without an automatic retry. */
            answer->status = 401;
            json = "{\"Success\":false,\"Error\":\"Token expired\",\"Code\":\"expired_token\"}";
        } else if (S.failAwards) {
            answer->status = 503;
            json = "{\"Success\":false,\"Error\":\"Temporarily offline\"}";
        } else {
            if (S.awardCount < (int)SDL_arraysize(S.awardedIds)) {
                S.awardedIds[S.awardCount] = id;
                S.awardedHardcore[S.awardCount] = atoi(h);
                SDL_strlcpy(S.awardedHashes[S.awardCount], m, sizeof S.awardedHashes[0]);
                S.awardCount++;
            }
            snprintf(award, sizeof award, "{\"Success\":true,\"Score\":0,\"SoftcoreScore\":30,"
                     "\"AchievementID\":%u,\"AchievementsRemaining\":2}", id);
            json = award;
        }
        SDL_UnlockMutex(S.lock);
    } else {
        return 0;
    }
    answer->bytes = (uint8_t*)SDL_strdup(json);
    answer->size = strlen(json);
    return answer->bytes != NULL;
}

static int windowSent(int fd, char expected) {
    char byte;
    return read(fd, &byte, 1) == 1 && byte == expected;
}

static int pendingRows(const char* path, unsigned first, unsigned second) {
    FILE* f = fopen(path, "rb");
    if (f == NULL) return 0;
    char header[64];
    int ok = fgets(header, sizeof header, f) != NULL && strcmp(header, "# achievements pending 1\n") == 0;
    while (ok && (first != 0 || second != 0)) {
        unsigned id;
        long long when;
        int used = 0;
        ok = fscanf(f, FAKE_DISC1_HASH " %u %lld Tester\n%n", &id, &when, &used) == 2 && used && when > 0;
        if (ok && id != 0 && id == first) first = 0;
        else if (ok && id != 0 && id == second) second = 0;
        else ok = 0;
    }
    ok = ok && fgetc(f) == EOF && !ferror(f);
    fclose(f);
    return ok;
}

static int pendingWindow(const PendingTest* t, int input, int output, int windowA) {
    setupPendingClient(t);
    SDL_LockMutex(S.lock);
    S.expireAwardToken = 1;
    SDL_UnlockMutex(S.lock);
    startPendingClient();
    loadDiscOne();
    EXPECT(achievementsPendingCount() == 0);

    if (windowA) {
        CHECK(windowSent(input, 'L'));
        trigger101();
        EXPECT(waitAwardAttempts(1));
        EXPECT(pendingRows(t->path, 101, 0));
        CHECK(write(output, "A", 1) == 1);
        CHECK(windowSent(input, 'B'));
        EXPECT(pendingRows(t->path, 101, 103));

        SDL_LockMutex(S.lock);
        S.expireAwardToken = 0;
        SDL_UnlockMutex(S.lock);
        achievementsFlushPending();
        EXPECT(waitAwardCount(1));
        EXPECT(waitPendingCount(0));
        SDL_LockMutex(S.lock);
        EXPECT(S.awardCount == 1 && S.awardedIds[0] == 101);
        SDL_UnlockMutex(S.lock);
        EXPECT(pendingRows(t->path, 103, 0));
        achievementsShutdown();
        CHECK(write(output, "C", 1) == 1);
        CHECK(windowSent(input, 'D'));

        setupPendingClient(t);
        startPendingClient();
        EXPECT(waitPendingCount(0));
        SDL_LockMutex(S.lock);
        EXPECT(S.awardAttempts == 1 && S.awardCount == 1 && S.awardedIds[0] == 103 &&
               S.awardedHardcore[0] == 0 && strcmp(S.awardedHashes[0], FAKE_DISC1_HASH) == 0);
        SDL_UnlockMutex(S.lock);
        EXPECT(!SDL_GetPathInfo(t->path, NULL));
    } else {
        CHECK(write(output, "L", 1) == 1);
        CHECK(windowSent(input, 'A'));
        achievementsVBlank(0);
        fakeScratch[0x10] = 99;
        achievementsVBlank(1);
        EXPECT(EV.unlockedCount == 1 && EV.unlockedIds[0] == 103);
        EXPECT(waitAwardAttempts(1));

        /* Ensure B caches both rows before A confirms 101, even if saving
         * 103 did not import any of A's rows into B's retry queue. */
        achievementsShutdown();
        setupPendingClient(t);
        startPendingClient();
        loadDiscOne();
        EXPECT(achievementsPendingCount() == 2);
        CHECK(write(output, "B", 1) == 1);
        CHECK(windowSent(input, 'C'));

        SDL_LockMutex(S.lock);
        S.expireAwardToken = 0;
        SDL_UnlockMutex(S.lock);
        achievementsVBlank(0);
        fakeRam[0x1004] = 7;
        for (int i = 1; i <= 3; i++) achievementsVBlank(i);
        EXPECT(EV.unlockedCount == 1 && EV.unlockedIds[0] == 102);
        EXPECT(pendingRows(t->path, 103, 102));
        EXPECT(waitAwardCount(1));
        loadDiscOne(); /* drain 102's response before checking the file */
        EXPECT(pendingRows(t->path, 103, 0));
        achievementsShutdown();
        CHECK(write(output, "D", 1) == 1);
    }
    return failures != 0;
}

static void testPendingAcrossProcesses(void) {
    int toA[2], toB[2];
    if (pipe(toA) != 0) {
        EXPECT(0);
        return;
    }
    if (pipe(toB) != 0) {
        EXPECT(0);
        close(toA[0]);
        close(toA[1]);
        return;
    }
    PendingTest t;
    makePendingDir(&t);
    /* Fork before any HTTP or server threads exist. Close unused pipe
     * ends so an early exit wakes the other window. */
    pid_t windows[2];
    for (int i = 0; i < 2; i++) {
        windows[i] = fork();
        if (windows[i] == 0) {
            if (i == 0) {
                close(toB[0]);
                close(toA[1]);
            }
            alarm(30);
            failures = 0;
            int result = pendingWindow(&t, i == 0 ? toA[0] : toB[0], i == 0 ? toB[1] : toA[1], i == 0);
            achievementsShutdown();
            _exit(result);
        }
        close(toA[i]);
        close(toB[1 - i]);
    }
    for (int i = 0; i < 2; i++) {
        int status;
        EXPECTF(windows[i] > 0 && waitpid(windows[i], &status, 0) == windows[i] &&
                WIFEXITED(status) && WEXITSTATUS(status) == 0, "pending window %c failed", 'A' + i);
    }
    SDL_RemovePath(t.path);
    removePendingDir(t.dir);
}

static void testPendingSaveFailure(int badLock) {
    PendingTest t;
    beginPendingTest(&t);
    if (badLock) {
        char lock[640];
        snprintf(lock, sizeof lock, "%s.lock", t.path);
        EXPECT(SDL_CreateDirectory(lock));
    }
    startPendingClient();
    loadDiscOne();

    /* Another writer left a row after our empty load. Either the lock
     * cannot be opened or the data exceeds the reader's size limit. */
    size_t cap = 128u * 1024u + 2;
    char* file = malloc(cap);
    EXPECT(file != NULL);
    if (file != NULL) {
        int n = snprintf(file, cap, "# achievements pending 1\n%s 103 %lld Tester\n", FAKE_DISC1_HASH,
                         (long long)time(NULL));
        if (!badLock) {
            memset(file + n, ' ', cap - n - 1);
            file[cap - 1] = '\0';
        }
        EXPECT(SDL_SaveFile(t.path, file, strlen(file)));
        trigger101();
        EXPECT(pendingFileEquals(t.path, file));
        EXPECT(waitPendingCount(0));
        EXPECT(pendingFileEquals(t.path, file));
        free(file);
    }
    endPendingTest(&t);
}

static void testPendingPruning(void) {
    PendingTest t;
    beginPendingTest(&t);
    long long now = (long long)time(NULL);
    char file[256];
    snprintf(file, sizeof file, "# achievements pending 1\n%s 101 %lld Tester\n%s 102 %lld Tester\n",
             FAKE_DISC1_HASH, now, FAKE_DISC1_HASH, now - 15LL * 86400);
    EXPECT(SDL_SaveFile(t.path, file, strlen(file)));
    S.expireAwardToken = S.sessionUnlocked101 = 1;
    startPendingClient();
    EXPECT(pendingRows(t.path, 101, 0)); /* 102 expired */
    EXPECT(waitAwardAttempts(1));

    /* A new 103 on disk must survive the server's confirmation of 101
     * at game load, even though this client has never seen 103. */
    snprintf(file, sizeof file, "# achievements pending 1\n%s 101 %lld Tester\n%s 103 %lld Tester\n",
             FAKE_DISC1_HASH, now, FAKE_DISC1_HASH, now);
    EXPECT(SDL_SaveFile(t.path, file, strlen(file)));
    loadDiscOne();
    EXPECT(achievementsPendingCount() == 0);
    EXPECT(pendingRows(t.path, 103, 0));
    endPendingTest(&t);
}

static void testPendingRetryAfterReplacement(void) {
    PendingTest t;
    beginPendingTest(&t);
    long long now = (long long)time(NULL);
    char file[256];
    snprintf(file, sizeof file, "# achievements pending 1\n%s 101 %lld Tester\n%s 102 %lld Tester\n",
             FAKE_DISC1_HASH, now, FAKE_DISC1_HASH, now - 15LL * 86400);
    EXPECT(SDL_SaveFile(t.path, file, strlen(file)));
    S.expireAwardToken = 1;
    achievementsSetFileFailuresForTest(0, 1);
    startPendingClient();
    loadDiscOne();
    EXPECT(achievementsPendingCount() == 1); /* 102 expired, but its removal could not be saved. */
    trigger103();
    EXPECT(waitAwardAttempts(2));
    EXPECT(pendingFileEquals(t.path, file));

    /* Another window confirmed 101 and earned a fresh 102 before our retry. */
    snprintf(file, sizeof file, "# achievements pending 1\n%s 102 %lld Tester\n", FAKE_DISC1_HASH, now);
    EXPECT(SDL_SaveFile(t.path, file, strlen(file)));
    achievementsSetFileFailuresForTest(0, 0);
    achievementsShutdown();
    EXPECT(pendingRows(t.path, 102, 103));
    endPendingTest(&t);
}

static void testPendingConfirmationAtShutdown(void) {
    PendingTest t;
    beginPendingTest(&t);
    startPendingClient();
    loadDiscOne();
    achievementsSetFileFailuresForTest(0, 1);
    trigger101();

    /* Let the worker answer, but leave that reply for shutdown to collect. */
    Uint64 start = SDL_GetTicks();
    int awards = 0;
    while (!awards && SDL_GetTicks() - start < 5000) {
        SDL_Delay(5);
        SDL_LockMutex(S.lock);
        awards = S.awardCount;
        SDL_UnlockMutex(S.lock);
    }
    EXPECT(awards == 1);
    achievementsSetFileFailuresForTest(0, 0);
    achievementsShutdown();
    EXPECT(!SDL_GetPathInfo(t.path, NULL));
    endPendingTest(&t);
}

static void testScriptedPending(void) {
    scriptedWindow = 1;
    S.port = 12345;
    S.lock = SDL_CreateMutex();
    EXPECT(S.lock != NULL);
    if (S.lock != NULL) {
        testPendingAcrossProcesses();
        testPendingSaveFailure(1);
        testPendingSaveFailure(0);
        testPendingPruning();
        testPendingRetryAfterReplacement();
        testPendingConfirmationAtShutdown();
        testPendingStorageRecovery();
        testStateDuringStartup();
        SDL_DestroyMutex(S.lock);
    }
    memset(&S, 0, sizeof S);
    scriptedWindow = 0;
}
#endif

static void testCrossAccountRetryIsolation(void) {
    char host[64], why[256], dir[512], pendPath[600];
    snprintf(host, sizeof host, "http://127.0.0.1:%d", S.port);
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_HTTP_LOCAL", "1", true);

    makeTempDir(dir, sizeof dir, "crossacct");
    snprintf(pendPath, sizeof pendPath, "%s/achievements-pending.txt", dir);
    achievementsSetDataDirForTest(dir);
    achievementsSetStandingStillForTest(0);
    achievementsSetDiscHashForTest(FAKE_DISC1_HASH);

    /* Part A: Account A triggers unlock during HTTP 503 outage (arming rcheevos's
     * scheduled retry), signs out via achievementsSignOut(), Account B signs in ->
     * Account B sees pendingUnlocks == 0 and sends ZERO awardachievement requests! */
    memset(fakeRam, 0, sizeof fakeRam);
    memset(fakeScratch, 0, sizeof fakeScratch);
    SDL_LockMutex(S.lock);
    S.failAwards = 1;
    S.awardCount = 0;
    S.awardAttempts = 0;
    SDL_UnlockMutex(S.lock);

    EXPECTF(achievementsInitForTest(host, fakeReadMem, why, sizeof why) == 1, "cross A init: %s", why);
    WaitState w = {0};
    EXPECT(achievementsLoginToken("Alice", "tok-alice", onWaitDone, &w) == 1 && waitAsync(&w) == 1 &&
           w.result == ACHIEVEMENTS_OK);
    memset(&w, 0, sizeof w);
    EXPECT(achievementsLoadGame(FAKE_DISC1_HASH, onWaitDone, &w) == 1 && waitAsync(&w) == 1 &&
           w.result == ACHIEVEMENTS_OK);

    achievementsVBlank(0); /* arm */
    fakeRam[0x1000] = 42;
    achievementsVBlank(1); /* triggers 101 under HTTP 503 */
    /* Wait for initial attempt + immediate retry (2 attempts) so scheduled retry is queued. */
    EXPECT(waitAwardAttempts(2) == 1);
    {
        AchievementsStatus st;
        achievementsStatus(&st);
        EXPECT(st.signedIn == 1 && strcmp(st.username, "Alice") == 0 && st.pendingUnlocks == 1);
    }

    achievementsSignOut();
    EXPECT(achievementsActive() == 0 && achievementsSignedIn() == 0);
    {
        AchievementsStatus st;
        achievementsStatus(&st);
        EXPECT(st.signedIn == 0 && st.pendingUnlocks == 0);
    }

    SDL_LockMutex(S.lock);
    S.failAwards = 0;
    S.awardCount = 0;
    S.awardAttempts = 0;
    SDL_UnlockMutex(S.lock);

    EXPECTF(achievementsInitForTest(host, fakeReadMem, why, sizeof why) == 1, "cross B init: %s", why);
    memset(&w, 0, sizeof w);
    EXPECT(achievementsLoginToken("Bob", "tok-bob", onWaitDone, &w) == 1 && waitAsync(&w) == 1 &&
           w.result == ACHIEVEMENTS_OK);
    {
        AchievementsStatus st;
        achievementsStatus(&st);
        EXPECTF(st.signedIn == 1 && strcmp(st.username, "Bob") == 0 && st.pendingUnlocks == 0,
                "Bob must not see Alice's pending unlocks (got %d)", st.pendingUnlocks);
    }
    /* Poll for >1.5 s (past rcheevos's 1 s first scheduled retry): ZERO awards for Bob! */
    {
        Uint64 t0 = SDL_GetTicks();
        while (SDL_GetTicks() - t0 < 1600) {
            achievementsPoll();
            SDL_Delay(10);
        }
    }
    SDL_LockMutex(S.lock);
    EXPECTF(S.awardAttempts == 0 && S.awardCount == 0,
            "achievementsSignOut leaked %d award attempts (%d succeeded) to Bob", S.awardAttempts, S.awardCount);
    SDL_UnlockMutex(S.lock);

    /* Part B: Same cross-account test through lower-level achievementsLogout()
     * (which preserves A.host and recreates rc_client_t). */
    achievementsShutdown();
    SDL_RemovePath(pendPath);
    achievementsSetDataDirForTest(dir);
    memset(fakeRam, 0, sizeof fakeRam);
    SDL_LockMutex(S.lock);
    S.failAwards = 1;
    S.awardCount = 0;
    S.awardAttempts = 0;
    SDL_UnlockMutex(S.lock);

    EXPECTF(achievementsInitForTest(host, fakeReadMem, why, sizeof why) == 1, "logout A init: %s", why);
    memset(&w, 0, sizeof w);
    EXPECT(achievementsLoginToken("Alice", "tok-alice", onWaitDone, &w) == 1 && waitAsync(&w) == 1 &&
           w.result == ACHIEVEMENTS_OK);
    memset(&w, 0, sizeof w);
    EXPECT(achievementsLoadGame(FAKE_DISC1_HASH, onWaitDone, &w) == 1 && waitAsync(&w) == 1 &&
           w.result == ACHIEVEMENTS_OK);

    achievementsVBlank(10); /* arm */
    fakeRam[0x1000] = 42;
    achievementsVBlank(11); /* triggers 101 under HTTP 503 */
    EXPECT(waitAwardAttempts(2) == 1);

    achievementsLogout();
    EXPECT(achievementsActive() == 1 && achievementsSignedIn() == 0);

    SDL_LockMutex(S.lock);
    S.failAwards = 0;
    S.awardCount = 0;
    S.awardAttempts = 0;
    SDL_UnlockMutex(S.lock);

    memset(&w, 0, sizeof w);
    EXPECT(achievementsLoginToken("Bob", "tok-bob", onWaitDone, &w) == 1 && waitAsync(&w) == 1 &&
           w.result == ACHIEVEMENTS_OK);
    {
        AchievementsStatus st;
        achievementsStatus(&st);
        EXPECT(st.signedIn == 1 && strcmp(st.username, "Bob") == 0 && st.pendingUnlocks == 0);
    }
    {
        Uint64 t0 = SDL_GetTicks();
        while (SDL_GetTicks() - t0 < 1600) {
            achievementsPoll();
            SDL_Delay(10);
        }
    }
    SDL_LockMutex(S.lock);
    EXPECTF(S.awardAttempts == 0 && S.awardCount == 0,
            "achievementsLogout leaked %d award attempts (%d succeeded) to Bob", S.awardAttempts, S.awardCount);
    SDL_UnlockMutex(S.lock);

    achievementsShutdown();
    achievementsSetStandingStillForTest(-1);
    achievementsSetDiscHashForTest(NULL);
    achievementsSetDataDirForTest(NULL);
    SDL_RemovePath(pendPath);
    removePendingDir(dir);
}

static void testBadgeCache(void) {
    char host[64], why[256], dir[512], badgeDir[600], cachedPath[640], url[256];
    snprintf(host, sizeof host, "http://127.0.0.1:%d", S.port);
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_HTTP_LOCAL", "1", true);

    /* 1. Strict key sanitization: only [A-Za-z0-9_-], length 1..64. */
    EXPECT(achievementsBadgeKeyValid("00101") == 1);
    EXPECT(achievementsBadgeKeyValid("00101_lock") == 1);
    EXPECT(achievementsBadgeKeyValid("A-Z_09") == 1);
    EXPECT(achievementsBadgeKeyValid(NULL) == 0);
    EXPECT(achievementsBadgeKeyValid("") == 0);
    EXPECT(achievementsBadgeKeyValid("../evil") == 0);
    EXPECT(achievementsBadgeKeyValid("..\\\\evil") == 0);
    EXPECT(achievementsBadgeKeyValid("a/b") == 0);
    EXPECT(achievementsBadgeKeyValid("a\\b") == 0);
    EXPECT(achievementsBadgeKeyValid("00101.png") == 0);
    EXPECT(achievementsBadgeKeyValid("bad key") == 0);
    char tooLong[80];
    memset(tooLong, 'a', 65);
    tooLong[65] = '\0';
    EXPECT(achievementsBadgeKeyValid(tooLong) == 0);

    makeTempDir(dir, sizeof dir, "slice7badges");
    snprintf(badgeDir, sizeof badgeDir, "%s/achievements-badges", dir);
    snprintf(cachedPath, sizeof cachedPath, "%s/00101.png", badgeDir);
    achievementsSetDataDirForTest(dir);

    SDL_LockMutex(S.lock);
    S.badgeRequests = 0;
    S.sawRedirectTarget = 0;
    S.sawNonLoopbackOrBadAgent = 0;
    SDL_UnlockMutex(S.lock);

    EXPECTF(achievementsInitForTest(host, fakeReadMem, why, sizeof why) == 1, "badge init: %s", why);

    /* 2. Path traversal attempt is refused without touching network or disk. */
    snprintf(url, sizeof url, "%s/Badge/00101.png", host);
    uint8_t* png = NULL;
    size_t pngSize = 0;
    EXPECT(achievementsBadgeFetch("../escape", url, &png, &pngSize) == ACHIEVEMENTS_BADGE_FAILED);
    EXPECT(png == NULL && pngSize == 0);
    SDL_LockMutex(S.lock);
    EXPECT(S.badgeRequests == 0);
    SDL_UnlockMutex(S.lock);

    /* 3. External URL is refused when local test host is configured. */
    EXPECT(achievementsBadgeFetch("ext_blocked", "https://example.invalid/Badge/00101.png", &png, &pngSize) ==
           ACHIEVEMENTS_BADGE_FAILED);

    /* 4. Valid synthetic PNG downloads asynchronously, caches atomically on disk, and returns exact bytes. */
    AchievementsBadgeState st = achievementsBadgeFetch("00101", url, &png, &pngSize);
    EXPECT(st == ACHIEVEMENTS_BADGE_PENDING);
    Uint64 t0 = SDL_GetTicks();
    while (st == ACHIEVEMENTS_BADGE_PENDING && SDL_GetTicks() - t0 < 5000) {
        achievementsPoll();
        st = achievementsBadgeFetch("00101", url, &png, &pngSize);
        if (st == ACHIEVEMENTS_BADGE_PENDING) SDL_Delay(5);
    }
    EXPECTF(st == ACHIEVEMENTS_BADGE_READY && png != NULL && pngSize == sizeof SYNTH_BADGE_PNG &&
                memcmp(png, SYNTH_BADGE_PNG, sizeof SYNTH_BADGE_PNG) == 0,
            "badge fetch: st=%d size=%zu", (int)st, pngSize);
    free(png);
    png = NULL;
    EXPECT(SDL_GetPathInfo(cachedPath, NULL));

    /* 5. Corrupt PNG is rejected and never written to disk; repeated calls stay FAILED without re-fetching. */
    snprintf(url, sizeof url, "%s/Badge/corrupt.png", host);
    st = achievementsBadgeFetch("corrupt", url, &png, &pngSize);
    EXPECT(st == ACHIEVEMENTS_BADGE_PENDING);
    t0 = SDL_GetTicks();
    while (st == ACHIEVEMENTS_BADGE_PENDING && SDL_GetTicks() - t0 < 5000) {
        achievementsPoll();
        st = achievementsBadgeFetch("corrupt", url, &png, &pngSize);
        if (st == ACHIEVEMENTS_BADGE_PENDING) SDL_Delay(5);
    }
    EXPECT(st == ACHIEVEMENTS_BADGE_FAILED && png == NULL);
    char corruptPath[640];
    snprintf(corruptPath, sizeof corruptPath, "%s/corrupt.png", badgeDir);
    EXPECT(!SDL_GetPathInfo(corruptPath, NULL));

    /* 6. Redirect on badge fetch is never followed (redirects = 0). */
    snprintf(url, sizeof url, "%s/Badge/redir.png", host);
    st = achievementsBadgeFetch("redir", url, &png, &pngSize);
    EXPECT(st == ACHIEVEMENTS_BADGE_PENDING);
    t0 = SDL_GetTicks();
    while (st == ACHIEVEMENTS_BADGE_PENDING && SDL_GetTicks() - t0 < 5000) {
        achievementsPoll();
        st = achievementsBadgeFetch("redir", url, &png, &pngSize);
        if (st == ACHIEVEMENTS_BADGE_PENDING) SDL_Delay(5);
    }
    EXPECT(st == ACHIEVEMENTS_BADGE_FAILED);
    SDL_LockMutex(S.lock);
    EXPECT(S.sawRedirectTarget == 0);
    EXPECT(S.sawNonLoopbackOrBadAgent == 0);
    int reqsAfter = S.badgeRequests;
    SDL_UnlockMutex(S.lock);

    /* 7. In-flight stalled badge download is cancelled cleanly on achievementsShutdown. */
    snprintf(url, sizeof url, "%s/Badge/stall.png", host);
    EXPECT(achievementsBadgeFetch("stall", url, NULL, NULL) == ACHIEVEMENTS_BADGE_PENDING);
    SDL_Delay(50);
    t0 = SDL_GetTicks();
    achievementsShutdown();
    Uint64 elapsed = SDL_GetTicks() - t0;
    EXPECTF(elapsed < 3000, "stalled badge shutdown took %llu ms", (unsigned long long)elapsed);
    SDL_LockMutex(S.lock);
    for (int i = 0; i < S.heldCount; i++) closeSocket(S.held[i]);
    S.heldCount = 0;
    SDL_UnlockMutex(S.lock);

    /* 8. After restart, cached PNG is served straight from disk with ZERO HTTP requests. */
    EXPECTF(achievementsInitForTest(host, fakeReadMem, why, sizeof why) == 1, "badge re-init: %s", why);
    snprintf(url, sizeof url, "%s/Badge/00101.png", host);
    st = achievementsBadgeFetch("00101", url, &png, &pngSize);
    EXPECT(st == ACHIEVEMENTS_BADGE_READY && png != NULL && pngSize == sizeof SYNTH_BADGE_PNG);
    free(png);
    SDL_LockMutex(S.lock);
    EXPECTF(S.badgeRequests == reqsAfter + 1, "disk cache hit must not refetch (got %d expected %d)",
            S.badgeRequests, reqsAfter + 1); /* +1 was the stall request above */
    SDL_UnlockMutex(S.lock);

    /* 9. achievementsBadgeMarkFailed removes corrupt cached file and pins FAILED. */
    achievementsBadgeMarkFailed("00101");
    EXPECT(!SDL_GetPathInfo(cachedPath, NULL));
    EXPECT(achievementsBadgeFetch("00101", url, NULL, NULL) == ACHIEVEMENTS_BADGE_FAILED);

    achievementsShutdown();
    achievementsSetDataDirForTest(NULL);
    SDL_RemovePath(cachedPath);
    SDL_RemovePath(badgeDir);
    SDL_RemovePath(dir);
}

int main(void) {
    /* Never route loopback traffic through host proxies. */
    static const char* const PROXIES[] = {"http_proxy", "all_proxy", "HTTP_PROXY", "ALL_PROXY"};
    for (size_t i = 0; i < SDL_arraysize(PROXIES); i++) SDL_unsetenv_unsafe(PROXIES[i]);

    testDiscFingerprint();
    testStandingStillHooks();

    const char* httpName = NULL;
    int ready = httpReady(&httpName);
    printf("achievementstest: http=%s\n", httpName != NULL ? httpName : "none");
    if (ready) {
        testNoClientInAutomatedRuns();
#ifdef XG_PENDING_PROCESS_TEST
        testScriptedPending();
#endif
        if (startFakeServer() == 0) {
            testClientEndToEnd();
            testStateRewindRetryAndPending();
            testDebugMenuAndResetIsolation();
            testTokenFileAndSignInFlow();
            testPendingAcrossDiscChanges();
            testPendingOnRepeatLogin();
            testPendingOnGameReload();
            testPendingAlreadyEarned();
#ifndef XG_PENDING_PROCESS_TEST
            testPendingStorageRecovery();
            testStateDuringStartup();
#endif
            testCrossAccountRetryIsolation();
            testBadgeCache();
        }
    }

    printf("achievementstest: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
