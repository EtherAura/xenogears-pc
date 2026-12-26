/* One HTTP request (system/http.c) against a server of the test's own, on a free port of 127.0.0.1 in a thread here:
 *   - GET and POST: what the server got (the request line, the caller's User-Agent and Content-Type, the body, and no
 *     header but the usual ones), and the answer's status and bytes;
 *   - an error's status and its body; an answer without one;
 *   - a redirect refused (an answer as any other, one request) and followed (two);
 *   - an answer over the limit, its length announced or not: the status kept, no bytes;
 *   - a connection that breaks off half-way: a failure with a reason, no bytes;
 *   - a server that never answers, and one that stops in the middle: cancelled within moments;
 *   - the body in pieces, and a piece that ends the request;
 *   - plain http refused without XG_HTTP_LOCAL, and to any other address with it: no request made. */
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET Socket;
#define NO_SOCKET INVALID_SOCKET
#define closeSocket closesocket
#else
#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int Socket;
#define NO_SOCKET (-1)
#define closeSocket close
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "system/http.h"

static int checks;
static int failures;
#include "test/check.h"

#define AGENT "a-test/1.0 (its own words)"
#define LONG_BODY 5000

/* ---- the server ------------------------------------------------------------------------------- */

static struct {
    Socket listener;
    int port;
    SDL_AtomicInt requests; /* so far; request is the last one's bytes, whole before its answer goes out */
    char request[4096];
    Socket held[8]; /* connections left without an answer, until the test's end */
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

static void answer(Socket s, const char* head, const char* body, size_t n) {
    sendAll(s, head, strlen(head));
    sendAll(s, body, n);
}

/* The request's headers and body into S.request. */
static void readRequest(Socket s) {
    size_t n = 0, want = 0;
    while (want == 0 || n < want) {
        int got = (int)recv(s, S.request + n, (int)(sizeof S.request - 1 - n), 0);
        if (got <= 0) break;
        n += (size_t)got;
        S.request[n] = '\0';
        const char* end = strstr(S.request, "\r\n\r\n");
        if (end == NULL) continue;
        const char* length = strstr(S.request, "Content-Length: ");
        want = (size_t)(end + 4 - S.request) + (length != NULL && length < end ? (size_t)atoi(length + 16) : 0);
    }
}

static int asked(const char* path) {
    const char* at = strchr(S.request, ' ');
    size_t n = strlen(path);
    return at != NULL && strncmp(at + 1, path, n) == 0 && at[1 + n] == ' ';
}

static int serve(void* unused) {
    static char body[LONG_BODY];
    (void)unused;
    memset(body, 'x', sizeof body);
    for (;;) {
        Socket s = accept(S.listener, NULL, NULL);
        if (s == NO_SOCKET) return 0; /* the test's end */
        S.request[0] = '\0';
        readRequest(s);
        SDL_AddAtomicInt(&S.requests, 1);
        if (asked("/file?a=1&b=2")) {
            answer(s, "HTTP/1.1 200 OK\r\nContent-Length: 5\r\nConnection: close\r\n\r\n", "hello", 5);
        } else if (asked("/post")) {
            answer(s, "HTTP/1.1 201 Created\r\nContent-Length: 4\r\nConnection: close\r\n\r\n", "done", 4);
        } else if (asked("/missing")) {
            answer(s, "HTTP/1.1 404 Not Found\r\nContent-Length: 13\r\nConnection: close\r\n\r\n", "no such thing", 13);
        } else if (asked("/broken")) {
            answer(s, "HTTP/1.1 500 Internal Server Error\r\nContent-Length: 0\r\nConnection: close\r\n\r\n", "", 0);
        } else if (asked("/empty")) {
            answer(s, "HTTP/1.1 204 No Content\r\nConnection: close\r\n\r\n", "", 0);
        } else if (asked("/moved")) {
            answer(s, "HTTP/1.1 302 Found\r\nLocation: /file?a=1&b=2\r\nContent-Length: 5\r\nConnection: close\r\n\r\n", "moved", 5);
        } else if (asked("/moved307")) {
            answer(s, "HTTP/1.1 307 Temporary Redirect\r\nLocation: /file?a=1&b=2\r\nContent-Length: 8\r\nConnection: close\r\n\r\n",
                   "moved307", 8);
        } else if (asked("/moved-long")) {
            answer(s, "HTTP/1.1 302 Found\r\nLocation: /file?a=1&b=2\r\nContent-Length: 5000\r\nConnection: close\r\n\r\n",
                   body, sizeof body);
        } else if (asked("/moved-file")) {
            answer(s, "HTTP/1.1 302 Found\r\nLocation: file:///etc/hosts\r\nContent-Length: 5\r\nConnection: close\r\n\r\n",
                   "moved", 5);
        } else if (asked("/loop")) {
            answer(s, "HTTP/1.1 302 Found\r\nLocation: /loop\r\nContent-Length: 4\r\nConnection: close\r\n\r\n", "loop", 4);
        } else if (asked("/long")) {
            answer(s, "HTTP/1.1 200 OK\r\nContent-Length: 5000\r\nConnection: close\r\n\r\n", body, sizeof body);
        } else if (asked("/longer")) { /* its length not announced */
            answer(s, "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n", body, sizeof body);
        } else if (asked("/half")) {
            answer(s, "HTTP/1.1 200 OK\r\nContent-Length: 5000\r\nConnection: close\r\n\r\n", body, sizeof body / 2);
        } else if ((asked("/never") || asked("/stops")) && S.heldCount < (int)SDL_arraysize(S.held)) {
            if (asked("/stops")) answer(s, "HTTP/1.1 200 OK\r\nContent-Length: 5000\r\n\r\n", body, 100);
            S.held[S.heldCount++] = s;
            continue;
        } else {
            answer(s, "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n", "", 0);
        }
        shutdown(s, 1); /* its end sent, then the client's awaited: closing at once could lose the answer */
        char rest[64];
        while (recv(s, rest, sizeof rest, 0) > 0) {}
        closeSocket(s);
    }
}

static int startServer(void) {
#ifdef _WIN32
    WSADATA data;
    CHECK(WSAStartup(MAKEWORD(2, 2), &data) == 0);
#endif
    struct sockaddr_in at;
    socklen_t n = sizeof at;
    memset(&at, 0, sizeof at);
    at.sin_family = AF_INET; /* port 0: a free one */
    at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    S.listener = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(S.listener != NO_SOCKET);
    CHECK(bind(S.listener, (struct sockaddr*)&at, sizeof at) == 0 && listen(S.listener, 8) == 0);
    CHECK(getsockname(S.listener, (struct sockaddr*)&at, &n) == 0);
    S.port = ntohs(at.sin_port);
    SDL_Thread* thread = SDL_CreateThread(serve, "server", NULL);
    CHECK(thread != NULL);
    SDL_DetachThread(thread); /* it waits for a connection until the process ends */
    return 0;
}

/* ---- the requests ----------------------------------------------------------------------------- */

static HttpAnswer A;
static char why[256];

static int sendExact(const char* url, HttpRequest r) {
    if (r.method == NULL) r.method = "GET";
    r.url = url;
    r.agent = AGENT;
    httpAnswerFree(&A);
    SDL_SetAtomicInt(&S.requests, 0);
    snprintf(why, sizeof why, "not written");
    return httpSend(&r, &A, why, sizeof why);
}

static int getExact(const char* path, HttpRequest r) {
    char url[256];
    snprintf(url, sizeof url, "http://127.0.0.1:%d%s", S.port, path);
    return sendExact(url, r);
}

static int sendTo(const char* host, const char* path, HttpRequest r) {
    char url[256];
    snprintf(url, sizeof url, "http://%s:%d%s", host, S.port, path);
    if (r.limit == 0) r.limit = 1000;
    return sendExact(url, r);
}

static int get(const char* path, HttpRequest r) {
    return sendTo("127.0.0.1", path, r);
}

static int requests(void) {
    return SDL_GetAtomicInt(&S.requests);
}

static int body(const char* text) {
    return A.bytes != NULL && A.size == strlen(text) && strcmp((const char*)A.bytes, text) == 0;
}

static int has(const char* line) {
    const char* at = strstr(S.request, line);
    return at != NULL && at[-1] == '\n' && at[strlen(line)] == '\r';
}

/* No header but those every HTTP client sends, and the caller's own: nothing about the player. */
static void usualHeaders(void) {
    static const char* const USUAL[] = {"Host", "User-Agent", "Accept", "Connection", "Content-Type", "Content-Length"};
    char* line = strstr(S.request, "\r\n");
    for (; line != NULL && strncmp(line, "\r\n\r\n", 4) != 0; line = strstr(line + 2, "\r\n")) {
        const char* name = line + 2;
        size_t n = strcspn(name, ":");
        int usual = 0;
        for (size_t i = 0; i < SDL_arraysize(USUAL); i++) usual |= strlen(USUAL[i]) == n && strncmp(USUAL[i], name, n) == 0;
        EXPECTF(usual, "%.*s", (int)strcspn(name, "\r"), name);
    }
}

static void answers(void) {
    static const char DATA[] = "name=a&value=1%202";
    HttpRequest post = {.method = "POST", .type = "application/x-www-form-urlencoded", .body = DATA,
                        .bodySize = sizeof DATA - 1};
    EXPECTF(get("/file?a=1&b=2", (HttpRequest){0}), "%s", why);
    EXPECT(A.status == 200 && body("hello") && requests() == 1);
    EXPECT(strncmp(S.request, "GET /file?a=1&b=2 HTTP/1.1\r\n", 28) == 0);
    EXPECT(has("User-Agent: " AGENT) && strstr(S.request, "Content-") == NULL);
    usualHeaders();

    EXPECTF(get("/post", post), "%s", why);
    EXPECT(A.status == 201 && body("done") && requests() == 1);
    EXPECT(strncmp(S.request, "POST /post HTTP/1.1\r\n", 21) == 0);
    EXPECT(has("User-Agent: " AGENT) && has("Content-Type: application/x-www-form-urlencoded") && has("Content-Length: 18"));
    EXPECT(strstr(S.request, "\r\n\r\nname=a&value=1%202") != NULL);
    usualHeaders();
    post.body = NULL;
    post.bodySize = 0;
    EXPECTF(get("/post", post), "%s", why);
    EXPECT(A.status == 201 && has("Content-Length: 0"));

    EXPECTF(get("/missing", (HttpRequest){0}), "%s", why);
    EXPECT(A.status == 404 && body("no such thing"));
    EXPECTF(get("/broken", (HttpRequest){0}), "%s", why);
    EXPECT(A.status == 500 && A.bytes == NULL && A.size == 0);
    EXPECTF(get("/file?a=1&b=2", (HttpRequest){.download = 1}), "%s", why);
    EXPECT(A.status == 200 && body("hello") && requests() == 1);
}

#ifdef _WIN32
static int underWine(void) {
    HMODULE ntdll = GetModuleHandleA("ntdll.dll");
    return ntdll != NULL && GetProcAddress(ntdll, "wine_get_version") != NULL;
}
#endif

static void redirects(void) {
    static const char DATA[] = "name=a";
    HttpRequest post = {.method = "POST", .type = "application/x-www-form-urlencoded", .body = DATA,
                        .bodySize = sizeof DATA - 1, .redirects = 1};
    EXPECTF(get("/moved", (HttpRequest){0}), "%s", why);
    EXPECT(A.status == 302 && body("moved") && requests() == 1);
    EXPECTF(get("/moved", (HttpRequest){.redirects = 1}), "%s", why);
    EXPECT(A.status == 200 && body("hello") && requests() == 2);
    /* POST never follows redirects even when redirects = 1. */
    EXPECTF(get("/moved", post), "%s", why);
    EXPECT(A.status == 302 && body("moved") && requests() == 1);
    EXPECTF(get("/moved307", post), "%s", why);
    EXPECT(A.status == 307 && body("moved307") && requests() == 1);
    /* An intermediate 3xx body longer than limit does not fail a redirected GET whose final body fits. */
    EXPECTF(get("/moved-long", (HttpRequest){.limit = 1000, .redirects = 1}), "%s", why);
    EXPECT(A.status == 200 && body("hello") && requests() == 2);
    /* A redirect to a disallowed scheme or a loop (>5 hops) fails with status 0. */
#ifdef _WIN32
    if (underWine()) {
        /* Wine's winhttp resolves non-http(s) Location headers as a relative path on the same host
         * instead of failing with ERROR_WINHTTP_UNRECOGNIZED_SCHEME; it still never reads local files. */
        EXPECTF(get("/moved-file", (HttpRequest){.redirects = 1}), "%s", why);
        EXPECT(A.status == 404 && A.bytes == NULL);
    } else
#endif
    {
        EXPECT(!get("/moved-file", (HttpRequest){.redirects = 1}));
        EXPECTF(A.status == 0 && A.bytes == NULL && requests() == 1 && why[0] != '\0',
                "/moved-file: status %d, requests %d, why '%s'", A.status, requests(), why);
    }
    EXPECT(!get("/loop", (HttpRequest){.redirects = 1}));
    EXPECTF(A.status == 0 && A.bytes == NULL && requests() > 5 && why[0] != '\0',
            "/loop: status %d, requests %d, why '%s'", A.status, requests(), why);
}

static void failed(const char* path, HttpRequest r) {
    EXPECTF(!get(path, r), "%s", path);
    EXPECTF(A.status == 200 && A.bytes == NULL && A.size == 0, "%s: status %d, %zu bytes", path, A.status, A.size);
    EXPECT(why[0] != '\0');
    printf("%s: %s\n", path, why);
}

static void cutShort(void) {
    failed("/long", (HttpRequest){.limit = LONG_BODY - 1});
    EXPECTF(strcmp(why, "longer than 4999 bytes") == 0, "/long: %s", why);
    failed("/longer", (HttpRequest){.limit = LONG_BODY - 1});
    EXPECTF(strcmp(why, "longer than 4999 bytes") == 0, "/longer: %s", why);
    EXPECT(get("/longer", (HttpRequest){.limit = LONG_BODY}) && A.size == LONG_BODY);
    failed("/half", (HttpRequest){.limit = LONG_BODY});
    /* limit = 0 refuses any non-empty body and takes an empty 204 answer. */
    EXPECT(!getExact("/file?a=1&b=2", (HttpRequest){.limit = 0}));
    EXPECTF(A.status == 200 && A.bytes == NULL && A.size == 0 && strcmp(why, "longer than 0 bytes") == 0,
            "limit 0: status %d, why '%s'", A.status, why);
    EXPECTF(getExact("/empty", (HttpRequest){.limit = 0}), "%s", why);
    EXPECT(A.status == 204 && A.bytes == NULL && A.size == 0);
}

static int asks;
static int afterSome(void* user) {
    (void)user;
    return ++asks > 5;
}

static int alwaysCancel(void* user) {
    (void)user;
    return 1;
}

static int cancelWithReason(void* user) {
    snprintf((char*)user, sizeof why, "caller stopped");
    return 1;
}

/* Pre-cancelled requests never touch the network (neither GET nor POST). */
static void preCancelled(void) {
    static const char DATA[] = "name=a";
    EXPECT(!get("/file?a=1&b=2", (HttpRequest){.cancelled = alwaysCancel}));
    EXPECTF(requests() == 0 && A.status == 0 && A.bytes == NULL && strcmp(why, "stopped") == 0,
            "pre-cancelled GET: requests %d, status %d, why '%s'", requests(), A.status, why);
    EXPECT(!get("/post", (HttpRequest){.method = "POST", .type = "application/x-www-form-urlencoded", .body = DATA,
                                       .bodySize = sizeof DATA - 1, .cancelled = alwaysCancel}));
    EXPECTF(requests() == 0 && A.status == 0 && A.bytes == NULL && strcmp(why, "stopped") == 0,
            "pre-cancelled POST: requests %d, status %d, why '%s'", requests(), A.status, why);
    EXPECT(!get("/file?a=1&b=2", (HttpRequest){.cancelled = cancelWithReason, .user = why}));
    EXPECTF(requests() == 0 && A.status == 0 && strcmp(why, "caller stopped") == 0,
            "pre-cancelled custom why: requests %d, status %d, why '%s'", requests(), A.status, why);
}

/* Cancelled while the server is silent: in moments (its own limit is 30 s). */
static void cancelledAt(const char* path, int status) {
    asks = 0;
    Uint64 from = SDL_GetTicks();
    EXPECTF(!get(path, (HttpRequest){.limit = LONG_BODY, .cancelled = afterSome}), "%s", path);
    Uint64 ms = SDL_GetTicks() - from;
    EXPECTF(ms < 10000, "%s: %d ms", path, (int)ms);
    EXPECTF(strcmp(why, "stopped") == 0, "%s: %s", path, why);
    EXPECTF(requests() == 1 && A.status == status && A.bytes == NULL, "%s: status %d", path, A.status);
}

static size_t pieces;
static int countPiece(void* user, int status, const uint8_t* data, size_t n) {
    EXPECT(status == 200 && data[0] == 'x' && data[n - 1] == 'x');
    pieces += n;
    return pieces < *(const size_t*)user;
}

static void inPieces(void) {
    size_t most = LONG_BODY + 1;
    pieces = 0;
    EXPECTF(get("/long", (HttpRequest){.limit = LONG_BODY, .piece = countPiece, .user = &most}), "%s", why);
    EXPECT(pieces == LONG_BODY && A.status == 200 && A.bytes == NULL);
    pieces = 0;
    most = 1;
    EXPECT(!get("/long", (HttpRequest){.limit = LONG_BODY, .piece = countPiece, .user = &most}));
    EXPECT(strcmp(why, "stopped") == 0 && A.status == 200);
    /* limit still bounds a piece callback (consistent with Android XgHttp). */
    pieces = 0;
    most = LONG_BODY + 1;
    EXPECT(!get("/long", (HttpRequest){.limit = LONG_BODY - 1, .piece = countPiece, .user = &most}));
    EXPECTF(A.status == 200 && strcmp(why, "longer than 4999 bytes") == 0, "piece limit: %s", why);
    pieces = 0;
    EXPECT(!getExact("/file?a=1&b=2", (HttpRequest){.limit = 0, .piece = countPiece, .user = &most}));
    EXPECTF(A.status == 200 && pieces == 0 && strcmp(why, "longer than 0 bytes") == 0, "piece limit 0: %s", why);
    pieces = 0;
    EXPECTF(getExact("/empty", (HttpRequest){.limit = 0, .piece = countPiece, .user = &most}), "%s", why);
    EXPECT(A.status == 204 && pieces == 0);
}

static void httpsOnly(void) {
    char tricky[256];
    EXPECT(!sendTo("localhost", "/file?a=1&b=2", (HttpRequest){0}));
    EXPECT(requests() == 0 && A.status == 0 && why[0] != '\0');
    /* Userinfo after http://127.0.0.1: must not bypass localTest(). */
    snprintf(tricky, sizeof tricky, "http://127.0.0.1:pass@localhost:%d/file?a=1&b=2", S.port);
    EXPECT(!sendExact(tricky, (HttpRequest){.limit = 1000}));
    EXPECT(requests() == 0 && A.status == 0 && why[0] != '\0');
    snprintf(tricky, sizeof tricky, "http://127.0.0.1:1234@127.0.0.1:%d/file?a=1&b=2", S.port);
    EXPECT(!sendExact(tricky, (HttpRequest){.limit = 1000}));
    EXPECT(requests() == 0 && A.status == 0 && why[0] != '\0');
    EXPECT(!sendExact("http://127.0.0.1:/file?a=1&b=2", (HttpRequest){.limit = 1000}));
    EXPECT(requests() == 0 && A.status == 0 && why[0] != '\0');
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "XG_HTTP_LOCAL");
    EXPECT(!get("/file?a=1&b=2", (HttpRequest){0}));
    EXPECT(requests() == 0 && A.status == 0 && why[0] != '\0');
}

int main(void) {
    const char* name;
    int ready = httpReady(&name);
    printf("httptest: %s\n", name);
    if (!ready) return 0; /* no libcurl: no request can be made here */
    /* No proxy between libcurl and 127.0.0.1. */
    static const char* const PROXIES[] = {"http_proxy", "all_proxy", "HTTP_PROXY", "ALL_PROXY"};
    for (size_t i = 0; i < SDL_arraysize(PROXIES); i++) SDL_unsetenv_unsafe(PROXIES[i]);
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_HTTP_LOCAL", "1", true);
    if (startServer()) return 1;
    answers();
    redirects();
    cutShort();
    preCancelled();
    cancelledAt("/never", 0);
    cancelledAt("/stops", 200);
    inPieces();
    httpsOnly();
    httpAnswerFree(&A);
    printf("httptest: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
