/* Which save states load here, and which only another version of the port loads (savestate.h otherVersionOnly):
 * real slot files through stateusable.c, stateslots.c and stateportable.c (these two included: this build's schema
 * is a fixture, and their reads can fail). Every state refused for a reason of its own (the other engine, region or
 * disc, another disc image, damage) is an earlier version's without a safe point too, so the field must tell those
 * reasons from that one. */
#define XG_STATE_DEFINE /* stateslots.c defines some: not weak here (savestate.h) */
#include "../statefile.h"

#include <stdio.h>

/* What cannot be read while it is set, the file as it was (another program has it): a schema in the save folder,
 * its MAC, a state's body, a state's MAC. */
enum { NOTHING, SCHEMA, SCHEMA_MAC, BODY, STATE_MAC };
static int unread;
static int schemaReads; /* the looks at the save folder's schemas */

static int testSchemaRead(const char* path, uint8_t** json, size_t* n, int* trusted, char* why, size_t whySize) {
    schemaReads++;
    if (unread == SCHEMA) {
        *json = NULL;
        snprintf(why, whySize, "there is no such file");
        return 0;
    }
    int ok = stateSchemaFileReadTrusted(path, json, n, trusted, why, whySize);
    *trusted = *trusted && unread != SCHEMA_MAC;
    return ok;
}

static int testBodyCheck(const char* path, char* why, size_t whySize) {
    if (unread == BODY) {
        snprintf(why, whySize, "the file cannot be read");
        return 0;
    }
    return stateFileCheckStored(path, why, whySize);
}

static int testTrusted(const char* path) {
    return unread != STATE_MAC && stateFileTrusted(path);
}

static int testImageRead(const char* path, StateFileImage* f, char* why, size_t whySize) {
    if (!stateFileImageRead(path, f, why, whySize)) {
        return 0;
    }
    if (unread == STATE_MAC) {
        f->trusted = 0;
    }
    return 1;
}

#define stateSchemaFileReadTrusted testSchemaRead
#define stateFileCheckStored testBodyCheck
#define stateFileTrusted testTrusted
#define stateFileImageRead testImageRead
#include "../stateportable.c"
#include "../stateslots.c"
#undef stateSchemaFileReadTrusted
#undef stateFileCheckStored
#undef stateFileTrusted
#undef stateFileImageRead

#include "../../cd/cd.h"
#include "../../cd/verify.h"

#ifdef VERSION_JP
#define HERE "JP"
#define ELSEWHERE "US"
#define ELSEWHERE_NAME "US"
#else
#define HERE "US"
#define ELSEWHERE "JP"
#define ELSEWHERE_NAME "Japanese"
#endif
#define NOW "2026.12.24.0" /* this version (XG_APP_VERSION) */
#define BEFORE "2026.11.20" /* an earlier one */

/* ---- what the sources under test name of the game ---- */

PortModule portModules[1];
const int portModuleCount = 0;
unsigned char pcScratchpad[1];
unsigned char* portHeapStart(void) { return NULL; }
unsigned char* portHeapEnd(void) { return NULL; }
unsigned char* gameStackBase(void) { return NULL; }
size_t gameStackSize(void) { return 0; }
void pcResumeGame(void) {}
void stateServe(void) {}
static char notice[200], noticeWhy[200]; /* the last corner notice, and its reason */
void presentNotice(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vsnprintf(notice, sizeof notice, fmt, args);
    va_end(args);
    noticeWhy[0] = '\0';
}
void presentNoticeWhy(const char* why, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vsnprintf(notice, sizeof notice, fmt, args);
    va_end(args);
    snprintf(noticeWhy, sizeof noticeWhy, "%s", why);
}
/* the settings menu (system/uihooks.h): none here, a state's place as its header has it */
void uiPlaceOfState(int mode, int room, const char* label, const char* safePlace, char* out, int size) {
    snprintf(out, (size_t)size, "%s", label != NULL ? label : safePlace);
}
void stateLog(const char* fmt, ...) { abort(); }
int stateLogOn(void) { abort(); }
int stateAddressesMove(void) { abort(); }
uint8_t* stateThumbnail(void) { return NULL; }
uint8_t* stateCapture(size_t* size, uint32_t flags) { abort(); }
int stateVerified(const StateHeader* h, const uint8_t* body, char* why, size_t size) { abort(); } /* (a load's) */
void stateRequestDropSave(int slot) {}
int engineThis(void) { return ENGINE_ORIGINAL; }
const char* engineTitle(int e) { return e == ENGINE_ENHANCED ? "Enhanced" : "Original"; }
const char* engineExecutable(int e) { (void)e; return NULL; }

/* The drive has the release's Disc 1; its Disc 2 can be put in when discTwo is set. */
enum { DISC_ONE = 0x11, DISC_TWO = 0x22, DISC_MOD = 0x33 };
static int discTwo;
int cdBootDiscNumber(void) { return 1; }
const char* cdSwapPath(int which) { return which == 1 && discTwo ? "disc2.cue" : NULL; }
int cdVerifyImage(const char* path, CdImageInfo* info, char* why, size_t size) {
    memset(info, 0, sizeof *info);
    info->disc = 2;
    memcpy(info->region, HERE, 3);
    return 1;
}
uint64_t stateDiscIdentity(const char* path) { return path == NULL ? DISC_ONE : DISC_TWO; }

/* ---- the states ---- */

static int failures;
#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "stateusabletest:%d: %s failed\n", __LINE__, #expr); \
        failures++; \
    } \
} while (0)

enum { BODY_SIZE = 512 };

/* A save's description and header (checkDeleteDuringSave): this build's, as a slot of this version. */
void stateFillAbout(StateAbout* about) {
    *about = (StateAbout){.room = 14, .step = 10, .party = {0, -1, -1}, .level = {4, 0, 0}};
}

void stateFillHeader(StateHeader* h, size_t size, const uint8_t* body) {
    memset(h, 0, sizeof *h);
    memcpy(h->buildId, stateBuildId(), sizeof h->buildId);
    snprintf(h->region, sizeof h->region, "%s", HERE);
    h->disc = 1;
    h->discId = DISC_ONE;
    snprintf(h->appVersion, sizeof h->appVersion, "%s", NOW);
    snprintf(h->label, sizeof h->label, "Label");
    h->bodySize = size;
    h->bodyHash = stateHash(body, size, 0);
}

/* Whose schema a state's trailer names; NONE: it has no trailer (no safe point in it). */
enum { NONE, OWN, FILED, MISSING, UNTRUSTED, MISNAMED, SCHEMAS };
static uint64_t schemaHash[SCHEMAS];

/* What is done to its file afterwards: its last byte (the body's, or its trailer's) changed, that byte cut off,
 * or its label changed, which leaves it whole but without this installation's MAC. */
enum { AS_WRITTEN, LAST_BYTE, CUT_SHORT, NOT_OURS };

typedef struct {
    int slot;
    const char* what;
    int ownBuild;
    const char* version;
    int engine;
    const char* region; /* NULL: this build's */
    int disc;
    uint64_t discId;
    int schema;
    int then;
    int usable, only;    /* expected: it loads here, only another version loads it */
    const char* why;     /* in the reason given; NULL: none */
    const char* refusal; /* the same in a few words; NULL: that this version cannot convert it, if it does not load */
} Case;

static char dir[80];

static void casePath(const Case* c, char* path, size_t size) {
    if (c->slot == STATE_REPLACED) {
        snprintf(path, size, "%s/slot3.replaced.xgs", dir);
    } else {
        CHECK(stateSlotPath(c->slot, path, size));
    }
}

static int put(const Case* c) {
    char path[1100], why[300] = "";
    uint8_t body[BODY_SIZE];
    StateHeader h = {0};
    for (int i = 0; i < BODY_SIZE; i++) {
        body[i] = (uint8_t)(i * i * 31 + c->slot); /* (it does not pack: the file's end is the body's) */
    }
    memcpy(h.buildId, stateBuildId(), sizeof h.buildId);
    h.buildId[0] ^= !c->ownBuild;
    snprintf(h.region, sizeof h.region, "%s", c->region != NULL ? c->region : HERE);
    h.disc = c->disc != 0 ? (uint32_t)c->disc : 1;
    h.discId = c->discId != 0 ? c->discId : h.disc == 2 ? DISC_TWO : DISC_ONE;
    snprintf(h.discName, sizeof h.discName, "%s", c->discId == DISC_MOD ? "a mod" : "the release");
    h.engine = (uint32_t)c->engine;
    snprintf(h.appVersion, sizeof h.appVersion, "%s", c->version);
    snprintf(h.label, sizeof h.label, "Label");
    h.bodySize = BODY_SIZE;
    h.bodyHash = stateHash(body, BODY_SIZE, 0);
    StatePortable trailer = {.schemaHash = schemaHash[c->schema], .safePoint = 2};
    if (c->schema != NONE) {
        /* Give portable test states a non-zero schemaDigest so XGSIGN covers them cleanly. */
        uint8_t tag[8];
        for (int i = 0; i < 8; i++) tag[i] = (uint8_t)(trailer.schemaHash >> (8 * i));
        stateDigest(tag, sizeof tag, trailer.schemaDigest);
    }
    casePath(c, path, sizeof path);
    int ok = stateFileWritePortable(path, &h, NULL, body, c->schema != NONE ? &trailer : NULL, why, sizeof why);
    if (ok && c->then != AS_WRITTEN) {
        size_t n = 0;
        uint8_t* bytes = SDL_LoadFile(path, &n);
        ok = bytes != NULL && n > 1;
        if (ok && c->then == LAST_BYTE) {
            bytes[n - 1] ^= 1;
        } else if (ok && c->then == NOT_OURS) {
            /* Strip XGMAC, XGSIGN and STATE_FLAG_SIGNED to model an unsigned foreign file from another install. */
            uint32_t tp = (uint32_t)bytes[216] | ((uint32_t)bytes[217] << 8) | ((uint32_t)bytes[218] << 16) |
                          ((uint32_t)bytes[219] << 24);
            size_t strip = 0;
            if (tp >= 56 && 256 + tp <= n && memcmp(bytes + 256 + tp - 56, "XGMAC\0\0\0", 8) == 0) strip += 56;
            if (tp - strip >= 160 && 256 + tp - strip <= n &&
                memcmp(bytes + 256 + tp - strip - 160, "XGSIGN\0\0", 8) == 0) {
                strip += 160;
            }
            if (strip > 0) {
                uint32_t flags = (uint32_t)bytes[180] | ((uint32_t)bytes[181] << 8) | ((uint32_t)bytes[182] << 16) |
                                 ((uint32_t)bytes[183] << 24);
                flags &= ~STATE_FLAG_SIGNED;
                for (int i = 0; i < 4; i++) bytes[180 + i] = (uint8_t)(flags >> (8 * i));
                uint32_t tp2 = tp - (uint32_t)strip;
                for (int i = 0; i < 4; i++) bytes[216 + i] = (uint8_t)(tp2 >> (8 * i));
                memmove(bytes + 256 + tp2, bytes + 256 + tp, n - (256 + tp));
                n -= strip;
            }
        }
        ok = ok && SDL_SaveFile(path, bytes, c->then == CUT_SHORT ? n - 1 : n);
        SDL_free(bytes);
    }
    if (!ok) {
        fprintf(stderr, "stateusabletest: %s: cannot write it: %s\n", c->what, why[0] ? why : SDL_GetError());
        failures++;
    }
    return ok;
}

/* What the slot list says of it, and the slot keys' notice. */
static void look(const Case* c) {
    XgStateInfo info;
    int there = stateSlotInfo(c->slot, &info);
    int said = c->why == NULL ? info.why[0] == '\0' : strstr(info.why, c->why) != NULL;
    if (!there || info.usable != c->usable || info.otherVersionOnly != c->only || !said) {
        fprintf(stderr, "stateusabletest: %s: %s, usable %d (not %d), otherVersionOnly %d (not %d), \"%s\"%s%s\n",
                c->what, there ? "listed" : "not listed", info.usable, c->usable, info.otherVersionOnly, c->only,
                info.why, said ? "" : " without ", said || c->why == NULL ? "" : c->why);
        failures++;
    }
    stateInfoFree(&info);
    if (!there || c->slot < 1 || c->slot > STATE_SLOTS) {
        return; /* (the slot keys go through the slots alone) */
    }
    char first[200], date[32];
    stateDateText(info.savedAt, date, sizeof date);
    const char* shown = (info.ownMac || info.deviceAccepted) ? info.label : info.safePlace;
    if (c->usable) {
        snprintf(first, sizeof first, "Slot %d: %s\n%s", c->slot, shown, date);
    } else {
        snprintf(first, sizeof first, NC_("save state", "Slot %d: %s"), c->slot, shown);
    }
    const char* second = c->usable ? "" : c->refusal != NULL ? c->refusal : "This version cannot convert it";
    stateSelectSlot(c->slot);
    stateNoteSlot();
    if (strcmp(notice, first) != 0 || strcmp(noticeWhy, second) != 0) {
        fprintf(stderr, "stateusabletest: %s: the notice is \"%s\", \"%s\", not \"%s\", \"%s\"\n", c->what, notice,
                noticeWhy, first, second);
        failures++;
    }
}

/* One of each at once, so that the note's number and what the menu's button deletes show too. */
static const Case together[] = {
    {1, "this build's own state", .ownBuild = 1, .version = NOW, .schema = OWN, .usable = 1},
    {2, "another version's state", .version = BEFORE, .schema = FILED, .usable = 1},
    {3, "another version's without a safe point", .version = BEFORE, .only = 1,
     .why = "saved by version " BEFORE ", which this one cannot read"},
    {4, "the other engine's state", .version = BEFORE, .engine = ENGINE_ENHANCED, .why = "the Enhanced engine",
     .refusal = "Saved by the other engine"},
    {5, "the other region's state", .version = BEFORE, .region = ELSEWHERE, .why = "a " ELSEWHERE " state",
     .refusal = "Saved by the " ELSEWHERE_NAME " version"},
    {6, "a state of the disc that is not there", .version = BEFORE, .disc = 2, .why = "it is on Disc 2",
     .refusal = "It needs the other disc"},
    {7, "a state of another disc image", .version = BEFORE, .discId = DISC_MOD, .why = "disc image (a mod)",
     .refusal = "Made on another disc image"},
    {8, "a damaged state", .version = BEFORE, .then = LAST_BYTE, .why = "damaged",
     .refusal = "The file is damaged"},
    {9, "a state whose schema is missing", .version = BEFORE, .schema = MISSING,
     .why = "missing from the save folder"},
    {10, "a state whose schema is not trusted", .version = BEFORE, .schema = UNTRUSTED, .why = "is not trusted"},
    {STATE_UNDO, "another version's undo state", .version = BEFORE, .why = "cannot read"},
    {STATE_REPLACED, "another version's kept state", .version = BEFORE, .only = 1, .why = "cannot read"},
};

/* One after another in slot 3. */
static const Case alone[] = {
    {3, "an unversioned build's state without a safe point", .version = "", .only = 1,
     .why = "saved by another build of the port"},
    {3, "another build's state of this version without a safe point", .version = NOW, .why = "cannot read"},
    {3, "this build's state from another installation", .ownBuild = 1, .version = NOW, .schema = OWN,
     .then = NOT_OURS, .usable = 1},
    {3, "the same without a safe point", .ownBuild = 1, .version = NOW, .then = NOT_OURS,
     .why = "not saved by this installation"},
    {3, "a state cut short", .version = BEFORE, .then = CUT_SHORT, .why = "damaged",
     .refusal = "The file is damaged"},
    {3, "a state with a damaged trailer", .version = BEFORE, .schema = FILED, .then = LAST_BYTE,
     .why = "damaged", .refusal = "The file is damaged"},
    {3, "a state whose schema's file holds another", .version = BEFORE, .schema = MISNAMED,
     .why = ".xgschema) is damaged"},
    /* the longest name of a writer: XgStateInfo.why holds the whole sentence */
    {3, "an unversioned build's state whose schema is not trusted", .version = "", .schema = UNTRUSTED,
     .why = "neither a published release's nor filed by this installation"},
};

static const char* marked(const char* english) {
    return strstr(english, "%d") != NULL ? "many %s %s %d" : "one %s %s";
}

/* Another build of this version, or this one at another address, is still this version's. */
static void checkVersions(void) {
    StateHeader h;
    memset(&h, 0, sizeof h);
    CHECK(!stateThisVersions(&h)); /* (from before versions were recorded) */
    snprintf(h.appVersion, sizeof h.appVersion, "%s", BEFORE);
    CHECK(!stateThisVersions(&h));
    snprintf(h.appVersion, sizeof h.appVersion, "%s", NOW);
    CHECK(stateThisVersions(&h));
}

static void checkStates(void) {
    const int count = (int)(sizeof together / sizeof together[0]);
    char path[1100], note[2000];
    for (int i = 0; i < count; i++) {
        if (!put(&together[i])) return;
    }
    for (int i = 0; i < count; i++) {
        look(&together[i]);
    }
    /* a good schema is read once, however often the list is drawn (this build's own is not the folder's) */
    int reads = schemaReads;
    for (int i = 0; i < count; i++) {
        if (together[i].schema != UNTRUSTED) look(&together[i]);
    }
    CHECK(schemaReads == reads);

    CHECK(stateUpdateNote(BEFORE, NOW, note, sizeof note, NULL) == 2);
    CHECK(strstr(note, "(" BEFORE " to " NOW ")") != NULL);
    CHECK(strstr(note, "2 save states load only in the versions that made them") != NULL);
    CHECK(strstr(note, "during a movie, a prompt or a memory card access") != NULL);
    CHECK(strstr(note, "Memory card saves are not affected.") != NULL);
    CHECK(stateUpdateNote(BEFORE, NOW, note, sizeof note, marked) == 2);
    CHECK(strcmp(note, "many " BEFORE " " NOW " 2") == 0);

    /* Disc 2's image there: its state is refused for its version alone now */
    Case disc = together[6 - 1];
    disc.only = 1;
    disc.why = "cannot read";
    disc.refusal = NULL;
    discTwo = 1;
    look(&disc);
    CHECK(stateUpdateNote(BEFORE, NOW, note, sizeof note, NULL) == 3);
    discTwo = 0;

    /* the kept state gone: one is left */
    CHECK(stateDeleteSlot(STATE_REPLACED));
    CHECK(stateUpdateNote(BEFORE, NOW, note, sizeof note, NULL) == 1);
    CHECK(strstr(note, "One save state loads only in the version that made it") != NULL);
    CHECK(stateUpdateNote(BEFORE, NOW, note, sizeof note, marked) == 1);
    CHECK(strcmp(note, "one " BEFORE " " NOW) == 0);
    CHECK(put(&together[count - 1]));

    /* the button deletes those two and no other */
    CHECK(stateDeleteOtherVersions() == 2);
    for (int i = 0; i < count; i++) {
        casePath(&together[i], path, sizeof path);
        CHECK(SDL_GetPathInfo(path, NULL) == !together[i].only);
        if (!together[i].only) look(&together[i]);
    }
    CHECK(stateUpdateNote(BEFORE, NOW, note, sizeof note, NULL) == 0);
    CHECK(note[0] == '\0');

    for (size_t i = 0; i < sizeof alone / sizeof alone[0]; i++) {
        if (put(&alone[i])) look(&alone[i]);
        CHECK(stateUpdateNote(BEFORE, NOW, note, sizeof note, NULL) == alone[i].only);
    }
}

/* The button while a save over one of those states is still being written: the state it replaces goes, not the
 * new one. */
static void checkDeleteDuringSave(void) {
    static const Case replaced = {3, "a state saved over", .version = BEFORE, .only = 1};
    static const Case saved = {3, "the state saved over it", .ownBuild = 1, .version = NOW, .usable = 1};
    char path[1100];
    uint8_t* body = calloc(1, BODY_SIZE);
    casePath(&replaced, path, sizeof path);
    if (body == NULL || !put(&replaced)) {
        failures++;
        free(body);
        return;
    }
    stateWrite(path, "slot 3", body, BODY_SIZE, 0, 0, 3);
    CHECK(stateDeleteOtherVersions() == 1);
    CHECK(strcmp(notice, "Saved to slot 3") == 0);
    CHECK(stateReplacedSlot() == 0);
    look(&saved);
}

/* A read that fails for once refuses the state then and not until the next start: the files stay as they were. */
static void checkFailedReads(const uint8_t* filed, size_t filedSize) {
    static const struct {
        int unread;
        Case then, after;
    } reads[] = {
        {SCHEMA,
         {3, "a state while its schema cannot be read", .version = BEFORE, .schema = FILED,
          .why = ".xgschema) is damaged or cannot be read"},
         {3, "the same once it can", .usable = 1}},
        {SCHEMA_MAC,
         {3, "a state while its schema's MAC cannot be read", .version = BEFORE, .schema = FILED,
          .why = "is not trusted"},
         {3, "the same once it can", .usable = 1}},
        {BODY,
         {3, "another version's state while it cannot be read", .version = BEFORE, .why = "the file cannot be read",
          .refusal = "The file is damaged"},
         {3, "the same once it can", .only = 1, .why = "cannot read"}},
        {STATE_MAC,
         {3, "this build's state while its MAC cannot be read", .ownBuild = 1, .version = NOW,
          .why = "not saved by this installation"},
         {3, "the same once it can", .usable = 1}},
    };
    for (size_t i = 0; i < sizeof reads / sizeof reads[0]; i++) {
        char path[1100], why[300];
        CHECK(stateSchemaFilePath(schemaHash[FILED], path, sizeof path));
        CHECK(stateSchemaFileWrite(path, filed, filedSize, why, sizeof why)); /* (a new file: not looked at yet) */
        if (!put(&reads[i].then)) return;
        unread = reads[i].unread;
        look(&reads[i].then);
        unread = NOTHING;
        look(&reads[i].after);
    }
}

/* The list follows the save folder's files, and this build's own schema. */
static void checkSchemas(const uint8_t* filed, size_t filedSize, const uint8_t* untrusted, size_t untrustedSize) {
    char path[1100], mac[1110], why[300];
    Case two = together[2 - 1], ten = together[10 - 1];
    CHECK(stateSchemaFilePath(schemaHash[UNTRUSTED], path, sizeof path));
    CHECK(stateSchemaFileWrite(path, untrusted, untrustedSize, why, sizeof why)); /* (filed here, with its MAC) */
    ten.usable = 1;
    ten.why = NULL;
    look(&ten);

    CHECK(stateSchemaFilePath(schemaHash[FILED], path, sizeof path));
    look(&two);
    size_t size = 0;
    uint8_t* bytes = SDL_LoadFile(path, &size);
    CHECK(bytes != NULL && SDL_SaveFile(path, bytes, size - 1)); /* (cut short since that look, its MAC as it was) */
    SDL_free(bytes);
    two.usable = 0;
    two.why = ".xgschema) is damaged or cannot be read";
    look(&two);
    CHECK(stateSchemaFileWrite(path, filed, filedSize, why, sizeof why));
    look(&together[2 - 1]);
    snprintf(mac, sizeof mac, "%s.mac", path);
    CHECK(SDL_RemovePath(mac));
    two.why = "is not trusted";
    look(&two);
    CHECK(SDL_RemovePath(path));
    two.why = "missing from the save folder";
    look(&two);
    CHECK(SDL_SaveFile(path, filed, filedSize)); /* (no schema file: its JSON unpacked) */
    two.why = ".xgschema) is damaged or cannot be read";
    look(&two);
    CHECK(stateSchemaFileWrite(path, filed, filedSize, why, sizeof why));
    look(&together[2 - 1]);

    StateSchema* mine = own.schema;
    own.schema = NULL; /* (as when it does not describe this executable) */
    two.why = "this build's state schema cannot be used";
    look(&two);
    own.schema = mine;
    own.path[0] = '\0';
    two.why = "this build has no state schema";
    look(&two);
}

static void removeAll(void) {
    int count = 0;
    char** names = SDL_GlobDirectory(dir, NULL, 0, &count);
    for (int left = count; left > 0;) { /* files, then the folders they were in */
        int before = left;
        left = 0;
        for (int i = 0; i < count; i++) {
            char path[1100];
            snprintf(path, sizeof path, "%s/%s", dir, names[i]);
            if (SDL_GetPathInfo(path, NULL) && !SDL_RemovePath(path)) left++;
        }
        if (left == before) break;
    }
    SDL_free(names);
    CHECK(SDL_RemovePath(dir));
}

int main(void) {
    static const uint8_t mine[] = "{\"regions\":[]}";
    static const uint8_t filed[] = "{\"regions\":[],\"writer\":\"filed\"}";
    static const uint8_t untrusted[] = "{\"regions\":[],\"writer\":\"untrusted\"}";
    char key[100], path[1100], mac[1110], why[300] = "";
    snprintf(dir, sizeof dir, "xg-stateusabletest-%llu", (unsigned long long)SDL_GetPerformanceCounter());
    snprintf(key, sizeof key, "%s/local.key", dir);
    if (!SDL_CreateDirectory(dir) || SDL_setenv_unsafe("XG_SETTINGS", "none", 1) != 0 ||
        SDL_setenv_unsafe("XG_STATE_DIR", dir, 1) != 0 || SDL_setenv_unsafe("XG_STATE_KEY", key, 1) != 0 ||
        SDL_setenv_unsafe("XG_APP_VERSION", NOW, 1) != 0) {
        fprintf(stderr, "stateusabletest: preparing %s: %s\n", dir, SDL_GetError());
        return 1;
    }
    schemaHash[OWN] = stateHash(mine, sizeof mine - 1, 0);
    schemaHash[FILED] = stateHash(filed, sizeof filed - 1, 0);
    schemaHash[UNTRUSTED] = stateHash(untrusted, sizeof untrusted - 1, 0);
    schemaHash[MISSING] = 0x0123456789abcdefull;
    schemaHash[MISNAMED] = 0xfedcba9876543210ull;

    /* this build's schema, as if read and checked against this executable (ownSchema) */
    own.known = 1;
    snprintf(own.path, sizeof own.path, "%s/own.json", dir);
    own.hash = schemaHash[OWN];
    own.schema = stateSchemaParse((const char*)mine, sizeof mine - 1, why, sizeof why);
    CHECK(own.schema != NULL);
    CHECK(SDL_ShouldInit(&own.init));
    SDL_SetInitialized(&own.init, true);

    CHECK(stateSchemaFilePath(schemaHash[FILED], path, sizeof path));
    CHECK(stateSchemaFileWrite(path, filed, sizeof filed - 1, why, sizeof why));
    CHECK(stateSchemaFilePath(schemaHash[MISNAMED], path, sizeof path));
    CHECK(stateSchemaFileWrite(path, filed, sizeof filed - 1, why, sizeof why));
    CHECK(stateSchemaFilePath(schemaHash[UNTRUSTED], path, sizeof path));
    CHECK(stateSchemaFileWrite(path, untrusted, sizeof untrusted - 1, why, sizeof why));
    snprintf(mac, sizeof mac, "%s.mac", path);
    CHECK(SDL_RemovePath(mac));

    checkVersions();
    if (failures == 0) checkStates();
    if (failures == 0) checkDeleteDuringSave();
    if (failures == 0) checkFailedReads(filed, sizeof filed - 1);
    if (failures == 0) checkSchemas(filed, sizeof filed - 1, untrusted, sizeof untrusted - 1);

    stateSchemaFree(own.schema);
    removeAll();
    if (failures == 0) {
        puts("stateusabletest: ok");
    }
    return failures != 0;
}
