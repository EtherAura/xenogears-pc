/*
 * Portable slots (stateportable.h): this build's schema, a slot's trailer at
 * the save, another build's slot converted at the load.
 */

#include "stateportable.h"
#include "env.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../third_party/monocypher/monocypher.h"
#include "gamestack.h"
#include "l10n.h"
#include "savestate.h"
#include "statecodec.h"
#include "stateschema.h"

#ifdef VERSION_JP
#define SCHEMA_VERSION "jp"
#else
#define SCHEMA_VERSION "us"
#endif

/* The file a package ships this image's schema in: the image's name and .xgschema (port/CMakeLists.txt
 * XG_STATE_SCHEMA: xenogears.xgschema, xenogears-enhanced.xgschema ...), so that images side by side (both
 * engines in one folder, Android's four libraries) each find their own; on Android its path in the APK's
 * assets, which has a folder per ABI (schemas/arm64-v8a/libxenogears-us.xgschema). */
#ifndef XG_STATE_SCHEMA_NAME
#define XG_STATE_SCHEMA_NAME "xenogears.xgschema"
#endif

#include "portmodules.h" /* gen/modules.c: the module table */
unsigned char* portHeapStart(void);
unsigned char* portHeapEnd(void);
extern unsigned char pcScratchpad[]; /* system/memory.c */
void pcResumeGame(void);             /* port/src/game/main/statetypes.c */

/* Keep the file as shipped (normally compressed) from startup through the last save worker.
 * Parsing and checking the image still wait for the first save, conversion or slot list. */
static struct {
    int known;           /* path worked out (statePortableOn, on the main thread) */
    char path[1100];     /* "": none (none there, XG_STATE_SCHEMA=none, no base path) */
    char looked[1100];   /* where it was looked for (the messages) */
    uint8_t* snapshot;
    size_t snapshotSize;
    SDL_InitState init;  /* read (statePortableSchema) */
    StateSchema* schema; /* NULL: none or unusable (why) */
    uint64_t hash;       /* stateHash of the file's bytes */
    uint8_t digest[STATE_MAC_SIZE]; /* BLAKE2b-256 of uncompressed JSON */
    int filed;           /* filed in the save folder (or found there) */
    char why[300];
} own;

/* On Android, SDL_GetPathInfo and SDL_LoadFile on APK assets touch Java
 * (PrepareAPK / AssetManager), which CheckJNI refuses on the 8 MB game stack
 * (gamestack.h gameStackForJava). Run both on the thread's own stack. */
static _Thread_local struct {
    const char* path;
    int regular;
    void* data;
    size_t size;
} schemaFileCall;

static void checkRegularFileNow(void) {
    SDL_PathInfo info;
    schemaFileCall.regular = SDL_GetPathInfo(schemaFileCall.path, &info) && info.type == SDL_PATHTYPE_FILE;
}

static void loadSchemaFileNow(void) {
    SDL_PathInfo info;
    if (SDL_GetPathInfo(schemaFileCall.path, &info) && info.size > STATE_SCHEMA_MOST + (1u << 16)) return;
    schemaFileCall.data = SDL_LoadFile(schemaFileCall.path, &schemaFileCall.size);
}

static int isRegularFile(const char* path) {
    schemaFileCall.path = path;
    schemaFileCall.regular = 0;
    gameStackForJava(checkRegularFileNow);
    return schemaFileCall.regular;
}

/* Where this build's schema is: XG_STATE_SCHEMA (a file, or "none"), else the first of these that is there
 *   <base>NAME                         beside the executable: local builds and Windows packages
 *   <base>../share/xenogears-pc/NAME   an install's: <prefix>/bin's executable (the Linux packages)
 *   <base>state_schema.json            fallback for a build with only the unpacked schema
 *   NAME                               Android: the APK's assets (SDL's file API reads them)
 * The named schema takes priority because several engines can share a build directory.
 * (<base> the executable's folder, NAME XG_STATE_SCHEMA_NAME), looked for once. */
static const char* ownPath(void) {
    if (!own.known) {
        own.known = 1;
        const char* env = envText("XG_STATE_SCHEMA");
        if (env != NULL) {
            int none = strcmp(env, "none") == 0;
            snprintf(own.looked, sizeof own.looked, "%s", none ? "XG_STATE_SCHEMA=none" : env);
            if (!none && isRegularFile(env)) {
                snprintf(own.path, sizeof own.path, "%s", env);
            }
            return own.path;
        }
        char where[3][1100];
        int n = 0;
#ifdef __ANDROID__
        snprintf(where[n++], sizeof where[0], "%s", XG_STATE_SCHEMA_NAME);
#else
        const char* base = SDL_GetBasePath(); /* the executable's folder, with its separator */
        if (base != NULL) {
            snprintf(where[n++], sizeof where[0], "%s%s", base, XG_STATE_SCHEMA_NAME);
#ifndef _WIN32
            snprintf(where[n++], sizeof where[0], "%s../share/xenogears-pc/%s", base, XG_STATE_SCHEMA_NAME);
#endif
            snprintf(where[n++], sizeof where[0], "%sstate_schema.json", base);
        }
#endif
        snprintf(own.looked, sizeof own.looked, "%s", n ? where[n - 1] : "no folder for this executable");
        for (int i = 0; i < n && own.path[0] == '\0'; i++) {
            if (isRegularFile(where[i])) {
                snprintf(own.path, sizeof own.path, "%s", where[i]);
            }
        }
    }
    return own.path;
}

int statePortableOn(void) {
#ifdef XG_PORTABLE_SLOTS_OFF
    return 0; /* a release before canonical states' compatibility phase (port/CMakeLists.txt XG_PORTABLE_SLOTS) */
#else
    return ownPath()[0] != '\0';
#endif
}

static uint8_t* loadSchemaBytes(const char* path, size_t* n) {
    schemaFileCall.path = path;
    schemaFileCall.data = NULL;
    schemaFileCall.size = 0;
    gameStackForJava(loadSchemaFileNow); /* (SDL's file API: on Android also the APK's assets) */
    if (schemaFileCall.size > STATE_SCHEMA_MOST + (1u << 16)) {
        SDL_free(schemaFileCall.data);
        return NULL;
    }
    *n = schemaFileCall.size;
    return schemaFileCall.data;
}

void statePortablePin(void) {
    if (!own.snapshot && statePortableOn())
        own.snapshot = loadSchemaBytes(own.path, &own.snapshotSize);
}

/* Every use of the running image's schema (including filing, conversion and export) needs the
 * same bytes. Standalone readers and a failed startup read can still try the file on disk.
 * Return a fresh, NUL-terminated JSON buffer. The hash names the schema in either form. */
static uint8_t* readSchema(const char* path, size_t* n) {
    size_t size = own.snapshotSize;
    int pinned = own.snapshot && !strcmp(path, own.path);
    uint8_t* data = pinned ? own.snapshot : loadSchemaBytes(path, &size);
    if (data == NULL) return NULL;
    uint8_t* text = NULL;
    if (size >= 16 && memcmp(data, "XGSCHEMA", 8) == 0) {
        uint64_t raw = 0;
        for (int i = 7; i >= 0; i--) raw = raw << 8 | data[8 + i];
        int fit = raw <= STATE_SCHEMA_MOST && raw / STATE_PACK_RATIO <= (uint64_t)(size - 16);
        text = fit ? malloc((size_t)raw + 1) : NULL;
        if (text != NULL && stateUnpack(data + 16, size - 16, text, (size_t)raw)) {
            size = (size_t)raw;
        } else {
            free(text);
            text = NULL;
        }
    } else if (size <= STATE_SCHEMA_MOST && (text = malloc(size + 1)) != NULL) { /* (SDL's memory freed by SDL: a copy of ours) */
        memcpy(text, data, size);
    }
    if (!pinned) SDL_free(data);
    if (text != NULL) {
        text[size] = 0;
        *n = size;
    }
    return text;
}

/* Whether the schema (rebased by this process's load bias) describes this executable as it runs: its
 * version, the image it was read from (its identity: this image's, which a rebuild changes and stripping
 * the debug information or another load address does not), its read-only ranges in this image, every
 * game module's sections, the heap, the game stack and the scratchpad where they are, two functions (a
 * game module's, the platform's) where they are. 0 with why. */
static int describesThis(const StateSchema* s, char* why, size_t size) {
    if (strcmp(stateSchemaVersion(s), SCHEMA_VERSION) != 0) {
        snprintf(why, size, "it is the %s version's", stateSchemaVersion(s));
        return 0;
    }
    const char* image = stateImageIdText();
    if (image[0] == '\0') {
        snprintf(why, size, "this executable's sections cannot be read, so its identity is not known");
        return 0;
    }
    if (stateSchemaImageId(s)[0] == '\0') {
        snprintf(why, size, "it names no image (an older schema: tools/state_schema.py writes it again)");
        return 0;
    }
    if (strcmp(stateSchemaImageId(s), image) != 0) {
        snprintf(why, size, "it was read from another image (%.32s; this one is %s: tools/state_schema.py "
                 "writes it again after a build)", stateSchemaImageId(s), image);
        return 0;
    }
    for (int32_t i = 0; i < stateSchemaReadOnlyCount(s); i++) {
        uint64_t lo, hi, fo;
        stateSchemaReadOnlyAt(s, i, &lo, &hi, &fo);
        if (!stateImageReadable(lo, hi)) {
            snprintf(why, size, "its read-only range %llx-%llx is not in this executable", (unsigned long long)lo,
                     (unsigned long long)hi);
            return 0;
        }
    }
    for (int32_t i = 0; i < stateSchemaConstantCount(s); i++) {
        uint64_t lo, hi;
        stateSchemaConstantAt(s, i, &lo, &hi);
        if (!stateImageReadable(lo, hi)) {
            snprintf(why, size, "its constant range %llx-%llx is not in this executable", (unsigned long long)lo,
                     (unsigned long long)hi);
            return 0;
        }
    }
    int sections = 0;
    for (int i = 0; i < portModuleCount; i++) {
        const PortModule* m = &portModules[i];
        for (int k = 0; k < 2; k++) {
            char name[96];
            snprintf(name, sizeof name, "%s.%s", m->name, k ? "bss" : "data");
            StRange r = stateSchemaSection(s, name);
            uintptr_t lo = (uintptr_t)(k ? m->bssStart : m->dataStart), hi = (uintptr_t)(k ? m->bssEnd : m->dataEnd);
            if (r.name == NULL) {
                continue; /* (an empty section has none) */
            }
            sections++;
            if (r.lo != lo || r.hi != hi) {
                snprintf(why, size, "its section %s is not where this executable has it", name);
                return 0;
            }
        }
    }
    StRange heap = stateSchemaRegion(s, "heapArena"), stack = stateSchemaRegion(s, "gameStack");
    StRange pad = stateSchemaRegion(s, "pcScratchpad");
    if (sections == 0 || heap.lo != (uintptr_t)portHeapStart() || heap.hi != (uintptr_t)portHeapEnd() ||
        stack.lo != (uintptr_t)gameStackBase() || stack.hi != (uintptr_t)gameStackBase() + gameStackSize() ||
        pad.lo != (uintptr_t)pcScratchpad) {
        snprintf(why, size, "its memory regions are not where this executable has them");
        return 0;
    }
    uint64_t a = 0, b = 0;
    if (!stateSchemaSymbolFind(s, "pcResumeGame", &a) || a != (uintptr_t)&pcResumeGame ||
        !stateSchemaSymbolFind(s, "stateServe", &b) || b != (uintptr_t)&stateServe) {
        snprintf(why, size, "its functions are not where this executable has them");
        return 0;
    }
    return 1;
}

const StateSchema* statePortableSchema(char* why, size_t size) {
#ifdef XG_PORTABLE_SLOTS_OFF
    /* A release before canonical states' compatibility phase: its slots load in it alone, and it
     * converts none (port/CMakeLists.txt XG_PORTABLE_SLOTS; docs/CANONICAL_STATES.md 17). */
    snprintf(why, size, "slots that other versions load come in a later release");
    return NULL;
#endif
    if (SDL_ShouldInit(&own.init)) {
        const char* path = ownPath();
        size_t n = 0;
        uint8_t* json = path[0] != '\0' ? readSchema(path, &n) : NULL;
        char err[300] = "";
        const char* notPortable = "";
        if (json == NULL) {
            snprintf(own.why, sizeof own.why, "this build has no state schema (%.200s%s)",
                     path[0] != '\0' ? path : own.looked, path[0] != '\0' ? ": unreadable or damaged" : "");
        } else {
            uint64_t t0 = SDL_GetTicksNS();
            own.hash = stateHash(json, n, 0);
            stateDigest(json, n, own.digest);
            /* at this process's addresses: its link addresses plus its load bias (a position-independent
             * build's, Android's library's; 0 at the link addresses) */
            own.schema = stateSchemaParseAt((const char*)json, n, (uint64_t)stateImageBias(), err, sizeof err);
            if (own.schema == NULL) {
                snprintf(own.why, sizeof own.why, "this build's state schema cannot be read: %s", err);
            } else if (!describesThis(own.schema, err, sizeof err)) {
                snprintf(own.why, sizeof own.why, "this build's state schema (%.100s) does not describe it: %.140s",
                         path, err);
                stateSchemaFree(own.schema);
                own.schema = NULL;
            } else if (!stateSchemaPortable(own.schema, &notPortable)) {
                /* its states would convert wrongly, both ways: its slots stay in this build */
                snprintf(own.why, sizeof own.why, "this build's states cannot convert to other builds: %.200s",
                         notPortable);
                stateSchemaFree(own.schema);
                own.schema = NULL;
            } else {
                fprintf(stderr, "state: schema %016llx (%s, image %s, load bias %llx) read in %.0f ms\n",
                        (unsigned long long)own.hash, path, stateImageIdText(), (unsigned long long)stateImageBias(),
                        (double)(SDL_GetTicksNS() - t0) * 1e-6);
            }
        }
        free(json);
        if (own.schema == NULL) {
            fprintf(stderr, "state: portable slots off: %s\n", own.why);
        }
        SDL_SetInitialized(&own.init, true);
    }
    if (own.schema == NULL) {
        snprintf(why, size, "%s", own.why);
    }
    return own.schema;
}

/* ---- the schemas a conversion takes (xg-89ft.6) ----------------------------------------------- */

/*
 * A portable state names the schema of the build that wrote it (its trailer), filed in the save
 * folder. The converter reads the writer's body through that schema, so a schema that came with a
 * state from elsewhere would let the state say what its bytes are. A conversion takes only:
 *   this build's own schema (beside the executable, not the save folder's copy);
 *   a published release's, known by its BLAKE2b digest built into this build
 *     (stateschemas_released.h, written by tools/state_trusted_schemas.py);
 *   one this installation filed itself (its MAC beside it: statefile.h stateSchemaFileWrite).
 * Any other is refused, with a message.
 */
typedef struct {
    uint64_t hash;      /* stateHash of the JSON: the name a trailer gives */
    const char* digest; /* BLAKE2b-256 of the JSON, in hex: what it is */
} ReleasedSchema;

static const ReleasedSchema released[] = {
#define XG_RELEASED_SCHEMA(hash, digest, what) {hash, digest},
#include "stateschemas_released.h"
#undef XG_RELEASED_SCHEMA
    {0, NULL},
};

/* Why a writer's schema (its JSON, named hash) may be read, or NULL when it may not: a published
 * release's (checked first so a local .mac can never shadow a published release), or one this
 * installation filed (filed: its MAC is valid). */
static const char* schemaTrusted(uint64_t hash, const uint8_t* json, size_t n, int filed) {
    uint8_t d[STATE_MAC_SIZE];
    char hex[2 * STATE_MAC_SIZE + 1];
    stateDigest(json, n, d);
    for (int i = 0; i < STATE_MAC_SIZE; i++) {
        snprintf(hex + 2 * i, 3, "%02x", d[i]);
    }
    for (const ReleasedSchema* r = released; r->digest != NULL; r++) {
        if (r->hash == hash && strcmp(r->digest, hex) == 0) {
            return "a published release's";
        }
    }
    if (filed) {
        return "filed by this installation";
    }
    return NULL;
}

/* Only a registry match qualifies for the old Windows layout, even when the save is signed
 * or the installation has filed the schema. Called only for an oversized legacy mapping. */
static int publishedWriter(const char* json, size_t n) {
    return schemaTrusted(stateHash(json, n, 0), (const uint8_t*)json, n, 0) != NULL;
}

/* A writer's schema in the save folder: there, whole, and one of those above. */
typedef enum { FILED_OK, FILED_MISSING, FILED_DAMAGED, FILED_UNTRUSTED } Filed;

/* A signed state's schema from disk (synced folders): tries schemas/<64-hex-schemaDigest>.xgschema
 * first, then legacy schemas/<16-hex-schemaHash>.xgschema. Authenticated by exact BLAKE2b-256
 * schemaDigest from XGSIGN (and stateHash == hash); no local .mac is required. */
static Filed diskSchemaByDigest(const uint8_t digest[STATE_MAC_SIZE], uint64_t hash, uint8_t** json, size_t* n) {
    *json = NULL;
    *n = 0;
    char paths[2][1100];
    int nPaths = 0;
    if (stateSchemaFilePathDigest(digest, paths[nPaths], sizeof paths[0]) && isRegularFile(paths[nPaths])) {
        nPaths++;
    }
    if (stateSchemaFilePath(hash, paths[nPaths], sizeof paths[0]) && isRegularFile(paths[nPaths])) {
        if (nPaths == 0 || strcmp(paths[0], paths[1]) != 0) nPaths++;
    }
    if (nPaths == 0) {
        return FILED_MISSING;
    }
    char err[200];
    for (int i = 0; i < nPaths; i++) {
        uint8_t* text = NULL;
        size_t len = 0;
        if (stateSchemaFileRead(paths[i], &text, &len, err, sizeof err)) {
            uint8_t got[STATE_MAC_SIZE];
            stateDigest(text, len, got);
            if (crypto_verify32(got, digest) == 0 && stateHash(text, len, 0) == hash) {
                *json = text;
                *n = len;
                return FILED_OK;
            }
            free(text);
        }
    }
    return FILED_DAMAGED;
}

/* The schema named hash read from the save folder, and why it may be read (schemaTrusted): its JSON (malloc'd)
 * with FILED_OK alone. */
static Filed filedSchema(uint64_t hash, uint8_t** json, size_t* n, const char** trust) {
    char path[1100], err[200];
    int mac = 0;
    *json = NULL;
    *n = 0;
    *trust = NULL;
    if (!stateSchemaFilePath(hash, path, sizeof path) || !isRegularFile(path)) {
        return FILED_MISSING;
    }
    Filed found = FILED_OK;
    if (!stateSchemaFileReadTrusted(path, json, n, &mac, err, sizeof err) || stateHash(*json, *n, 0) != hash) {
        found = FILED_DAMAGED; /* (or another version's under this name) */
    } else if ((*trust = schemaTrusted(hash, *json, *n, mac)) == NULL) {
        found = FILED_UNTRUSTED;
    }
    if (found != FILED_OK) {
        free(*json);
        *json = NULL;
        *n = 0;
    }
    return found;
}

/* The same for the slot list, which asks often: a look reads the file whole (about 2 MB packed), so a good
 * schema is remembered while its file and its MAC's stay as they were. A refusal is not: the read may have failed
 * for a moment only (another program at the file), and the state would be refused until the next start. */
static Filed filedFound(uint64_t hash) {
    static struct {
        uint64_t hash;
        SDL_PathInfo file, mac; /* (file.type SDL_PATHTYPE_NONE: a free entry) */
    } good[STATE_SLOTS + 2]; /* a schema per slot at most, and the kept states' */
    static int next;
    const int count = (int)(sizeof good / sizeof good[0]);
    char path[1100], macPath[1110];
    SDL_PathInfo file, mac;
    if (!stateSchemaFilePath(hash, path, sizeof path) || !SDL_GetPathInfo(path, &file) ||
        file.type != SDL_PATHTYPE_FILE) {
        return FILED_MISSING;
    }
    snprintf(macPath, sizeof macPath, "%s.mac", path);
    if (!SDL_GetPathInfo(macPath, &mac)) {
        SDL_zero(mac);
    }
    int at = 0;
    while (at < count && (good[at].file.type == SDL_PATHTYPE_NONE || good[at].hash != hash)) {
        at++;
    }
    if (at < count && good[at].file.size == file.size && good[at].file.modify_time == file.modify_time &&
        good[at].mac.size == mac.size && good[at].mac.modify_time == mac.modify_time) {
        return FILED_OK;
    }
    uint8_t* json;
    size_t n;
    const char* trust;
    Filed found = filedSchema(hash, &json, &n, &trust);
    free(json);
    if (found == FILED_OK) {
        if (at == count) {
            at = next;
            next = (next + 1) % count;
        }
        good[at].hash = hash;
        good[at].file = file;
        good[at].mac = mac;
    }
    return found;
}

/* Why a writer's schema converts nothing here (not FILED_OK): the slot list has 160 characters for it. */
static void filedRefusal(Filed found, const char* writer, uint64_t hash, char* why, size_t size) {
    static const char* const formats[] = {
        [FILED_MISSING] = "saved by %s: the schema of that version is missing from the save folder "
                          "(schemas/%016llx.xgschema)",
        [FILED_DAMAGED] = "saved by %s: its schema in the save folder (schemas/%016llx.xgschema) is damaged or "
                          "cannot be read",
        [FILED_UNTRUSTED] = "saved by %s: its schema (schemas/%016llx.xgschema) is not trusted: neither a published "
                            "release's nor filed by this installation",
    };
    snprintf(why, size, formats[found], writer, (unsigned long long)hash);
}

/* The constant data a state's pointers may name, as this process has it (the schema rebased by its load bias:
 * its own addresses): where a conversion finds its strings. */
static StateRoStrings* liveStrings(const StateSchema* s, StateRoSegment** segments) {
    int32_t n = stateSchemaConstantCount(s);
    StateRoSegment* seg = calloc((size_t)n + 1, sizeof(*seg));
    if (seg == NULL) {
        return NULL;
    }
    for (int32_t i = 0; i < n; i++) {
        uint64_t lo, hi;
        stateSchemaConstantAt(s, i, &lo, &hi);
        seg[i].lo = lo;
        seg[i].hi = hi;
        seg[i].bytes = (const uint8_t*)(uintptr_t)lo; /* (describesThis: in this image) */
        seg[i].size = (size_t)(hi - lo);
    }
    StateRoStrings* r = stateRoStringsNew(seg, n);
    if (r == NULL) {
        free(seg);
    } else {
        *segments = seg;
    }
    return r;
}

/* ---- the save -------------------------------------------------------------------------- */

typedef struct {
    StateStrings live;
    StatePortable* table;
    int full; /* out of memory */
} Recorder;

/* The writer's `at` at a save: this process's string, kept in the table. */
static int recordAt(void* user, uint64_t addr, const uint8_t** text, size_t* len) {
    Recorder* r = user;
    if (!r->live.at(r->live.user, addr, text, len)) {
        return 0;
    }
    if (!statePortableString(r->table, addr, *text, *len)) {
        r->full = 1;
    }
    return 1;
}

/* This build's schema in the save folder, once: its bytes read again and checked against the hash. */
static int fileSchema(char* why, size_t size) {
    char path[1100];
    if (own.filed) {
        return 1;
    }
    if (!stateSchemaFilePath(own.hash, path, sizeof path)) {
        snprintf(why, size, "%s", stateDir() ? STATE_PATH_LONG : "no folder for save states");
        return 0;
    }
    if (SDL_GetPathInfo(path, NULL)) {
        uint8_t* there = NULL;
        size_t thereSize = 0;
        int trusted = 0;
        char err[200];
        int ok = 0;
        if (stateSchemaFileReadTrusted(path, &there, &thereSize, &trusted, err, sizeof err)) {
            static const uint8_t zeroDigest[STATE_MAC_SIZE];
            uint8_t got[STATE_MAC_SIZE];
            stateDigest(there, thereSize, got);
            int digestOk = memcmp(own.digest, zeroDigest, STATE_MAC_SIZE) == 0 ||
                           crypto_verify32(got, own.digest) == 0;
            int matches = stateHash(there, thereSize, 0) == own.hash && digestOk;
            /* Already filed with exact matching BLAKE2b-256 digest and either a valid local MAC or
             * a published release's digest: leave untouched (avoids synced-folder conflict loops). */
            ok = matches && schemaTrusted(own.hash, there, thereSize, trusted) != NULL;
        }
        free(there);
        if (ok) {
            own.filed = 1;
            return 1;
        }
        /* Replace a file with an invalid MAC or the wrong contents with this build's own schema,
         * under this installation's MAC. */
    }
    size_t n = 0;
    uint8_t* json = readSchema(ownPath(), &n);
    int ok = json != NULL && stateHash(json, n, 0) == own.hash;
    if (!ok) {
        snprintf(why, size, "%s changed since it was read", ownPath());
    } else {
        ok = stateSchemaFileWrite(path, json, n, why, size);
    }
    free(json);
    if (ok) {
        own.filed = 1;
        fprintf(stderr, "state: schema filed as %s\n", path);
    }
    return ok;
}

int statePortableMake(const uint8_t* body, size_t size, StatePortable* out, char* why, size_t whySize) {
    memset(out, 0, sizeof(*out));
    const StateSchema* s = statePortableSchema(why, whySize);
    if (s == NULL) {
        return 0;
    }
    StateRoSegment* seg = NULL;
    StateRoStrings* live = liveStrings(s, &seg);
    if (live == NULL) {
        snprintf(why, whySize, "out of memory");
        return 0;
    }
    uint64_t t0 = SDL_GetTicksNS();
    Recorder rec = {stateRoStrings(live), out, 0};
    StateConvertSide w = {body, size, s, {&rec, recordAt, NULL}};
    StateConvertResult r;
    char err[300];
    int ok = stateConvertEncode(&w, &r, err, sizeof err);
    stateRoStringsFree(live);
    free(seg);
    if (!ok) {
        snprintf(why, whySize, "its encoding failed: %s", err);
    } else if (rec.full) {
        snprintf(why, whySize, "out of memory");
        ok = 0;
    } else if (r.safePoint == 0) {
        snprintf(why, whySize, "it was not saved at a safe point");
        ok = 0;
    }
    for (int32_t i = 0; ok && i < r.encodeWarningCount; i++) {
        if (strstr(r.encodeWarnings[i].text, "not canonical") != NULL) { /* (pcStateRanges full) */
            snprintf(why, whySize, "%s", r.encodeWarnings[i].text);
            ok = 0;
        }
    }
    if (ok) {
        statePortableSortStrings(out);
        out->schemaHash = own.hash;
        memcpy(out->schemaDigest, own.digest, STATE_MAC_SIZE);
        out->safePoint = (int32_t)r.safePoint;
        ok = fileSchema(why, whySize);
    }
    if (ok) {
        size_t bytes = 0;
        for (uint32_t i = 0; i < out->stringCount; i++) bytes += out->strings[i].len;
        fprintf(stderr, "state: portable: safe point 0x%x, schema %016llx, %u strings (%zu bytes), %.0f ms\n",
                (unsigned)out->safePoint, (unsigned long long)out->schemaHash, out->stringCount, bytes,
                (double)(SDL_GetTicksNS() - t0) * 1e-6);
    } else {
        statePortableFree(out);
    }
    stateConvertResultFree(&r);
    return ok;
}

/* ---- the load -------------------------------------------------------------------------- */

void statePortableWriter(const StateHeader* h, char* out, size_t size) {
    if (h->appVersion[0] != '\0' && stateAppVersion()[0] != '\0' && strcmp(h->appVersion, stateAppVersion()) != 0) {
        snprintf(out, size, "version %s", h->appVersion);
    } else {
        snprintf(out, size, "another build of the port");
    }
}

int statePortableOwnSchema(uint64_t schemaHash) {
    char err[64];
    return statePortableSchema(err, sizeof err) != NULL && schemaHash == own.hash;
}

const uint8_t* statePortableOwnDigest(void) {
    char err[64];
    return statePortableSchema(err, sizeof err) != NULL ? own.digest : NULL;
}

int statePortableCanLoad(const StateHeader* h, const StateFileImage* file, const char* path, char* why,
                         size_t whySize) {
    char writer[64], err[300];
    statePortableWriter(h, writer, sizeof writer);
    if (!(h->flags & STATE_FLAG_PORTABLE)) {
        snprintf(why, whySize, "saved by %s, which this one cannot read: it was saved during a movie, a prompt or a "
                 "card access, or by a build that cannot convert", writer);
        return 0;
    }
    uint64_t hash = 0;
    int got = file != NULL ? stateFileImagePortableHeader(file, &hash, NULL, err, sizeof err)
                           : stateFileReadPortableHeader(path, &hash, NULL, err, sizeof err);
    if (!got) {
        snprintf(why, whySize, "saved by %s, which this one cannot read: %s", writer, err);
        return 0;
    }
    if (!statePortableOn()) {
        snprintf(why, whySize, "saved by %s: this build has no state schema, so it cannot convert states", writer);
        return 0;
    }
    if (statePortableSchema(err, sizeof err) == NULL) { /* (the log has why) */
        snprintf(why, whySize, "saved by %s: this build's state schema cannot be used, so it cannot convert states",
                 writer);
        return 0;
    }
    int isSigned = file != NULL && file->signStatus == STATE_SIGN_VALID;
    /* Priority 1: own build's schema (for signed files, also require matching BLAKE2b-256 schemaDigest). */
    if (hash == own.hash && (!isSigned || crypto_verify32(own.digest, file->schemaDigest) == 0)) {
        return 1;
    }
    /* Priority 2: embedded signed schema inside XGSIGN (preferred over disk). */
    if (isSigned && file->signSchemaLen > 0) {
        uint8_t* embJson = NULL;
        size_t embLen = 0;
        if (!stateFileImageEmbeddedSchema(file, &embJson, &embLen, NULL, NULL, err, sizeof err) ||
            stateHash(embJson, embLen, 0) != hash) {
            free(embJson);
            snprintf(why, whySize, "saved by %s: its embedded schema is damaged", writer);
            return 0;
        }
        free(embJson);
        return 1;
    }
    /* Priority 3: synced signed slot (n == 0). For this installation's own state (file->trusted),
     * prefer the cached local .mac/released check first and fall back to schemaDigest verification
     * only if local .mac is absent while preserving FILED_UNTRUSTED on mismatch. For foreign signed
     * states, verify disk schema directly against XGSIGN.schemaDigest without requiring local .mac. */
    if (isSigned) {
        if (file->trusted) {
            Filed local = filedFound(hash);
            if (local == FILED_OK) {
                return 1;
            }
            if (local == FILED_UNTRUSTED) {
                uint8_t* diskJson = NULL;
                size_t diskLen = 0;
                Filed byDig = diskSchemaByDigest(file->schemaDigest, hash, &diskJson, &diskLen);
                free(diskJson);
                if (byDig == FILED_OK) {
                    return 1;
                }
            }
            filedRefusal(local, writer, hash, why, whySize);
            return 0;
        }
        uint8_t* diskJson = NULL;
        size_t diskLen = 0;
        Filed found = diskSchemaByDigest(file->schemaDigest, hash, &diskJson, &diskLen);
        free(diskJson);
        if (found != FILED_OK) {
            filedRefusal(found, writer, hash, why, whySize);
            return 0;
        }
        return 1;
    }
    /* Priority 4: legacy unsigned state (released[] BLAKE2b-256 first, else local .mac). */
    Filed found = filedFound(hash);
    if (found != FILED_OK) {
        filedRefusal(found, writer, hash, why, whySize);
        return 0;
    }
    return 1;
}

static void logWarnings(const char* side, const StateConvertWarning* w, int32_t n) {
    for (int32_t i = 0; i < n; i++) {
        fprintf(stderr, "state:   %s %lld %s\n", side, (long long)w[i].count, w[i].text);
    }
}

int statePortableConvertEx(const StateHeader* h, const uint8_t* body, const StateFileImage* file, const char* path,
                           const uint8_t* now, size_t nowSize, int cacheEmbedded, StateConvertResult* out, char* why,
                           size_t whySize) {
    char writer[64], err[300];
    memset(out, 0, sizeof(*out));
    statePortableWriter(h, writer, sizeof writer);
    if (!(h->flags & STATE_FLAG_PORTABLE)) {
        snprintf(why, whySize, "saved by %s, which this one cannot read: it was saved during a movie, a prompt or a "
                 "card access, or by a build that cannot convert", writer);
        return 0;
    }
    uint64_t t0 = SDL_GetTicksNS();
    StatePortable p;
    int got = file != NULL ? stateFileImagePortable(file, &p, err, sizeof err)
                           : stateFileReadPortable(path, &p, err, sizeof err);
    if (!got) {
        snprintf(why, whySize, "saved by %s, which this one cannot read: %s", writer, err);
        return 0;
    }
    if (!statePortableOn()) {
        snprintf(why, whySize, "saved by %s: this build has no state schema, so it cannot convert states", writer);
        statePortableFree(&p);
        return 0;
    }
    const StateSchema* mine = statePortableSchema(err, sizeof err);
    if (mine == NULL) {
        snprintf(why, whySize, "saved by %s: this build's state schema cannot be used, so it cannot convert states",
                 writer);
        statePortableFree(&p);
        return 0;
    }
    uint8_t* json = NULL;
    size_t n = 0;
    StateSchema* theirs = NULL; /* at the writer's addresses: its link addresses plus the bias its header records */
    const char* notPortable = "";
    const char* trust = NULL;
    const uint8_t* embeddedPacked = NULL;
    size_t embeddedPackedLen = 0;
    Filed found;
    int isSigned = file != NULL && file->signStatus == STATE_SIGN_VALID;
    /* Strict Step 5 schema priority order (SHARING.md §3.4):
     * 1. Own build's schema (if schemaHash matches AND, when signed, schemaDigest matches).
     * 2. Embedded signed schema inside XGSIGN (preferred over disk so corrupted schemas/ cannot DoS).
     * 3. Disk schema for synced signed slot verified by schemaDigest (no .mac required).
     * 4. Legacy unsigned state: released[] BLAKE2b-256 first, else local .mac. */
    if (p.schemaHash == own.hash && (!isSigned || crypto_verify32(own.digest, file->schemaDigest) == 0)) {
        /* this build's own: from where this build has it, never the folder's copy */
        snprintf(writer, sizeof writer, "this build");
        json = readSchema(ownPath(), &n);
        if (json == NULL || stateHash(json, n, 0) != own.hash) {
            snprintf(why, whySize, "saved by %s: this build's schema (%s) changed since it was read", writer, ownPath());
        } else {
            trust = "this build's";
        }
    } else if (isSigned && file->signSchemaLen > 0) {
        if (!stateFileImageEmbeddedSchema(file, &json, &n, &embeddedPacked, &embeddedPackedLen, err, sizeof err) ||
            stateHash(json, n, 0) != p.schemaHash) {
            free(json);
            json = NULL;
            n = 0;
            snprintf(why, whySize, "saved by %s: its embedded schema is damaged", writer);
        } else {
            trust = "embedded in signed state";
        }
    } else if (isSigned) {
        if (file->trusted) {
            found = filedSchema(p.schemaHash, &json, &n, &trust);
            if (found == FILED_UNTRUSTED) {
                if (diskSchemaByDigest(file->schemaDigest, p.schemaHash, &json, &n) == FILED_OK) {
                    found = FILED_OK;
                    trust = "matched signed state's schema digest";
                }
            }
            if (found != FILED_OK) {
                filedRefusal(found, writer, p.schemaHash, why, whySize);
            }
        } else if ((found = diskSchemaByDigest(file->schemaDigest, p.schemaHash, &json, &n)) != FILED_OK) {
            filedRefusal(found, writer, p.schemaHash, why, whySize);
        } else {
            trust = "matched signed state's schema digest";
        }
    } else if ((found = filedSchema(p.schemaHash, &json, &n, &trust)) != FILED_OK) {
        filedRefusal(found, writer, p.schemaHash, why, whySize); /* (the file changed since the list's look at it) */
    }
    if (trust == NULL) {
        /* (why says it) */
    } else if ((theirs = stateSchemaParseWriterAt((const char*)json, n, h->imageBias, publishedWriter, err, sizeof err)) == NULL) {
        snprintf(why, whySize, "saved by %s: its schema cannot be read: %s", writer, err);
    } else if (strcmp(stateSchemaVersion(theirs), SCHEMA_VERSION) != 0) {
        snprintf(why, whySize, "saved by %s: its schema is the %s version's", writer, stateSchemaVersion(theirs));
        stateSchemaFree(theirs);
        theirs = NULL;
    } else if (!stateSchemaPortable(theirs, &notPortable)) {
        snprintf(why, whySize, "saved by %s, whose states cannot convert to other builds: %.200s", writer, notPortable);
        stateSchemaFree(theirs);
        theirs = NULL;
    }
    free(json);
    uint8_t* tmpl = NULL;
    size_t tmplSize = 0;
    StateRoSegment* seg = NULL;
    StateRoStrings* live = NULL;
    int ok = 0;
    if (theirs != NULL && !stateConvertTemplate(now, nowSize, mine, body, (size_t)h->bodySize, &tmpl, &tmplSize, err,
                                                 sizeof err)) {
        snprintf(why, whySize, "saved by %s, and converting it failed: %s", writer, err);
    } else if (theirs != NULL && (live = liveStrings(mine, &seg)) == NULL) {
        snprintf(why, whySize, "out of memory");
    } else if (theirs != NULL) {
        StateConvertSide w = {body, (size_t)h->bodySize, theirs, {&p, statePortableStringAt, NULL}};
        StateConvertSide r = {tmpl, tmplSize, mine, stateRoStrings(live)};
        ok = stateConvert(&w, &r, 1, out, err, sizeof err);
        if (!ok) {
            snprintf(why, whySize, "saved by %s, and converting it failed: %s", writer, err);
        }
    }
    if (ok && cacheEmbedded && embeddedPacked != NULL && embeddedPackedLen > 0) {
        /* Cache verified foreign schema by full 64-hex BLAKE2b-256 digest only when the user chose
         * "Always accept this device" (never on "Load once", never overwrites, never writes .mac). */
        char cachePath[1100], cacheErr[200];
        if (stateSchemaFilePathDigest(file->schemaDigest, cachePath, sizeof cachePath)) {
            if (!stateSchemaFileWriteForeign(cachePath, embeddedPacked, embeddedPackedLen, cacheErr, sizeof cacheErr)) {
                fprintf(stderr, "state: could not cache shared schema: %s\n", cacheErr);
            }
        }
    }
    if (ok) {
        fprintf(stderr,
                "state: converting %s: saved by build %02x%02x%02x%02x... (schema %016llx, %s, safe point 0x%x, "
                "%u strings) in %.0f ms: %d encode and %d decode warnings\n",
                path, h->buildId[0], h->buildId[1], h->buildId[2], h->buildId[3], (unsigned long long)p.schemaHash,
                trust, (unsigned)p.safePoint, p.stringCount, (double)(SDL_GetTicksNS() - t0) * 1e-6,
                (int)out->encodeWarningCount, (int)out->decodeWarningCount);
        logWarnings("encode", out->encodeWarnings, out->encodeWarningCount);
        logWarnings("decode", out->decodeWarnings, out->decodeWarningCount);
    }
    stateRoStringsFree(live);
    free(seg);
    free(tmpl);
    stateSchemaFree(theirs);
    statePortableFree(&p);
    return ok;
}

int statePortableConvert(const StateHeader* h, const uint8_t* body, const StateFileImage* file, const char* path,
                         const uint8_t* now, size_t nowSize, StateConvertResult* out, char* why, size_t whySize) {
    return statePortableConvertEx(h, body, file, path, now, nowSize, 0, out, why, whySize);
}

static void scrubModuleCb(void* ctx, const char* secName, uint8_t* data, size_t len) {
    const StateSchema* s = (const StateSchema*)ctx;
    StRange r = stateSchemaSection(s, secName);
    if (r.name != NULL && r.hi > r.lo) {
        stateSchemaScrubBuffer(s, r.lo, r.hi, data, len);
    }
}

int statePortableExport(const StateFileImage* src, const char* destPath, char* why, size_t whySize) {
    if (src == NULL || destPath == NULL || destPath[0] == '\0') {
        snprintf(why, whySize, "%s", N_("This file is not a valid save state for this version of the game."));
        return 0;
    }
    if (src->signMalformed || src->signStatus == STATE_SIGN_INVALID) {
        snprintf(why, whySize, "%s",
                 N_("This save state is damaged or was changed after it was saved, and cannot be loaded."));
        return 0;
    }
    if (!src->trusted) {
        if (src->signStatus == STATE_SIGN_VALID) {
            if (stateFileIsCleanShared(src)) {
                char ioErr[256] = "";
                if (stateFileWriteRawBytes(destPath, src->bytes, src->size, ioErr, sizeof ioErr)) {
                    return 1;
                }
                fprintf(stderr, "state: export failed: %s\n", ioErr);
                snprintf(why, whySize, "%s",
                         strcmp(ioErr, "out of memory") == 0 ? N_("Out of memory")
                                                             : N_("Could not share this save state."));
                return 0;
            }
            snprintf(why, whySize, "%s",
                     N_("This save state was saved on another device without sharing it. Share it from that device "
                        "instead."));
            return 0;
        }
        snprintf(why, whySize, "%s",
                 N_("Unsigned save states cannot be shared."));
        return 0;
    }
    if (!(src->header.flags & STATE_FLAG_PORTABLE)) {
        snprintf(why, whySize, "%s", N_("This save state was made by an older version and cannot be shared."));
        return 0;
    }
    StatePortable trailer;
    char err[300];
    if (!stateFileImagePortable(src, &trailer, err, sizeof err)) {
        snprintf(why, whySize, "%s",
                 N_("This save state is damaged or was changed after it was saved, and cannot be loaded."));
        return 0;
    }
    /* Load writer's schema JSON: own schema if matching, else locally verified/released schema. */
    uint8_t* schemaJson = NULL;
    size_t schemaLen = 0;
    if (statePortableSchema(err, sizeof err) != NULL && trailer.schemaHash == own.hash) {
        schemaJson = readSchema(ownPath(), &schemaLen);
        if (schemaJson != NULL && stateHash(schemaJson, schemaLen, 0) != own.hash) {
            free(schemaJson);
            schemaJson = NULL;
            schemaLen = 0;
        }
    }
    if (schemaJson == NULL) {
        const char* trust = NULL;
        if (filedSchema(trailer.schemaHash, &schemaJson, &schemaLen, &trust) != FILED_OK) {
            statePortableFree(&trailer);
            snprintf(why, whySize, "%s", N_("This save state was made by an older version and cannot be shared."));
            return 0;
        }
    }
    stateDigest(schemaJson, schemaLen, trailer.schemaDigest);
    StateSchema* writerSchema = stateSchemaParseWriterAt((const char*)schemaJson, schemaLen, src->header.imageBias,
                                                         publishedWriter, err, sizeof err);
    if (writerSchema == NULL) {
        free(schemaJson);
        statePortableFree(&trailer);
        snprintf(why, whySize, "%s", N_("This save state was made by an older version and cannot be shared."));
        return 0;
    }
    uint8_t* packedSchema = NULL;
    size_t packedSchemaLen = 0;
    int packedOk = stateSchemaPack(schemaJson, schemaLen, &packedSchema, &packedSchemaLen);
    free(schemaJson);
    if (!packedOk || packedSchemaLen > STATE_SIGN_SCHEMA_MAX) {
        free(packedSchema);
        stateSchemaFree(writerSchema);
        statePortableFree(&trailer);
        snprintf(why, whySize, "%s", packedOk ? N_("This save state file is too large.") : N_("Out of memory"));
        return 0;
    }
    StateHeader storedH;
    uint8_t* body = NULL;
    uint8_t* scrubbed = NULL;
    size_t scrubbedSize = 0;
    uint8_t* thumb = NULL;
    char ioErr[256] = "";
    int ok = stateFileImageStored(src, &storedH, &body, ioErr, sizeof ioErr) &&
             stateFileScrubBody(body, (size_t)storedH.bodySize, scrubModuleCb, writerSchema, &scrubbed, &scrubbedSize,
                                ioErr, sizeof ioErr);
    free(body);
    stateSchemaFree(writerSchema);
    if (ok) {
        (void)stateFileImageThumb(src, &thumb);
        storedH.bodySize = scrubbedSize;
        storedH.bodyHash = stateHash(scrubbed, scrubbedSize, 0);
        ok = stateFileWriteShared(destPath, &storedH, thumb, scrubbed, &trailer, packedSchema, packedSchemaLen, ioErr,
                                  sizeof ioErr);
    }
    if (!ok) {
        fprintf(stderr, "state: export failed: %s\n", ioErr);
        snprintf(why, whySize, "%s",
                 strcmp(ioErr, "out of memory") == 0 ? N_("Out of memory") : N_("Could not share this save state."));
    }
    free(thumb);
    free(scrubbed);
    free(packedSchema);
    statePortableFree(&trailer);
    return ok;
}
