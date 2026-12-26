/* A small portable slot at the field's actual safe point. As in stateportabletest,
 * supply a synthetic schema in the cache normally filled from the game image. */
#include <stddef.h>
#include "system/stateportable.c"
#include "test/env.h"
#include "../partychange.c"
#include "../resume.c"
#include "../../main/statetypes.c"

extern int checks, failures;
static char why[300];
#define CHECK_DETAIL (why[0] ? why : writer == NATIVE ? "native slot" : writer == MOVED ? "moved slot" : "legacy slot")
#include "test/check.h"

/* Only the unused image identification path in stateportable.c needs these. */
PortModule portModules[1];
const int portModuleCount = 0;
unsigned char pcScratchpad[1];
unsigned char* portHeapStart(void) { return NULL; }
unsigned char* portHeapEnd(void) { return NULL; }
unsigned char* gameStackBase(void) { return NULL; }
size_t gameStackSize(void) { return 0; }
void stateServe(void) {}

extern s32 partyHeapTokens[32];
extern u8 menuToEnter;
void snapshotPartyRoom(int load);

typedef __typeof__(fieldMenu) Menu;
typedef __typeof__(fieldPartyChange) Change;
typedef struct {
    Menu menu;
    Change change;
} FieldBss;

/* A different writer put the hold first and the menu after the request.
 * An older writer had just the menu. The reader always uses the real types. */
typedef struct {
    PcPartyChangeHold hold;
    u8 openingParty[3];
    u8 requested;
} MovedChange;
typedef struct {
    MovedChange change;
    Menu menu;
} MovedBss;

typedef struct {
    s32 safePointId, g_playTimeInVsync;
    s32 currentParty[3], partyFieldActorIds[3], asyncPartyCharacterLoadingTable[3];
    u8 party[3], menuToEnter;
} MainBss;

typedef struct {
    s32 count;
    MainBss main;
    s32 id;
    union {
        FieldBss field;
        MovedBss moved;
        Menu legacy;
    };
} Modules;

enum Layout { NATIVE, MOVED, LEGACY, LAYOUTS };
static Modules modules[LAYOUTS]; /* distinct addresses for every module section */
static enum Layout writer;
static uint64_t hashes[LAYOUTS];
static char dir[1024], path[1100];

void partyMenuWriter(int convert, int legacy) {
    writer = legacy ? LEGACY : convert ? MOVED : NATIVE;
}

int partyMenuStateStart(const char* scratch) {
    int n = snprintf(dir, sizeof dir, "%s/menu-XXXXXX", scratch);
    CHECK(n > 0 && (size_t)n < sizeof dir && mkdtemp(dir));
    CHECK(!testSetEnv("XG_STATE_KEY", "none") && !testSetEnv("XG_STATE_DIR", dir));
    CHECK(stateSlotPath(1, path, sizeof path));
    snprintf(own.path, sizeof own.path, "%s/build.json", dir);
    own.known = 1;
    return 0;
}

void partyMenuStateEnd(void) {
    stateSchemaFree(own.schema);
    own.schema = NULL;
    for (int i = 0; i < LAYOUTS; i++) {
        if (!hashes[i]) continue;
        char schema[1100], mac[1120];
        if (stateSchemaFilePath(hashes[i], schema, sizeof schema)) {
            snprintf(mac, sizeof mac, "%s.mac", schema);
            EXPECT(SDL_RemovePath(mac));
            EXPECT(SDL_RemovePath(schema));
        }
    }
    char schemas[1100];
    snprintf(schemas, sizeof schemas, "%s/schemas", dir);
    EXPECT(SDL_RemovePath(schemas));
    EXPECT(SDL_RemovePath(own.path));
    EXPECT(SDL_RemovePath(path));
    EXPECT(SDL_RemovePath(dir));
}

static size_t fieldSize(enum Layout layout) {
    return layout == LEGACY ? sizeof(Menu) : layout == MOVED ? sizeof(MovedBss) : sizeof(FieldBss);
}

/* state_schema.py describes a module variable by its section, address and type.
 * PC-only fields have no retail offset, so the converter must use their names. */
static int useSchema(enum Layout layout) {
    Modules* m = &modules[layout];
    int moved = layout == MOVED;
    struct {
        const char *module, *section, *name, *type;
        void* at;
        size_t size;
    } vars[] = {
        {"main", "data", "g_menuOpenCount", "s32", &m->count, sizeof m->count},
#define MAIN(member, type) {"main", "bss", #member, #type, &m->main.member, sizeof m->main.member}
        MAIN(safePointId, s32), MAIN(g_playTimeInVsync, s32), MAIN(currentParty, slots),
        MAIN(partyFieldActorIds, slots), MAIN(asyncPartyCharacterLoadingTable, slots),
        MAIN(party, ids), MAIN(menuToEnter, u8),
#undef MAIN
        {"field", "data", "g_menuIdToOpen", "s32", &m->id, sizeof m->id},
        {"field", "bss", "fieldMenu", "menu", moved ? &m->moved.menu : &m->field.menu, sizeof(Menu)},
        {"field", "bss", "fieldPartyChange", "change", moved ? (void*)&m->moved.change : (void*)&m->field.change,
         moved ? sizeof(MovedChange) : sizeof(Change)},
    };
#define MEMBER(name, type) "{\"name\":\"" #name "\",\"type\":\"" #type "\",\"off\":%zu}"
    /* Keep the DWARF declaration order as well as the offsets. A converter
     * that matches members by position would exchange hold and requested. */
    char change[512] = "";
    int length = 0;
    if (moved) {
        length = snprintf(change, sizeof change,
            "\"change\":{\"k\":\"struct\",\"size\":%zu,\"fields\":[" MEMBER(hold, hold) ","
            MEMBER(openingParty, ids) "," MEMBER(requested, u8) "]},",
            sizeof(MovedChange), offsetof(MovedChange, hold), offsetof(MovedChange, openingParty),
            offsetof(MovedChange, requested));
    } else if (layout == NATIVE) {
        length = snprintf(change, sizeof change,
            "\"change\":{\"k\":\"struct\",\"size\":%zu,\"fields\":[" MEMBER(requested, u8) ","
            MEMBER(openingParty, ids) "," MEMBER(hold, hold) "]},",
            sizeof(Change), offsetof(Change, requested), offsetof(Change, openingParty), offsetof(Change, hold));
    }
    CHECK(length >= 0 && (size_t)length < sizeof change);
    char json[4096];
#define ADDR(p) ((uintptr_t)(p) - stateImageBias())
#define RANGE(v) ADDR(&(v)), ADDR(&(v)) + sizeof(v)
    int n = snprintf(json, sizeof json,
        "{\"version\":\"" SCHEMA_VERSION "\",\"regions\":{\"heapArena\":[%zu,%zu]},"
        "\"sections\":{\"main.data\":[%zu,%zu],\"main.bss\":[%zu,%zu],"
        "\"field.data\":[%zu,%zu],\"field.bss\":[%zu,%zu]},"
        "\"types\":{\"u8\":{\"k\":\"int\",\"size\":1},\"s32\":{\"k\":\"int\",\"size\":4,\"signed\":true},"
        "\"u32\":{\"k\":\"int\",\"size\":4},\"ptr\":{\"k\":\"ptr\",\"size\":%zu},"
        "\"uptr\":{\"k\":\"addr\",\"size\":%zu},\"ids\":{\"k\":\"arr\",\"of\":\"u8\",\"n\":3,\"size\":%zu},"
        "\"slots\":{\"k\":\"arr\",\"of\":\"s32\",\"n\":3,\"size\":%zu},"
        "\"hold\":{\"k\":\"struct\",\"size\":%zu,\"fields\":[" MEMBER(since, u32) "," MEMBER(phase, s32) "]},"
        "%s\"menu\":{\"k\":\"struct\",\"size\":%zu,\"fields\":[" MEMBER(menuBuffer, ptr) "," MEMBER(heapTop, uptr) ","
        MEMBER(walkMeshCopy, ptr) "," MEMBER(mechaState, ptr) "," MEMBER(sfxLoops, u32) "," MEMBER(wideKind, s32) "]}},"
        "\"variables\":[",
        RANGE(partyHeapTokens), RANGE(m->count), RANGE(m->main), RANGE(m->id), ADDR(&m->field),
        ADDR(&m->field) + fieldSize(layout), sizeof(void*), sizeof(uptr), sizeof fieldPartyChange.openingParty,
        sizeof currentParty, sizeof(PcPartyChangeHold), offsetof(PcPartyChangeHold, since),
        offsetof(PcPartyChangeHold, phase), change, sizeof(Menu),
        offsetof(Menu, menuBuffer), offsetof(Menu, heapTop), offsetof(Menu, walkMeshCopy),
        offsetof(Menu, mechaState), offsetof(Menu, sfxLoops), offsetof(Menu, wideKind));
    CHECK(n > 0 && (size_t)n < sizeof json);
    for (size_t i = 0; i < sizeof vars / sizeof vars[0]; i++) {
        if (layout == LEGACY && !strcmp(vars[i].name, "fieldPartyChange")) continue;
        int len = snprintf(json + n, sizeof json - n,
            "%s{\"module\":\"%s\",\"section\":\"%s\",\"name\":\"%s\",\"tid\":\"%s\",\"addr\":%zu,\"size\":%zu}",
            i ? "," : "", vars[i].module, vars[i].section, vars[i].name, vars[i].type, ADDR(vars[i].at), vars[i].size);
        CHECK(len > 0 && (size_t)len < sizeof json - n);
        n += len;
    }
#undef MEMBER
#undef RANGE
#undef ADDR
    CHECK((size_t)n + 3 <= sizeof json);
    memcpy(json + n, "]}", 3);
    n += 2;
    stateSchemaFree(own.schema);
    own.schema = stateSchemaParseAt(json, n, stateImageBias(), why, sizeof why);
    CHECK(own.schema);
    CHECK((stateSchemaVarById(own.schema, "field:pc:fieldPartyChange") == ST_NONE) == (layout == LEGACY));
    own.hash = hashes[layout] = stateHash(json, n, 0);
    stateDigest((const uint8_t*)json, n, own.digest);
    own.filed = 0;
    SDL_SetInitialized(&own.init, true);
    CHECK(SDL_SaveFile(own.path, json, n));
    return 0;
}

/* The module chunks of memoryRegions, with just the variables used here. */
typedef struct {
    uint8_t data[sizeof(Modules) + 4 * STATE_CHUNK_HEAD(sizeof "mem.field.data" - 1)];
    size_t size;
} Body;

static void chunk(Body* b, const char* tag, const void* data, size_t size) {
    b->size += stateChunkHead(b->data + b->size, (const uint8_t*)tag, (int)strlen(tag), size);
    memcpy(b->data + b->size, data, size);
    b->size += size;
}

static void capture(Body* b, enum Layout layout) {
    Modules* m = &modules[layout];
    m->count = g_menuOpenCount;
    m->main.safePointId = safePointId;
    m->main.g_playTimeInVsync = g_playTimeInVsync;
    m->main.menuToEnter = menuToEnter;
    memcpy(m->main.currentParty, currentParty, sizeof currentParty);
    memcpy(m->main.partyFieldActorIds, partyFieldActorIds, sizeof partyFieldActorIds);
    memcpy(m->main.asyncPartyCharacterLoadingTable, asyncPartyCharacterLoadingTable,
           sizeof asyncPartyCharacterLoadingTable);
    memcpy(m->main.party, gameState.m1D34_currentParty, sizeof m->main.party);
    m->id = g_menuIdToOpen;
    if (layout == MOVED) {
        m->moved.menu = fieldMenu;
        m->moved.change.hold = fieldPartyChange.hold;
        memcpy(m->moved.change.openingParty, fieldPartyChange.openingParty, sizeof fieldPartyChange.openingParty);
        m->moved.change.requested = fieldPartyChange.requested;
    } else if (layout == LEGACY) {
        m->legacy = fieldMenu;
    } else {
        m->field.menu = fieldMenu;
        m->field.change = fieldPartyChange;
    }
    b->size = 0;
    chunk(b, "mem.main.data", &m->count, sizeof m->count);
    chunk(b, "mem.main.bss", &m->main, sizeof m->main);
    chunk(b, "mem.field.data", &m->id, sizeof m->id);
    chunk(b, "mem.field.bss", &m->field, fieldSize(layout));
    memset(m, 0, sizeof *m);
}

static int take(StateChunkIter* it, const char* tag, void* dest, size_t n) {
    StateChunk c;
    CHECK(stateChunkNext(it, &c) && stateChunkIs(&c, tag) && c.size == n);
    memcpy(dest, c.data, n);
    return 0;
}

/* Expectations only. Nothing is restored from these. */
static Change expectedChange;
static Menu expectedMenu;
static s32 expectedPoint, expectedId, expectedCount;

static int saveSlot(void) {
    Body body;
    StatePortable trailer;
    StateHeader h = {.disc = 1, .mode = PC_SAFE_MODE(PC_SAFE_FIELD)};
#ifdef VERSION_JP
    memcpy(h.region, "JP", 3);
#else
    memcpy(h.region, "US", 3);
#endif
    memcpy(h.buildId, stateBuildId(), sizeof h.buildId);
    h.buildId[0] ^= writer; /* distinguish the synthetic builds */
    CHECK(!useSchema(writer));
    capture(&body, writer);
    CHECK(statePortableMake(body.data, body.size, &trailer, why, sizeof why));
    h.bodySize = body.size;
    h.bodyHash = stateHash(body.data, body.size, 0);
    int ok = stateFileWritePortable(path, &h, NULL, body.data, &trailer, why, sizeof why);
    statePortableFree(&trailer);
    CHECK(ok);
    return 0;
}

void stateSafePark(void) {
    if (safePointId == (PC_SAFE_FIELD | PC_SAFE_SUB_PARTY) && fieldPartyChange.requested && !g_menuOpenCount) {
        EXPECT(fieldPartyChange.hold.since != 0 && fieldPartyChange.hold.phase == SPENT);
    }
    snapshotPartyRoom(0);
    expectedPoint = safePointId;
    expectedId = g_menuIdToOpen;
    expectedCount = g_menuOpenCount;
    expectedMenu = fieldMenu;
    expectedChange = writer == LEGACY ? (Change){0} : fieldPartyChange;
    EXPECT(!saveSlot());
}

static int restoreBody(const uint8_t* body, size_t size) {
    StateChunkIter it;
    MainBss main;
    FieldBss field;
    stateChunkBegin(&it, body, size);
    CHECK(!take(&it, "mem.main.data", &g_menuOpenCount, sizeof g_menuOpenCount));
    CHECK(!take(&it, "mem.main.bss", &main, sizeof main));
    CHECK(!take(&it, "mem.field.data", &g_menuIdToOpen, sizeof g_menuIdToOpen));
    CHECK(!take(&it, "mem.field.bss", &field, sizeof field) && it.pos == size);
    safePointId = main.safePointId;
    g_playTimeInVsync = main.g_playTimeInVsync;
    menuToEnter = main.menuToEnter;
    memcpy(currentParty, main.currentParty, sizeof currentParty);
    memcpy(partyFieldActorIds, main.partyFieldActorIds, sizeof partyFieldActorIds);
    memcpy(asyncPartyCharacterLoadingTable, main.asyncPartyCharacterLoadingTable,
           sizeof asyncPartyCharacterLoadingTable);
    memcpy(gameState.m1D34_currentParty, main.party, sizeof main.party);
    fieldMenu = field.menu;
    fieldPartyChange = field.change;
    CHECK(safePointId == expectedPoint && g_menuIdToOpen == expectedId && g_menuOpenCount == expectedCount);
    CHECK(fieldPartyChange.requested == expectedChange.requested);
    CHECK(!memcmp(fieldPartyChange.openingParty, expectedChange.openingParty, sizeof fieldPartyChange.openingParty));
    CHECK(fieldPartyChange.hold.since == expectedChange.hold.since);
    CHECK(fieldPartyChange.hold.phase == expectedChange.hold.phase);
    CHECK(fieldMenu.menuBuffer == expectedMenu.menuBuffer && fieldMenu.heapTop == expectedMenu.heapTop);
    CHECK(fieldMenu.walkMeshCopy == expectedMenu.walkMeshCopy && fieldMenu.mechaState == expectedMenu.mechaState);
    CHECK(fieldMenu.sfxLoops == expectedMenu.sfxLoops && fieldMenu.wideKind == expectedMenu.wideKind);
    snapshotPartyRoom(1);
    pcResumeGame();
    return 0;
}

static int readSlot(StateFileImage* image, uint8_t** body, StateConvertResult* result) {
    StateHeader h;
    uint64_t hash;
    int32_t point;
    CHECK(stateFileImageRead(path, image, why, sizeof why));
    CHECK(stateFileImageBody(image, 0, &h, body, why, sizeof why));
    CHECK(stateFileImagePortableHeader(image, &hash, &point, why, sizeof why));
    CHECK(hash == hashes[writer] && point == expectedPoint);
    int sameBuild = !memcmp(h.buildId, stateBuildId(), sizeof h.buildId);
    CHECK(image->trusted && sameBuild == (writer == NATIVE));

    /* Discard the old timeline. In particular leave a pending free-play
     * request in both live memory and the template for the legacy load. */
    safePointId = 0;
    g_menuIdToOpen = 0xFF;
    g_menuOpenCount = !expectedCount;
    menuToEnter = 0;
    pcFieldMenuKeep(NULL, (uptr)partyHeapTokens, partyHeapTokens, partyHeapTokens, 0x20, 1);
    fieldPartyChange = (Change){.requested = !expectedChange.requested, .openingParty = {1, 4, 5},
                                .hold = {99, TIMING}};
    if (sameBuild) return restoreBody(*body, h.bodySize);

    Body now;
    CHECK(!useSchema(NATIVE));
    CHECK(statePortableCanLoad(&h, image, path, why, sizeof why));
    capture(&now, NATIVE);
    CHECK(statePortableConvertEx(&h, *body, image, path, now.data, now.size, 0, result, why, sizeof why));
    CHECK(result->safePoint == point && !result->encodeWarningCount);
    CHECK(result->decodeWarningCount == (writer == LEGACY));
    if (writer == LEGACY) {
        CHECK(result->decodeWarnings[0].count == 1);
        CHECK(!strcmp(result->decodeWarnings[0].text, "variable not in the state (left zero)"));
    }
    return restoreBody(result->body, result->size);
}

int loadPartyMenuState(void) {
    StateFileImage image = {0};
    uint8_t* body = NULL;
    StateConvertResult result = {0};
    int failed = readSlot(&image, &body, &result);
    stateConvertResultFree(&result);
    free(body);
    stateFileImageFree(&image);
    return failed;
}
