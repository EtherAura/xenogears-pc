/* A made-up boot program, overlays, disc tables and a misaligned RAM dump.
 * The search, room reader, record checks and kernel hooks are the game's. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "card/savecheck.h"
#include "card/saves.h"
#include "cd/cd.h"
#include "cd/verify.h"
#include "pc_host.h"
#include "system/gamedata.h"
#include "system/gamestack.h"
#include "system/netplay.h"
#include "system/ps1addr.h"
#include "system/ps1start.h"
#include "system/savestate.h"
#include "system/stateimage.h"
#include "test/env.h"

static int checks, failures;
#include "test/check.h"

enum { HEADER = 2048, PROGRAM = 0x5000, PREFIX = 17, OVERLAY = 0x8000 };
#define LOAD 0x80016000u
#define BASE 0x80091000u
#define IMAGE "fixture.cue"
#define EXE "boot"

static uint8_t boot[HEADER + PROGRAM], memory[PREFIX + PS1_RAM_SIZE];
static Ps1StateBytes file = {memory, sizeof memory};
static const char* const modules[] = {"field", "movie", "worldmap", "battle", "battling"};
static uint8_t overlays[5][OVERLAY];
static uint32_t moduleBytes = OVERLAY;
static GameState expected;
static u16 live[513];
static char why[256];

GameState gameState;
s32 fieldBootedOnce, g_playTimeInVsync;
u8 g_playTimeHours, g_playTimeMinutes, g_playTimeSeconds;
void portStartPrepare(void);

static int drive = 1, other = 1, swaps, reloads, online, running, busy, restarts, noTables, loading;

static void put32(uint8_t* p, uint32_t value) {
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(value >> (8 * i));
}

static uint8_t* at(uint32_t address, size_t bytes) {
    if (!ps1Range(address, bytes)) abort();
    return memory + PREFIX + (address & (PS1_RAM_SIZE - 1));
}

static uint8_t* bootPointer(void) {
    if (!ps1Range(LOAD, PROGRAM) || !ps1Range(PS1_overlayLoadAddress, 4) ||
        PS1_overlayLoadAddress - LOAD > PROGRAM - 4) abort();
    return boot + HEADER + (PS1_overlayLoadAddress - LOAD);
}

static void randomBytes(uint8_t* p, size_t bytes, uint32_t seed) {
    for (size_t i = 0; i < bytes; i++) {
        seed = seed * 1664525u + 1013904223u;
        p[i] = (uint8_t)(seed >> 24);
    }
}

static uint8_t* copy(const uint8_t* p, uint32_t n, uint32_t* bytes) {
    uint8_t* result = malloc(n);
    if (!result) abort();
    *bytes = n;
    memcpy(result, p, n);
    return result;
}

uint8_t* portDataReadBoot(const char* image, const char* exe, uint32_t limit, uint32_t* bytes) {
    if (strcmp(image, IMAGE) || strcmp(exe, EXE) || limit < sizeof boot) return NULL;
    return copy(boot, sizeof boot, bytes);
}

uint8_t* portDataReadModule(const char* image, const char* name, uint32_t* bytes) {
    if (strcmp(image, IMAGE) || moduleBytes > OVERLAY) abort();
    for (int i = 0; i < 5; i++)
        if (!strcmp(name, modules[i])) return copy(overlays[i], moduleBytes, bytes);
    return NULL;
}

const char* portDataRegionName(void) {
#ifdef VERSION_JP
    return "JP";
#else
    return "US";
#endif
}

int cardGameRegion(void) { return portDataRegionName()[0]; }
int cardGameSaveRead(const uint8_t* block, CardGameSave* out) { abort(); }
int cardSaveGameTables(CardSaveTables* out) { abort(); }
int cardSaveImageTables(const char* image, CardSaveTables* out, uint8_t codes[XG_PARTY_CODE_TABLE]) {
    if (strcmp(image, IMAGE) || noTables) return 0;
    for (int i = 0; i < CARD_LIMITS; i++) out->limit[i] = 128;
    memset(codes, 0, XG_PARTY_CODE_TABLE);
    codes[3] = 'A';
    codes[4] = 0xFE;
    codes[5] = 'B';
    out->codes = codes;
    return 1;
}

int cdVerifyImageQuiet(const char* image, CdImageInfo* info) {
    if (strcmp(image, IMAGE)) return 0;
    strcpy(info->region, portDataRegionName());
    strcpy(info->exe, EXE);
    return 1;
}

const char* cdSwapPath(int which) { return which ? NULL : IMAGE; }
int cdBootDiscNumber(void) { return drive; }
void cdBootTablesReload(void) { reloads++; }
int cdSwapForReset(void) {
    swaps++;
    if (other) drive = 3 - drive;
    return other;
}

int netplayRefuses(const char* what) { return online; }
int gameStackActive(void) { return running; }
int stateRestartAvailable(const char** reason) {
    restarts++;
    if (busy) *reason = "The game is busy";
    return !busy;
}

int xgStateLoading(const XgState* s) { return loading; }
void xgStateIo(XgState* s, const char* tag, void* p, size_t n) {
    if (strcmp(tag, "start")) abort();
    if (loading) memset(p, 0, n);
}

static void fixture(void) {
    memset(memory, 0, sizeof memory);
    memcpy(boot, "PS-X EXE", 8);
    put32(boot + 0x18, LOAD);
    put32(boot + 0x1C, PROGRAM);
    randomBytes(boot + HEADER, PROGRAM, 11);
    put32(bootPointer(), BASE);
    memcpy(at(LOAD, PROGRAM), boot + HEADER, PROGRAM);
    /* Even the copy of the overlay pointer in RAM can be stale. */
    put32(at(PS1_overlayLoadAddress, 4), 0);
    for (int i = 0; i < 5; i++) randomBytes(overlays[i], OVERLAY, 130 + i);
    memcpy(at(BASE, OVERLAY), overlays[0], OVERLAY);

    GameState kernel = {0};
    for (int i = 0; i < 11; i++) {
        GameStateCharacter* c = &kernel.m26C_party[i];
        c->m56_battleCommandLoadout = i;
        c->m62_Level = c->m63_Level2 = 17 + i;
        c->m44_expToNextLevel = c->m48_expToNextLevel2 = 200 + i;
        c->mA0_gearNum = i;
        kernel.m16C0_abilities[i].m17_energyPerTurn = 5;
    }
    kernel.m0_names[0][0] = 'A';
    kernel.m0_names[0][2] = 0x0F; /* old text after a terminator */
    kernel.m0_names[30][0] = 0xFE;
    kernel.m0_names[30][1] = 'B';
    kernel.m978_gears[19].m2_frame = 12;
    kernel.m978_gears[19].m60_hp = 98765;
    kernel.m1924_gold = 7654321;
    kernel.m1D30_partyMemberBitField = 0x415;
    kernel.m1D34_currentParty[0] = 9;
    kernel.m2026_inventory0Ids[149] = 49;
    kernel.m1F90_inventory0Counts[149] = 17;
    kernel.m22B1_isOnGear[1] = 1;
    kernel.m231A_fieldID = 11;
    kernel.m2322_previouslyPlayingMusic = 19;
    kernel.m2344[sizeof kernel.m2344 - 1] = 0xAC;
    for (int i = 0; i < 513; i++) live[i] = (u16)(0x4100 + i);
    live[0] = 73;
    live[1] = 5;
    live[4] = 7;
    live[82] = 1; /* disc 2 */
    for (int i = 0; i < 512; i++) kernel.m1930_fieldVarsBackup[i] = (u16)~live[i];
    kernel.m1930_fieldVarsBackup[82] = 9; /* invalid until replaced by the live value */
    memcpy(at(PS1_gameState, sizeof kernel), &kernel, sizeof kernel);
    memcpy(at(PS1_fieldVars, sizeof live), live, sizeof live);
    put32(at(PS1_fieldMapNumber, 4), 0xC000 + 729);
    put32(at(PS1_fieldMoviePlayerStatus, 4), UINT32_MAX);
    put32(at(PS1_g_menuIdToOpen, 4), 0xFF);
    put32(at(PS1_currentlyPlayingMusic, 4), 73);
    uint8_t* party = at(PS1_currentParty, 12);
    put32(party, 2);
    put32(party + 4, 10);
    put32(party + 8, 0xFF);
    *at(PS1_g_playTimeHours, 1) = 71;
    *at(PS1_g_playTimeMinutes, 1) = 59;
    *at(PS1_g_playTimeSeconds, 1) = 58;
    put32(at(PS1_g_playTimeInVsync, 4), 15551911);

    expected = kernel;
    for (int i = 0; i < 512; i++) expected.m1930_fieldVarsBackup[i] = live[i];
    expected.m2320_worldmapMode = 5;
    expected.m231C_cameraYaw = 7 << 9;
    expected.m231A_fieldID = 0xC000 + 729;
    expected.m2322_previouslyPlayingMusic = 73;
    expected.m1D34_currentParty[0] = 2;
    expected.m1D34_currentParty[1] = 10;
    expected.m1D34_currentParty[2] = 0xFF;
}

static int request(void) {
    return ps1StartRequestOnDisc(&file, IMAGE, EXE, why, sizeof why);
}

static int restored(void) {
    CHECK(portBootMode() == 1);
    portStartState();
    CHECK(portBootMode() == 1 && !ps1StartState());
    EXPECT(gameState.m1930_fieldVarsBackup[255] == live[255]);
    EXPECT(gameState.m1930_fieldVarsBackup[256] == live[256]);
    EXPECT(gameState.m1930_fieldVarsBackup[511] == live[511]);
    CHECK(gameState.m1D30_partyMemberBitField == 0x415 && gameState.m1D30_partyMemberBitField != live[512]);
    for (int i = 0; i < 512; i++) CHECK(gameState.m1930_fieldVarsBackup[i] == live[i]);
    CHECK(!memcmp(&gameState, &expected, sizeof expected));
    CHECK(g_playTimeHours == 71 && g_playTimeMinutes == 59 && g_playTimeSeconds == 58);
    CHECK(g_playTimeInVsync == 15551911 && fieldBootedOnce == 1);
    CHECK(portStartMusic(33) == 73 && portStartMusic(33) == 33);
    portStartPrepare();
    CHECK(portBootMode() == -1);
    return 0;
}

/* Every failure below must leave the first room armed and the current
 * game and drive alone. The final boot checks the whole original record. */
static int refused(const char* part) {
    CHECK(!request());
    CHECK(strstr(why, part) && !strchr(why, '\n') && why[strlen(why) - 1] == '.');
    CHECK(ps1StartBootMode() == 1);
    CHECK(gameState.m1924_gold == 23 && !fieldBootedOnce && g_playTimeInVsync == 55);
    CHECK(!swaps && !reloads && drive == 1);
    return 0;
}

static int refusals(void) {
    uint8_t* kernel = at(PS1_gameState, sizeof(GameState));
    uint8_t* vars = at(PS1_fieldVars, sizeof live);
    uint8_t* party = at(PS1_currentParty, 12);
#define RECORD(field) (kernel + offsetof(GameState, field))
    const struct { uint8_t* p; unsigned width; uint32_t value; const char* reason; } bad[] = {
        {at(PS1_fieldMapNumber, 4), 4, 490, "title"},
        {at(PS1_fieldMapNumber, 4), 4, 0x8000 + 490, "title"},
        {at(PS1_fieldMapNumber, 4), 4, 0xC000 + 730, "room"},
        {at(PS1_fieldMapNumber, 4), 4, 0x400, "room"},
        {at(PS1_fieldMapNumber, 4), 4, 0x10001, "room"},
        {at(PS1_fieldMoviePlayerStatus, 4), 4, 0, "movie"},
        {at(PS1_g_menuIdToOpen, 4), 4, 0x80, "menu"},
        {at(PS1_g_menuIdToOpen, 4), 4, 0, "menu"},
        {party, 4, 0xFF, "leader"}, {party, 4, 11, "member"},
        {party + 4, 4, 0x100, "member"}, {party + 8, 4, 0x1FF, "member"},
        {vars + 82 * 2, 2, 2, "disc"}, {vars + 82 * 2, 2, 0x100, "disc"},
        {vars, 2, 128, "story"},
        {at(PS1_currentlyPlayingMusic, 4), 4, 74, "music"},
        {at(PS1_currentlyPlayingMusic, 4), 4, 0x10000, "music"},
        {at(PS1_g_playTimeInVsync, 4), 4, 216000000, "time"},
        {at(PS1_g_playTimeInVsync, 4), 4, UINT32_MAX, "time"},
        {at(PS1_g_playTimeSeconds, 1), 1, 60, "time"},
        {at(PS1_g_playTimeMinutes, 1), 1, 60, "time"},
        {at(PS1_g_playTimeHours, 1), 1, 100, "time"},
        {at(PS1_g_playTimeHours, 1), 1, 101, "time"},
        {RECORD(m1924_gold), 4, 10000000, "gold"}, {RECORD(m1924_gold), 4, UINT32_MAX, "gold"},
        {RECORD(m0_names[0]), 1, 0x0F, "name"}, {RECORD(m0_names[1]), 1, 'Z', "name"},
        {RECORD(m0_names[30][1]), 1, 'A', "name"},
        {RECORD(m26C_party[9].m56_battleCommandLoadout), 1, 11, "character"},
        {RECORD(m26C_party[10].mA0_gearNum), 1, 20, "Gear"},
        {RECORD(m26C_party[1].m62_Level), 1, 0, "character"},
        {RECORD(m26C_party[8].m48_expToNextLevel2), 4, 0, "character"},
        {RECORD(m16C0_abilities[9].m17_energyPerTurn), 1, 8, "character"},
        {RECORD(m978_gears[19].m2_frame), 1, 128, "Gear"},
        {RECORD(m978_gears[8].m60_hp), 4, 100000, "Gear"},
        {RECORD(m978_gears[0].m4_slotItem[3]), 1, 1, "Gear"},
        {RECORD(m978_gears[2].m9_accessorySlots[2]), 1, 128, "Gear"},
        {RECORD(m2026_inventory0Ids[149]), 1, 128, "item"},
        {RECORD(m1D9C_inventory1Ids[99]), 1, 128, "item"},
        {RECORD(m1EC8_inventory2Ids[199]), 1, 128, "item"},
        {RECORD(m2120_inventory3Ids[99]), 1, 128, "item"},
        {RECORD(m221A_inventory4Ids[149]), 1, 128, "item"},
        {RECORD(m1820_worldmapPosition[0]), 2, 0x8000, "world map"},
        {bootPointer(), 4, 0x801FFFFC, "program"}, {bootPointer(), 4, 0xC0000000, "program"},
        {boot + 0x18, 4, UINT32_MAX, "program"}, {boot + 0x1C, 4, UINT32_MAX, "program"},
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        uint8_t saved[4], bytes[4];
        put32(bytes, bad[i].value);
        memcpy(saved, bad[i].p, bad[i].width);
        memcpy(bad[i].p, bytes, bad[i].width);
        CHECK(!refused(bad[i].reason));
        memcpy(bad[i].p, saved, bad[i].width);
    }
    memset(RECORD(m0_names[3]), 'A', XG_PARTY_NAME);
    CHECK(!refused("name"));
    memset(RECORD(m0_names[3]), 0, XG_PARTY_NAME);
#undef RECORD

    uint8_t* loaded = at(BASE, OVERLAY);
    const char* reasons[] = {"code", "movie", "world map", "fight", "fight"};
    for (int i = 1; i < 5; i++) {
        memcpy(loaded, overlays[i], OVERLAY);
        CHECK(!refused(reasons[i]));
    }
    memset(loaded, 0, OVERLAY);
    CHECK(!refused(reasons[0]));
    /* Eight votes plus nine matching constant probes do not make a field. */
    for (int i = 0; i < 17; i++) {
        size_t offset = 0x1800 + i * 0x580;
        if (i < 8) memcpy(loaded + offset, overlays[0] + offset, 64);
        else memset(overlays[0] + offset, 0, 64);
    }
    CHECK(!refused("code"));
    fixture();
    moduleBytes = 0x1800 + 16 * 0x580 + 63;
    CHECK(!refused("code"));
    moduleBytes = OVERLAY;
    noTables = 1;
    CHECK(!refused("tables"));
    noTables = 0;
    online = 1;
    CHECK(!refused("netplay"));
    online = 0;
    CHECK(!restarts);
    running = busy = 1;
    CHECK(!refused("busy"));
    CHECK(restarts == 1);
    running = busy = 0;
    file.size = PS1_STATE_LIMIT + 1;
    CHECK(!refused("too large"));
    file.size = sizeof memory - 1;
    CHECK(!refused("cut short"));
    file.size = sizeof memory;
    memset(at(LOAD, PROGRAM), 0, PROGRAM);
#ifdef VERSION_JP
    memcpy(memory, "SLUS_006.64", 11);
    CHECK(!refused("US save state"));
#else
    memcpy(memory, "SLPS_011.60", 11);
    CHECK(!refused("Japanese save state"));
#endif
    fixture();
    CHECK(!ps1StartRequest("missing/ps1starttest.state", why, sizeof why) && strstr(why, "read"));
    CHECK(!ps1StartRequestOnDisc(&file, IMAGE, "missing", why, sizeof why) && strstr(why, "program"));
    return 0;
}

int main(void) {
    CHECK(!testSetEnv("XG_FIELD", "") && !testSetEnv("XG_BOOT_MODE", ""));
    CHECK(!testSetEnv("XG_GAMESTATE", "0x1924=17") && !testSetEnv("XG_MUSIC", "23"));
    fixture();
    gameState.m1924_gold = 23;
    g_playTimeInVsync = 55;
    CHECK(ps1StartBootMode() == -1);
    CHECK(request() && !*why);
    CHECK(!refusals());
    memset(memory, 0, sizeof memory); /* no borrowed data survives a request */
    portStartPrepare();
    CHECK(drive == 2 && swaps == 1 && reloads == 1);
    CHECK(!restored());

    /* Read a file on the mounted disc, with only the last nine votes.
     * A native save or verify pass leaves the request in place. */
    fixture();
    for (int i = 0; i < 8; i++) at(BASE, OVERLAY)[0x1800 + i * 0x580 + 63] ^= 1;
    const char* path = "ps1starttest.state";
    FILE* out = fopen(path, "wbx");
    CHECK(out);
    size_t written = fwrite(memory, 1, sizeof memory, out);
    CHECK(!fclose(out) && written == sizeof memory);
    running = 1;
    int ok = ps1StartRequest(path, why, sizeof why);
    CHECK(!remove(path));
    CHECK(ok && !*why && restarts == 2);
    running = 0;
    optionsStateIo(NULL);
    portStartPrepare();
    CHECK(swaps == 1 && reloads == 2 && !restored());

    /* Disc 1 is missing. The game must record the disc really in the drive. */
    fixture();
    memset(at(PS1_fieldVars, sizeof live) + 2 * 82, 0, 2);
    put32(at(PS1_currentlyPlayingMusic, 4), 0xFF);
    *at(PS1_g_playTimeHours, 1) = 100;
    *at(PS1_g_playTimeMinutes, 1) = *at(PS1_g_playTimeSeconds, 1) = 0;
    put32(at(PS1_g_playTimeInVsync, 4), 215999999);
    other = 0;
    CHECK(request());
    portStartPrepare();
    CHECK(swaps == 2 && reloads == 3 && drive == 2);
    portStartState();
    CHECK(gameState.m1930_fieldVarsBackup[82] == 1 && gameState.m2322_previouslyPlayingMusic == 0xFF);
    CHECK(portStartMusic(17) == 17 && g_playTimeHours == 100 && g_playTimeInVsync == 215999999);
    other = 1;
    CHECK(request());
    portStartPrepare();
    portStartState();
    CHECK(drive == 1 && gameState.m1930_fieldVarsBackup[82] == 0);
    CHECK(request());
    loading = 1;
    optionsStateIo(NULL);
    CHECK(portBootMode() == -1 && !ps1StartState());
    portStartPrepare();
    CHECK(swaps == 3 && reloads == 4);
    CHECK(request());
    ps1StartCancel();
    CHECK(ps1StartBootMode() == -1 && !ps1StartState());
    printf("ps1starttest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
