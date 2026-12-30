/* Exercise schema filing without a running game or a generated schema. */
#include "../stateconvert.h"

static int failRoStringsNew;

static StateRoStrings* testRoStringsNew(const StateRoSegment* segments, int32_t count) {
    return failRoStringsNew ? NULL : stateRoStringsNew(segments, count);
}

#define stateRoStringsNew testRoStringsNew
#include "../stateportable.c"
#undef stateRoStringsNew

/* These game symbols are referenced by the unused runtime paths. */
PortModule portModules[1];
const int portModuleCount = 0;
unsigned char pcScratchpad[1];
unsigned char* portHeapStart(void) { return NULL; }
unsigned char* portHeapEnd(void) { return NULL; }
unsigned char* gameStackBase(void) { return NULL; }
size_t gameStackSize(void) { return 0; }
void pcResumeGame(void) {}
void stateServe(void) {}

static int filedHashIs(const char* path, uint64_t hash, char* why, size_t size) {
    uint8_t* bytes = NULL;
    size_t n = 0;
    int trusted = 0;
    int ok = stateSchemaFileReadTrusted(path, &bytes, &n, &trusted, why, size);
    if (ok && (!trusted || stateHash(bytes, n, 0) != hash)) {
        snprintf(why, size, "unexpected schema trust or content hash");
        ok = 0;
    }
    free(bytes);
    return ok;
}

static int checkMake(const char* dir, int32_t safePoint, char* why, size_t size) {
    static const char schema[] =
        "{\"types\":{\"1\":{\"k\":\"int\",\"size\":4,\"signed\":true}},"
        "\"sections\":{\"test.data\":[4096,4100]},"
        "\"variables\":[{\"name\":\"safePointId\",\"addr\":4096,\"size\":4,\"module\":\"test\","
        "\"section\":\"data\",\"retail\":null,\"tid\":\"1\"}]}";
    static const uint8_t tag[] = "mem.test.data";
    uint32_t value = SDL_Swap32LE((uint32_t)safePoint);
    uint8_t body[STATE_CHUNK_HEAD(sizeof tag - 1) + sizeof value];
    size_t head = stateChunkHead(body, tag, sizeof tag - 1, sizeof value);
    memcpy(body + head, &value, sizeof value);

    char path[1100], mac[1120];
    why[0] = '\0';
    snprintf(own.path, sizeof own.path, "%s/own.json", dir);
    own.known = 1;
    own.hash = stateHash(schema, sizeof schema - 1, 0);
    own.filed = 0;
    if (!SDL_SaveFile(ownPath(), schema, sizeof schema - 1) || !stateSchemaFilePath(own.hash, path, sizeof path)) {
        return 0;
    }
    snprintf(mac, sizeof mac, "%s.mac", path);
    if ((SDL_GetPathInfo(path, NULL) && !SDL_RemovePath(path)) ||
        (SDL_GetPathInfo(mac, NULL) && !SDL_RemovePath(mac))) {
        return 0;
    }

    /* Cache the synthetic schema as if this image had already checked it. */
    StateSchema* writer = stateSchemaParse(schema, sizeof schema - 1, why, size);
    if (writer == NULL) return 0;
    SDL_InitState savedInit = own.init;
    StateSchema* savedSchema = own.schema;
    own.schema = writer;
    SDL_SetInitialized(&own.init, true);
    StatePortable out;
    memset(&out, 0xff, sizeof out);
    int made = statePortableMake(body, sizeof body, &out, why, size);
    own.init = savedInit;
    own.schema = savedSchema;
    stateSchemaFree(writer);

    int ok = 0;
    if (safePoint == 0) {
        const unsigned char empty[sizeof out] = {0};
        if (made != 0) {
            snprintf(why, size, "statePortableMake accepted a zero safe point");
        } else if (memcmp(&out, empty, sizeof out) != 0) {
            snprintf(why, size, "statePortableMake left a trailer after refusal");
        } else if (own.filed || SDL_GetPathInfo(path, NULL) || SDL_GetPathInfo(mac, NULL)) {
            snprintf(why, size, "statePortableMake filed a schema after refusal");
        } else {
            ok = strstr(why, "safe point") != NULL;
        }
    } else if (made == 1) {
        if (out.safePoint != safePoint || out.schemaHash != own.hash) {
            snprintf(why, size, "the trailer has the wrong safe point or schema hash");
        } else {
            ok = filedHashIs(path, own.hash, why, size);
        }
    }
    if (made) statePortableFree(&out);
    SDL_RemovePath(mac);
    SDL_RemovePath(path);
    return ok;
}

static size_t putChunk(uint8_t* out, const char* tag, const void* data, size_t size) {
    size_t head = stateChunkHead(out, (const uint8_t*)tag, (int)strlen(tag), size);
    memcpy(out + head, data, size);
    return head + size;
}

static int checkEmptyRefusal(const StateHeader* h, const uint8_t* body, const char* path, const uint8_t* now,
                             size_t n, char* why, size_t size) {
    StateConvertResult result;
    const unsigned char empty[sizeof result] = {0};
    memset(&result, 0xff, sizeof result);
    why[0] = '\0';
    if (statePortableConvert(h, body, NULL, path, now, n, &result, why, size) != 0) {
        snprintf(why, size, "statePortableConvert accepted the state");
        stateConvertResultFree(&result);
        return 0;
    }
    if (memcmp(&result, empty, sizeof result) != 0) {
        snprintf(why, size, "statePortableConvert left a result after refusal");
        return 0;
    }
    return 1;
}

static int checkOwnConvert(const char* path, int truncateWriter, char* why, size_t size) {
    static const char schema[] =
        "{\"version\":\"" SCHEMA_VERSION "\",\"types\":{\"1\":{\"k\":\"int\",\"size\":4,\"signed\":true}},"
        "\"sections\":{\"test.data\":[4096,4100]},"
        "\"variables\":[{\"name\":\"safePointId\",\"addr\":4096,\"size\":4,\"module\":\"test\","
        "\"section\":\"data\",\"retail\":null,\"tid\":\"1\"}]}";
    StatePortable trailer = {.schemaHash = stateHash(schema, sizeof schema - 1, 0), .safePoint = 7};
    uint32_t point = SDL_Swap32LE((uint32_t)trailer.safePoint);
    uint8_t sp[8] = {1, 2, 3, 4, 5, 6, 7, 8}, frames[16] = {9, 10, 11, 12};
    uint8_t now[128];
    size_t n = putChunk(now, "mem.test.data", &point, sizeof point);
    n += putChunk(now + n, "mem.stack.sp", sp, sizeof sp);
    n += putChunk(now + n, "mem.stack", frames, sizeof frames);
    StateHeader h = {0};
#ifdef VERSION_JP
    memcpy(h.region, "JP", 3);
#else
    memcpy(h.region, "US", 3);
#endif
    /* A truncated writer lacks the final payload byte, but its header still has the correct body size and hash. */
    h.bodySize = truncateWriter ? n - 1 : n;
    h.bodyHash = stateHash(now, (size_t)h.bodySize, 0);
    char filed[1100];
    why[0] = '\0';
    if (!SDL_SaveFile(ownPath(), schema, sizeof schema - 1) ||
        !stateFileWritePortable(path, &h, NULL, now, &trailer, why, size) ||
        !stateSchemaFilePath(trailer.schemaHash, filed, sizeof filed)) {
        return 0;
    }
    if (SDL_GetPathInfo(filed, NULL)) {
        snprintf(why, size, "the save folder already has this build's schema");
        return 0;
    }

    /* Cache the reader as in checkMake. The converter reads the writer anew from ownPath(). */
    StateSchema* reader = stateSchemaParseAt(schema, sizeof schema - 1, stateImageBias(), why, size);
    if (reader == NULL) return 0;
    SDL_InitState savedInit = own.init;
    StateSchema* savedSchema = own.schema;
    own.schema = reader;
    own.hash = trailer.schemaHash;
    own.filed = 0;
    SDL_SetInitialized(&own.init, true);

    /* The live reader has moved on to another point. Both inputs still have frames. */
    uint32_t current = SDL_Swap32LE(3);
    putChunk(now, "mem.test.data", &current, sizeof current);
    uint8_t* body = NULL;
    StateConvertResult result = {0};
    int ok = statePortableOwnSchema(trailer.schemaHash) == 1 && statePortableOwnSchema(trailer.schemaHash ^ 1) == 0 &&
             stateFileRead(path, &h, &body, why, size) && statePortableCanLoad(&h, NULL, path, why, size) == 1;
    if (ok && truncateWriter) {
        ok = checkEmptyRefusal(&h, body, path, now, n, why, size) && strstr(why, "a damaged state body") != NULL &&
             strstr(why, "this build's own state") == NULL;
    } else if (ok) {
        ok = statePortableConvert(&h, body, NULL, path, now, n, &result, why, size) == 1;
    }
    own.init = savedInit;
    own.schema = savedSchema;
    stateSchemaFree(reader);
    free(body);

    if (ok && !truncateWriter) {
        StateChunkIter it;
        StateChunk chunk;
        const uint64_t zero = 0;
        stateChunkBegin(&it, result.body, result.size);
        if (result.safePoint != trailer.safePoint || result.body == NULL || !stateChunkNext(&it, &chunk) ||
            !stateChunkIs(&chunk, "mem.test.data") || chunk.size != sizeof point ||
            memcmp(chunk.data, &point, sizeof point) != 0) {
            snprintf(why, size, "conversion lost the writer's safe point");
            ok = 0;
        } else if (!stateChunkNext(&it, &chunk) || !stateChunkIs(&chunk, "mem.stack.sp") ||
                   chunk.size != sizeof zero || memcmp(chunk.data, &zero, sizeof zero) != 0) {
            snprintf(why, size, "conversion did not write a zero stack pointer");
            ok = 0;
        } else if (!stateChunkNext(&it, &chunk) || !stateChunkIs(&chunk, "mem.stack") ||
                   chunk.size != 0 || it.pos != result.size) {
            snprintf(why, size, "conversion did not end with an empty stack");
            ok = 0;
        } else if (SDL_GetPathInfo(filed, NULL)) {
            snprintf(why, size, "conversion filed a copy of this build's schema");
            ok = 0;
        }
    }
    stateConvertResultFree(&result);
    return ok;
}

/* Single-read guarantee: once loaded into StateFileImage, neither CanLoad nor Convert re-reads path from disk. */
static int checkHeldImageNoReRead(const char* path, char* why, size_t size) {
    static const char schema[] =
        "{\"version\":\"" SCHEMA_VERSION "\",\"types\":{\"1\":{\"k\":\"int\",\"size\":4,\"signed\":true}},"
        "\"sections\":{\"test.data\":[4096,4100]},"
        "\"variables\":[{\"name\":\"safePointId\",\"addr\":4096,\"size\":4,\"module\":\"test\","
        "\"section\":\"data\",\"retail\":null,\"tid\":\"1\"}]}";
    StatePortable trailer = {.schemaHash = stateHash(schema, sizeof schema - 1, 0), .safePoint = 7};
    uint32_t point = SDL_Swap32LE((uint32_t)trailer.safePoint);
    uint8_t sp[8] = {1, 2, 3, 4, 5, 6, 7, 8}, frames[16] = {9, 10, 11, 12};
    uint8_t now[128];
    size_t n = putChunk(now, "mem.test.data", &point, sizeof point);
    n += putChunk(now + n, "mem.stack.sp", sp, sizeof sp);
    n += putChunk(now + n, "mem.stack", frames, sizeof frames);
    StateHeader h = {0};
#ifdef VERSION_JP
    memcpy(h.region, "JP", 3);
#else
    memcpy(h.region, "US", 3);
#endif
    h.bodySize = n;
    h.bodyHash = stateHash(now, n, 0);
    why[0] = '\0';
    if (!SDL_SaveFile(ownPath(), schema, sizeof schema - 1) ||
        !stateFileWritePortable(path, &h, NULL, now, &trailer, why, size)) {
        return 0;
    }
    StateFileImage img;
    uint8_t* body = NULL;
    if (!stateFileImageRead(path, &img, why, size) || !stateFileImageBody(&img, 0, &h, &body, why, size)) {
        stateFileImageFree(&img);
        return 0;
    }
    /* Clobber the file on disk before calling CanLoad and Convert. */
    if (!SDL_SaveFile(path, "clobbered", 9)) {
        free(body);
        stateFileImageFree(&img);
        return 0;
    }
    StateSchema* reader = stateSchemaParseAt(schema, sizeof schema - 1, stateImageBias(), why, size);
    if (reader == NULL) {
        free(body);
        stateFileImageFree(&img);
        return 0;
    }
    SDL_InitState savedInit = own.init;
    StateSchema* savedSchema = own.schema;
    own.schema = reader;
    own.hash = trailer.schemaHash;
    own.filed = 0;
    SDL_SetInitialized(&own.init, true);
    StateConvertResult result = {0};
    int ok = statePortableCanLoad(&h, &img, path, why, size) == 1 &&
             statePortableConvert(&h, body, &img, path, now, n, &result, why, size) == 1 &&
             result.safePoint == trailer.safePoint;
    own.init = savedInit;
    own.schema = savedSchema;
    stateSchemaFree(reader);
    stateConvertResultFree(&result);
    free(body);
    stateFileImageFree(&img);
    return ok;
}

/* The reader schema and saved body for the foreign-writer fixtures. */
static const uint8_t schema[] = "{\"regions\":[]}";
static const uint8_t body[64] = {0};

/* The reader schema in use as if this image had checked it, from readerIn to readerOut. */
static StateSchema* reader;
static StateSchema* savedSchema;
static SDL_InitState savedInit;

static int readerIn(char* why, size_t size) {
    reader = stateSchemaParse((const char*)schema, sizeof schema - 1, why, size);
    if (reader == NULL) return 0;
    savedInit = own.init;
    savedSchema = own.schema;
    own.schema = reader;
    SDL_SetInitialized(&own.init, true);
    return 1;
}

static void readerOut(void) {
    own.init = savedInit;
    own.schema = savedSchema;
    stateSchemaFree(reader);
}

/* The slot list's answer with that reader; -1 without one. */
static int canLoad(const StateHeader* h, const char* path, char* why, size_t size) {
    if (!readerIn(why, size)) return -1;
    int loads = statePortableCanLoad(h, NULL, path, why, size);
    readerOut();
    return loads;
}

static int checkConvertRefusal(const StateHeader* h, const char* path, char* why, size_t size) {
    if (!readerIn(why, size)) return 0;
    uint8_t now[sizeof body] = {0};
    int ok = checkEmptyRefusal(h, body, path, now, sizeof now, why, size);
    readerOut();
    return ok;
}

/* Step 5 schema priority (embedded preferred over poisoned disk; foreign cache has no .mac;
 * synced disk schema verified by schemaDigest without .mac) and statePortableExport rules. */
static int checkSharingPortable(const char* dir, char* why, size_t size) {
    static const char writerJson[] =
        "{\"version\":\"" SCHEMA_VERSION "\",\"types\":{\"1\":{\"k\":\"int\",\"size\":4,\"signed\":true}},"
        "\"sections\":{\"test.data\":[4096,4100]},"
        "\"variables\":[{\"name\":\"safePointId\",\"addr\":4096,\"size\":4,\"module\":\"test\","
        "\"section\":\"data\",\"retail\":null,\"tid\":\"1\"}]}";
    static const char readerJson[] =
        "{\"version\":\"" SCHEMA_VERSION "\",\"types\":{\"1\":{\"k\":\"int\",\"size\":4,\"signed\":true}},"
        "\"sections\":{\"test.data\":[8192,8196]},"
        "\"variables\":[{\"name\":\"safePointId\",\"addr\":8192,\"size\":4,\"module\":\"test\","
        "\"section\":\"data\",\"retail\":null,\"tid\":\"1\"}]}";
    uint64_t wHash = stateHash(writerJson, sizeof writerJson - 1, 0);
    uint8_t wDigest[STATE_MAC_SIZE];
    stateDigest((const uint8_t*)writerJson, sizeof writerJson - 1, wDigest);
    uint8_t* packedW = NULL;
    size_t packedWLen = 0;
    if (!stateSchemaPack((const uint8_t*)writerJson, sizeof writerJson - 1, &packedW, &packedWLen)) {
        snprintf(why, size, "stateSchemaPack failed");
        return 0;
    }

    StatePortable trailer = {.schemaHash = wHash, .safePoint = 7};
    memcpy(trailer.schemaDigest, wDigest, STATE_MAC_SIZE);
    uint32_t point = SDL_Swap32LE(7);
    uint8_t zero8[8] = {0};
    uint8_t bodyBuf[128];
    size_t bn = putChunk(bodyBuf, "mem.test.data", &point, sizeof point);
    bn += putChunk(bodyBuf + bn, "mem.stack.sp", zero8, 8);
    bn += putChunk(bodyBuf + bn, "mem.stack", NULL, 0);
    StateHeader h = {0};
#ifdef VERSION_JP
    memcpy(h.region, "JP", 3);
#else
    memcpy(h.region, "US", 3);
#endif
    h.bodySize = bn;
    h.bodyHash = stateHash(bodyBuf, bn, 0);

    char sharedPath[1100], fwdPath[1100], poisonPath[1100], cachePath[1100], cacheMac[1120];
    snprintf(sharedPath, sizeof sharedPath, "%s/shared-embed.xgs", dir);
    snprintf(fwdPath, sizeof fwdPath, "%s/shared-fwd.xgs", dir);
    int ok = stateFileWriteShared(sharedPath, &h, NULL, bodyBuf, &trailer, packedW, packedWLen, why, size);
    free(packedW);
    if (!ok) return 0;

    /* Plant a poisoned schema at schemas/<wHash>.xgschema: embedded schema MUST win over it! */
    if (!stateSchemaFilePath(wHash, poisonPath, sizeof poisonPath) ||
        !stateSchemaFilePathDigest(wDigest, cachePath, sizeof cachePath)) {
        SDL_RemovePath(sharedPath);
        return 0;
    }
    snprintf(cacheMac, sizeof cacheMac, "%s.mac", cachePath);
    SDL_SaveFile(poisonPath, "not-valid-schema", 16);
    SDL_RemovePath(cachePath);
    SDL_RemovePath(cacheMac);

    StateSchema* rSchema = stateSchemaParseAt(readerJson, sizeof readerJson - 1, stateImageBias(), why, size);
    if (rSchema == NULL) {
        SDL_RemovePath(poisonPath);
        SDL_RemovePath(sharedPath);
        return 0;
    }
    SDL_InitState savedI = own.init;
    StateSchema* savedS = own.schema;
    uint64_t savedH = own.hash;
    own.schema = rSchema;
    own.hash = stateHash(readerJson, sizeof readerJson - 1, 0);
    SDL_SetInitialized(&own.init, true);

    StateFileImage img;
    StateConvertResult res = {0};
    ok = stateFileImageRead(sharedPath, &img, why, size) &&
         statePortableCanLoad(&img.header, &img, sharedPath, why, size) == 1;
    /* Load once (cacheEmbedded = 0): succeeds via embedded schema, does NOT write cachePath. */
    if (ok) {
        ok = statePortableConvertEx(&img.header, bodyBuf, &img, sharedPath, bodyBuf, bn, 0, &res, why, size) == 1 &&
             !SDL_GetPathInfo(cachePath, NULL);
        stateConvertResultFree(&res);
    }
    /* Always accept (cacheEmbedded = 1): succeeds and caches foreign schema WITHOUT .mac! */
    if (ok) {
        ok = statePortableConvertEx(&img.header, bodyBuf, &img, sharedPath, bodyBuf, bn, 1, &res, why, size) == 1 &&
             SDL_GetPathInfo(cachePath, NULL) && !SDL_GetPathInfo(cacheMac, NULL);
        stateConvertResultFree(&res);
    }
    /* Forwarding a clean shared foreign file succeeds verbatim. */
    if (ok) {
        ok = statePortableExport(&img, fwdPath, why, size) == 1;
        size_t n1 = 0, n2 = 0;
        void* d1 = SDL_LoadFile(sharedPath, &n1);
        void* d2 = SDL_LoadFile(fwdPath, &n2);
        ok = ok && d1 != NULL && d2 != NULL && n1 == n2 && memcmp(d1, d2, n1) == 0;
        SDL_free(d1);
        SDL_free(d2);
    }
    stateFileImageFree(&img);

    own.init = savedI;
    own.schema = savedS;
    own.hash = savedH;
    stateSchemaFree(rSchema);
    SDL_RemovePath(poisonPath);
    SDL_RemovePath(cachePath);
    SDL_RemovePath(cacheMac);
    SDL_RemovePath(sharedPath);
    SDL_RemovePath(fwdPath);
    return ok;
}

int main(void) {
    static const uint8_t other[] = "{\"regions\":[],\"other\":true}";
    char dir[64], key[80], hidden[80], schemas[80];
    char path[1100] = "", mac[1120], why[300] = "";
    snprintf(dir, sizeof dir, "xg-stateportabletest-%llu", (unsigned long long)SDL_GetPerformanceCounter());
    snprintf(key, sizeof key, "%s/local.key", dir);
    snprintf(hidden, sizeof hidden, "%s/hidden.json", dir);
    snprintf(schemas, sizeof schemas, "%s/schemas", dir);
    own.hash = stateHash(schema, sizeof schema - 1, 0);

    if (!SDL_CreateDirectory(dir)) {
        fprintf(stderr, "stateportabletest: creating scratch directory: %s\n", SDL_GetError());
        return 1;
    }

    /* ownPath's XG_STATE_SCHEMA override, looked at before the executable-relative search. statePortableOn
     * is 0 regardless in a build without portable slots (XG_PORTABLE_SLOTS_OFF). */
#ifdef XG_PORTABLE_SLOTS_OFF
    const int slotsOn = 0;
#else
    const int slotsOn = 1;
#endif
    char envMissing[80], envPresent[80];
    snprintf(envMissing, sizeof envMissing, "%s/env-missing.xgschema", dir);
    snprintf(envPresent, sizeof envPresent, "%s/env-present.xgschema", dir);
    const char* stage = "XG_STATE_SCHEMA=none";
    int ok = 1;
    {
        own.known = 0;
        own.path[0] = own.looked[0] = '\0';
        ok = SDL_setenv_unsafe("XG_STATE_SCHEMA", "none", 1) == 0;
        if (ok) {
            const char* p = ownPath();
            if (strcmp(p, "") != 0) {
                snprintf(why, sizeof why, "ownPath returned \"%s\", not \"\"", p);
                ok = 0;
            } else if (strcmp(own.looked, "XG_STATE_SCHEMA=none") != 0) {
                snprintf(why, sizeof why, "own.looked is \"%s\", not \"XG_STATE_SCHEMA=none\"", own.looked);
                ok = 0;
            } else if (statePortableOn() != 0) {
                snprintf(why, sizeof why, "statePortableOn is on with XG_STATE_SCHEMA=none");
                ok = 0;
            }
        }
    }
    if (ok) {
        stage = "XG_STATE_SCHEMA naming a file that does not exist";
        own.known = 0;
        own.path[0] = own.looked[0] = '\0';
        ok = !SDL_GetPathInfo(envMissing, NULL) && SDL_setenv_unsafe("XG_STATE_SCHEMA", envMissing, 1) == 0;
        if (ok) {
            const char* p = ownPath();
            if (strcmp(p, "") != 0) {
                snprintf(why, sizeof why, "ownPath returned \"%s\" for a missing file, not \"\"", p);
                ok = 0;
            } else if (strcmp(own.looked, envMissing) != 0) {
                snprintf(why, sizeof why, "own.looked is \"%s\", not \"%s\"", own.looked, envMissing);
                ok = 0;
            } else if (statePortableOn() != 0) {
                snprintf(why, sizeof why, "statePortableOn is on with XG_STATE_SCHEMA naming a missing file");
                ok = 0;
            }
        }
    }
    if (ok) {
        stage = "XG_STATE_SCHEMA naming a directory";
        own.known = 0;
        own.path[0] = own.looked[0] = '\0';
        ok = SDL_setenv_unsafe("XG_STATE_SCHEMA", dir, 1) == 0;
        if (ok) {
            const char* p = ownPath();
            if (p[0] != '\0') {
                snprintf(why, sizeof why, "ownPath returned \"%s\" for a directory", p);
                ok = 0;
            } else if (strcmp(own.looked, dir) != 0) {
                snprintf(why, sizeof why, "own.looked is \"%s\", not \"%s\"", own.looked, dir);
                ok = 0;
            } else if (statePortableOn() != 0) {
                snprintf(why, sizeof why, "statePortableOn is on with XG_STATE_SCHEMA naming a directory");
                ok = 0;
            }
        }
    }
    if (ok) {
        stage = "XG_STATE_SCHEMA naming a file that exists";
        own.known = 0;
        own.path[0] = own.looked[0] = '\0';
        ok = SDL_SaveFile(envPresent, schema, sizeof schema - 1) &&
             SDL_setenv_unsafe("XG_STATE_SCHEMA", envPresent, 1) == 0;
        if (ok) {
            const char* p = ownPath();
            if (strcmp(p, envPresent) != 0) {
                snprintf(why, sizeof why, "ownPath returned \"%s\", not \"%s\"", p, envPresent);
                ok = 0;
            } else if (strcmp(own.looked, envPresent) != 0) {
                snprintf(why, sizeof why, "own.looked is \"%s\", not \"%s\"", own.looked, envPresent);
                ok = 0;
            } else if (statePortableOn() != slotsOn) {
                snprintf(why, sizeof why, "statePortableOn is %d with XG_STATE_SCHEMA naming an existing file",
                         statePortableOn());
                ok = 0;
            }
        }
    }
    /* Back to the state the stages below expect: no override, own.json in the scratch folder. */
    SDL_unsetenv_unsafe("XG_STATE_SCHEMA");
    SDL_RemovePath(envPresent);
    snprintf(own.path, sizeof own.path, "%s/own.json", dir);
    own.looked[0] = '\0';
    own.known = 1;

    if (ok) {
        stage = "refuse a same-region reader schema from another image";
        const char* image = stateImageIdText();
        char fixtureId[33], fixture[128];
        /* Change the first hex digit. An empty measured identity still lets the fixture parse. */
        snprintf(fixtureId, sizeof fixtureId, "%c%s", image[0] == '0' ? '1' : '0',
                 image + (image[0] != '\0'));
        snprintf(fixture, sizeof fixture, "{\"version\":\"%s\",\"image\":{\"id\":\"%s\"},\"regions\":[]}",
                 SCHEMA_VERSION, fixtureId);
        why[0] = '\0';
        StateSchema* reader = stateSchemaParse(fixture, strlen(fixture), why, sizeof why);
        if (reader == NULL) {
            ok = 0;
        } else if (image[0] == '\0') {
            snprintf(why, sizeof why, "cannot read the native test executable's identity");
            ok = 0;
        } else if (strcmp(stateSchemaImageId(reader), fixtureId) != 0 ||
                   strcmp(stateSchemaImageId(reader), image) == 0) {
            snprintf(why, sizeof why, "parsed reader schema did not preserve the distinct fixture identity");
            ok = 0;
        } else if (describesThis(reader, why, sizeof why) != 0) {
            snprintf(why, sizeof why, "describesThis accepted a reader schema from another image");
            ok = 0;
        } else if (strstr(why, "it was read from another image") == NULL) {
            ok = 0;
        }
        stateSchemaFree(reader);
    }

    if (ok) {
        stage = "prepare schema fixtures";
        ok = SDL_setenv_unsafe("XG_STATE_DIR", dir, 1) == 0 && SDL_setenv_unsafe("XG_STATE_KEY", key, 1) == 0 &&
             SDL_SaveFile(ownPath(), schema, sizeof schema - 1) && stateSchemaFilePath(own.hash, path, sizeof path) &&
             stateSchemaFileWrite(path, schema, sizeof schema - 1, why, sizeof why);
    }
    if (ok) {
        stage = "reuse the correctly filed pair";
        /* Hide the source so fileSchema can only succeed by reusing the filed pair. */
        ok = SDL_RenamePath(ownPath(), hidden) && fileSchema(why, sizeof why) && own.filed &&
             filedHashIs(path, own.hash, why, sizeof why) && SDL_RenamePath(hidden, ownPath());
    }
    if (ok) {
        stage = "file a locally authenticated pair under the wrong hash";
        uint64_t otherHash = stateHash(other, sizeof other - 1, 0);
        ok = otherHash != own.hash && stateSchemaFileWrite(path, other, sizeof other - 1, why, sizeof why) &&
             filedHashIs(path, otherHash, why, sizeof why);
    }
    if (ok) {
        stage = "replace the wrong pair with a trusted pair at the expected hash";
        own.filed = 0;
        ok = fileSchema(why, sizeof why) && own.filed && filedHashIs(path, own.hash, why, sizeof why);
    }
    if (ok) {
        stage = "trust a schema this installation filed";
        snprintf(why, sizeof why, "schemaTrusted refused a filed schema");
        ok = schemaTrusted(stateHash(other, sizeof other - 1, 0), other, sizeof other - 1, 1) != NULL;
    }
    if (ok) {
        stage = "a local filing cannot qualify as a published Windows schema";
        static const char large[] = "{\"exe\":\"xenogears.exe\",\"ro\":[[5393649664,5430771296,24842240]]}";
        StateSchema* writer = stateSchemaParseWriterAt(large, sizeof large - 1, 0, publishedWriter, why, sizeof why);
        ok = !writer && strstr(why, "read-only range") &&
             schemaTrusted(stateHash(large, sizeof large - 1, 0), (const uint8_t*)large, sizeof large - 1, 1);
        stateSchemaFree(writer);
    }
    if (ok) {
        stage = "refuse a published release's name on other bytes";
        /* The fixture's digest must differ from the entry's, so only the digest term can refuse it. */
        uint8_t d[STATE_MAC_SIZE];
        char hex[2 * STATE_MAC_SIZE + 1];
        stateDigest(other, sizeof other - 1, d);
        for (int i = 0; i < STATE_MAC_SIZE; i++) {
            snprintf(hex + 2 * i, 3, "%02x", d[i]);
        }
        snprintf(why, sizeof why, "schemaTrusted took a released hash with a different digest");
        ok = released[0].digest != NULL && strcmp(released[0].digest, hex) != 0 &&
             schemaTrusted(released[0].hash, other, sizeof other - 1, 0) == NULL;
    }
    if (ok) {
        stage = "refuse an unfiled schema with an unknown hash";
        uint64_t unknown = stateHash(other, sizeof other - 1, 0);
        for (const ReleasedSchema* r = released; ok && r->digest != NULL; r++) {
            if (r->hash == unknown) {
                snprintf(why, sizeof why, "the fixture's hash names a published release");
                ok = 0;
            }
        }
        if (ok) {
            snprintf(why, sizeof why, "schemaTrusted took an unknown hash");
            ok = schemaTrusted(unknown, other, sizeof other - 1, 0) == NULL;
        }
    }
    if (ok) {
        stage = "rewrite a correct schema whose .mac was removed";
        snprintf(mac, sizeof mac, "%s.mac", path);
        own.filed = 0;
        ok = SDL_GetPathInfo(path, NULL) && SDL_RemovePath(mac) && !SDL_GetPathInfo(mac, NULL);
        if (ok) {
            why[0] = '\0';
            ok = fileSchema(why, sizeof why) && own.filed && SDL_GetPathInfo(mac, NULL) &&
                 filedHashIs(path, own.hash, why, sizeof why);
        }
    }
    if (ok) {
        stage = "refuse to file when the own schema file was altered";
        own.filed = 0;
        ok = SDL_RemovePath(mac) && SDL_RemovePath(path) && SDL_SaveFile(ownPath(), other, sizeof other - 1);
        if (ok) {
            why[0] = '\0';
            if (fileSchema(why, sizeof why)) {
                snprintf(why, sizeof why, "fileSchema filed an altered own schema");
                ok = 0;
            } else if (strstr(why, "changed since it was read") == NULL) {
                snprintf(why, sizeof why, "fileSchema refused without saying the source changed");
                ok = 0;
            } else if (own.filed) {
                snprintf(why, sizeof why, "fileSchema refused but set own.filed");
                ok = 0;
            } else if (SDL_GetPathInfo(path, NULL)) {
                snprintf(why, sizeof why, "fileSchema refused but left a file at the folder path");
                ok = 0;
            }
        }
        if (ok) {
            ok = SDL_SaveFile(ownPath(), schema, sizeof schema - 1);
        }
    }
    if (ok) {
        stage = "refuse to file when the own schema file is missing";
        own.filed = 0;
        ok = !SDL_GetPathInfo(path, NULL) && SDL_RenamePath(ownPath(), hidden);
        if (ok) {
            why[0] = '\0';
            if (fileSchema(why, sizeof why)) {
                snprintf(why, sizeof why, "fileSchema filed with its own schema file missing");
                ok = 0;
            } else if (strstr(why, "changed since it was read") == NULL) {
                snprintf(why, sizeof why, "fileSchema refused without saying the source changed");
                ok = 0;
            } else if (own.filed) {
                snprintf(why, sizeof why, "fileSchema refused but set own.filed");
                ok = 0;
            } else if (SDL_GetPathInfo(path, NULL)) {
                snprintf(why, sizeof why, "fileSchema refused but left a file at the folder path");
                ok = 0;
            }
        }
        if (ok) {
            ok = SDL_RenamePath(hidden, ownPath());
        }
    }

    if (ok && slotsOn) {
        stage = "file the running game's schema after an update replaces the installed file";
        statePortablePin();
        ok = own.snapshot && SDL_SaveFile(ownPath(), other, sizeof other - 1);
        statePortablePin(); /* a second call must not take the replacement */
        if (ok) {
            own.filed = 0;
            ok = fileSchema(why, sizeof why) && filedHashIs(path, own.hash, why, sizeof why);
        }
        SDL_free(own.snapshot);
        own.snapshot = NULL;
        own.snapshotSize = 0;
        if (ok) ok = SDL_SaveFile(ownPath(), schema, sizeof schema - 1);
    }
    if (ok) {
        stage = "parse a schema for live string lookup";
        StateSchema* liveSchema = stateSchemaParse((const char*)schema, sizeof schema - 1, why, sizeof why);
        ok = liveSchema != NULL;
        if (ok) {
            stage = "keep the segment output null when live string lookup allocation fails";
            StateRoSegment* segments = NULL;
            failRoStringsNew = 1;
            StateRoStrings* live = liveStrings(liveSchema, &segments);
            failRoStringsNew = 0;
            ok = live == NULL && segments == NULL;
            why[0] = '\0';
            if (live != NULL) {
                stateRoStringsFree(live);
                free(segments);
            }
        }
        if (ok) {
            stage = "return the live string lookup and its segments on success";
            StateRoSegment* segments = NULL;
            StateRoStrings* live = liveStrings(liveSchema, &segments);
            ok = live != NULL && segments != NULL;
            stateRoStringsFree(live);
            free(segments);
        }
        stateSchemaFree(liveSchema);
    }

    /* The slot menu's reasons (statePortableCanLoad) for a state of another build. */
    static const uint64_t foreign = 0x0123456789abcdefull;
    StateHeader h, filedHeader;
    memset(&h, 0, sizeof h);
    memcpy(h.region, "US", 3);
    h.bodySize = sizeof body;
    h.bodyHash = stateHash(body, sizeof body, 0);
    char plain[80], portable[80], foreignPath[1100] = "", writer[64];
    snprintf(plain, sizeof plain, "%s/plain.xgs", dir);
    snprintf(portable, sizeof portable, "%s/portable.xgs", dir);
    if (ok) {
        stage = "name writers: unversioned, same version, and another version";
        ok = SDL_setenv_unsafe("XG_APP_VERSION", "2026.12.24.0", 1) == 0;
        if (ok) {
            writer[0] = '\0';
            statePortableWriter(&h, writer, sizeof writer);
            if (strcmp(writer, "another build of the port") != 0) {
                snprintf(why, sizeof why, "statePortableWriter named an unversioned writer \"%s\"", writer);
                ok = 0;
            }
        }
        if (ok) {
            StateHeader sameVer = h;
            snprintf(sameVer.appVersion, sizeof sameVer.appVersion, "2026.12.24.0");
            statePortableWriter(&sameVer, writer, sizeof writer);
            if (strcmp(writer, "another build of the port") != 0) {
                snprintf(why, sizeof why, "statePortableWriter named a same-version writer \"%s\"", writer);
                ok = 0;
            }
        }
        if (ok) {
            StateHeader otherVer = h;
            snprintf(otherVer.appVersion, sizeof otherVer.appVersion, "2026.12.20.0");
            statePortableWriter(&otherVer, writer, sizeof writer);
            if (strcmp(writer, "version 2026.12.20.0") != 0) {
                snprintf(why, sizeof why, "statePortableWriter named another version \"%s\"", writer);
                ok = 0;
            }
        }
    }
    if (ok) {
        stage = "refuse a state saved without a trailer";
        why[0] = '\0';
        ok = stateFileWrite(plain, &h, NULL, body, why, sizeof why);
        if (ok) {
            why[0] = '\0';
            if (statePortableCanLoad(&h, NULL, plain, why, sizeof why)) {
                snprintf(why, sizeof why, "statePortableCanLoad took a state without STATE_FLAG_PORTABLE");
                ok = 0;
            } else if (strstr(why, "saved by another build of the port") == NULL) {
                ok = 0; /* (why says what it said instead) */
            }
        }
    }
    if (ok) {
        stage = "refuse a portable header whose file has no readable trailer";
        StateHeader flagged = h;
        flagged.flags |= STATE_FLAG_PORTABLE;
        why[0] = '\0';
        if (statePortableCanLoad(&flagged, NULL, plain, why, sizeof why)) {
            snprintf(why, sizeof why, "statePortableCanLoad took a portable header without a trailer");
            ok = 0;
        } else if (strstr(why, "cannot read") == NULL) {
            ok = 0;
        }
    }
    if (ok) {
        stage = "refuse a state whose schema is missing from the save folder";
        StatePortable port;
        memset(&port, 0, sizeof port);
        port.schemaHash = foreign;
        why[0] = '\0';
        ok = foreign != own.hash && statePortableOn() && stateSchemaFilePath(foreign, foreignPath, sizeof foreignPath) &&
             !SDL_GetPathInfo(foreignPath, NULL) &&
             stateFileWriteExact(portable, &h, NULL, body, &port, NULL, NULL, why, sizeof why);
        statePortableFree(&port);
        StateHeader read;
        if (ok) {
            ok = stateFileReadHeader(portable, &read, NULL) && (read.flags & STATE_FLAG_PORTABLE);
        }
        if (ok) {
            char expected[64];
            snprintf(expected, sizeof expected, "schemas/%016llx.xgschema", (unsigned long long)foreign);
            why[0] = '\0';
            if (canLoad(&read, portable, why, sizeof why)) {
                snprintf(why, sizeof why, "statePortableCanLoad took a state whose schema is not filed");
                ok = 0;
            } else if (strstr(why, expected) == NULL || strstr(why, "missing from the save folder") == NULL) {
                ok = 0;
            }
        }
        if (ok) {
            stage = "refuse a directory at the writer's schema path";
            why[0] = '\0';
            if (!SDL_CreateDirectory(foreignPath)) {
                ok = 0;
            } else if (canLoad(&read, portable, why, sizeof why)) {
                snprintf(why, sizeof why, "statePortableCanLoad took a directory as the writer's schema");
                ok = 0;
            } else if (strstr(why, "the schema of that version is missing from the save folder") == NULL) {
                ok = 0;
            } else {
                why[0] = '\0';
                ok = SDL_RemovePath(foreignPath);
            }
        }
    }
    if (ok) {
        stage = "refuse a readable portable state when this build has no schema";
        StateHeader read;
        snprintf(why, sizeof why, "the fixture has no readable portable header");
        ok = stateFileReadHeader(portable, &read, NULL) && (read.flags & STATE_FLAG_PORTABLE);
        if (ok) {
            StatePortable port;
            why[0] = '\0';
            ok = stateFileReadPortable(portable, &port, why, sizeof why);
            if (ok && port.schemaHash != foreign) {
                snprintf(why, sizeof why, "the portable trailer names the wrong schema");
                ok = 0;
            }
            statePortableFree(&port);
        }
        if (ok) {
            own.known = 0;
            own.path[0] = own.looked[0] = '\0';
            why[0] = '\0';
            if (SDL_setenv_unsafe("XG_STATE_SCHEMA", "none", 1) != 0) {
                ok = 0;
            } else if (statePortableOn() != 0) {
                snprintf(why, sizeof why, "statePortableOn is on with XG_STATE_SCHEMA=none");
                ok = 0;
            } else if (statePortableCanLoad(&read, NULL, portable, why, sizeof why) != 0) {
                snprintf(why, sizeof why, "statePortableCanLoad took a state with no reader schema");
                ok = 0;
            } else if (strstr(why, "this build has no state schema") == NULL ||
                       strstr(why, "missing from the save folder") != NULL) {
                ok = 0;
            }
            SDL_unsetenv_unsafe("XG_STATE_SCHEMA");
            snprintf(own.path, sizeof own.path, "%s/own.json", dir);
            own.looked[0] = '\0';
            own.known = 1;
        }
    }
    if (ok) {
        stage = "refuse a state when this build's own schema is another image's";
        StateHeader read;
        why[0] = '\0';
        ok = stateFileReadHeader(portable, &read, NULL);
        if (ok && statePortableCanLoad(&read, NULL, portable, why, sizeof why) != 0) { /* (own.json names no image) */
            snprintf(why, sizeof why, "statePortableCanLoad took a state this build cannot convert");
            ok = 0;
        } else if (ok) {
            ok = strstr(why, "this build's state schema cannot be used") != NULL;
        }
    }
    if (ok) {
        stage = "refuse a state whose schema's file holds another schema";
        const uint64_t otherHash = stateHash(other, sizeof other - 1, 0);
        why[0] = '\0';
        ok = stateSchemaFileWrite(foreignPath, other, sizeof other - 1, why, sizeof why) &&
             stateFileReadHeader(portable, &filedHeader, NULL) && filedHashIs(foreignPath, otherHash, why, sizeof why);
        if (ok && otherHash == foreign) {
            snprintf(why, sizeof why, "the filed schema matches the trailer hash");
            ok = 0;
        }
        if (ok) {
            ok = canLoad(&filedHeader, portable, why, sizeof why) == 0 && strstr(why, "is damaged") != NULL;
        }
        if (ok) {
            ok = checkConvertRefusal(&filedHeader, portable, why, sizeof why) && strstr(why, "is damaged") != NULL;
        }
    }
    if (ok) {
        stage = "take a state whose schema this installation filed";
        StatePortable trailer = {.schemaHash = stateHash(other, sizeof other - 1, 0)};
        char writerPath[1100] = "";
        why[0] = '\0';
        if (trailer.schemaHash == own.hash) {
            snprintf(why, sizeof why, "the fixture's hash names this build's schema");
            ok = 0;
        }
        for (const ReleasedSchema* r = released; ok && r->digest != NULL; r++) {
            if (r->hash == trailer.schemaHash) {
                snprintf(why, sizeof why, "the fixture's hash names a published release");
                ok = 0;
            }
        }
        if (ok) {
            ok = stateSchemaFilePath(trailer.schemaHash, writerPath, sizeof writerPath) &&
                 stateSchemaFileWrite(writerPath, other, sizeof other - 1, why, sizeof why) &&
                 filedHashIs(writerPath, trailer.schemaHash, why, sizeof why) &&
                 stateFileWritePortable(portable, &h, NULL, body, &trailer, why, sizeof why) &&
                 stateFileReadHeader(portable, &filedHeader, NULL) &&
                 canLoad(&filedHeader, portable, why, sizeof why) == 1;
        }
        snprintf(mac, sizeof mac, "%s.mac", writerPath);
        if (ok) {
            stage = "refuse the same schema without its .mac";
            ok = SDL_RemovePath(mac) && canLoad(&filedHeader, portable, why, sizeof why) == 0 &&
                 strstr(why, "is not trusted") != NULL && strstr(why, "is damaged") == NULL;
        }
        if (ok) {
            char listed[sizeof why];
            snprintf(listed, sizeof listed, "%s", why);
            ok = checkConvertRefusal(&filedHeader, portable, why, sizeof why) && strcmp(why, listed) == 0;
        }
        if (writerPath[0]) {
            SDL_RemovePath(mac);
            SDL_RemovePath(writerPath);
        }
    }

    if (ok) {
        stage = "convert with this build's schema and no copy in the save folder";
        ok = checkOwnConvert(portable, 0, why, sizeof why);
    }
    if (ok) {
        stage = "refuse a truncated writer chunk without blaming the reader";
        ok = checkOwnConvert(portable, 1, why, sizeof why);
    }

    /* readSchema: this build's schema, raw JSON or packed under the XGSCHEMA header. */
    char rawPath[80], packedPath[80], damagedPath[80], hugePath[80], missingPath[80];
    snprintf(rawPath, sizeof rawPath, "%s/raw.json", dir);
    snprintf(packedPath, sizeof packedPath, "%s/packed.xgschema", dir);
    snprintf(damagedPath, sizeof damagedPath, "%s/damaged.xgschema", dir);
    snprintf(hugePath, sizeof hugePath, "%s/huge.xgschema", dir);
    snprintf(missingPath, sizeof missingPath, "%s/missing.xgschema", dir);
    uint8_t* packed = NULL;
    size_t packedSize = 0;
    if (ok) {
        stage = "read a raw JSON schema";
        size_t n = 0;
        uint8_t* text = NULL;
        why[0] = '\0';
        ok = SDL_SaveFile(rawPath, other, sizeof other - 1);
        if (ok) {
            text = readSchema(rawPath, &n);
            if (text == NULL) {
                snprintf(why, sizeof why, "readSchema refused a raw JSON file");
                ok = 0;
            } else if (n != sizeof other - 1 || memcmp(text, other, n) != 0 || text[n] != 0) {
                snprintf(why, sizeof why, "readSchema returned %zu bytes, not the file's %zu NUL-terminated", n,
                         sizeof other - 1);
                ok = 0;
            }
        }
        free(text);
    }
    if (ok) {
        stage = "read a packed schema";
        size_t n = 0;
        uint8_t* text = NULL;
        why[0] = '\0';
        /* "XGSCHEMA", the JSON's size as a little-endian u64, the JSON packed by statePack. */
        packed = malloc(16 + statePackBound(sizeof other - 1));
        ok = packed != NULL;
        if (ok) {
            memcpy(packed, "XGSCHEMA", 8);
            for (int i = 0; i < 8; i++) {
                packed[8 + i] = (uint8_t)((uint64_t)(sizeof other - 1) >> (8 * i));
            }
            packedSize = 16 + statePack(other, sizeof other - 1, packed + 16);
            ok = SDL_SaveFile(packedPath, packed, packedSize);
        }
        if (ok) {
            text = readSchema(packedPath, &n);
            if (text == NULL) {
                snprintf(why, sizeof why, "readSchema refused a packed schema");
                ok = 0;
            } else if (n != sizeof other - 1 || memcmp(text, other, n) != 0 || text[n] != 0) {
                snprintf(why, sizeof why, "readSchema unpacked %zu bytes, not the JSON's %zu NUL-terminated", n,
                         sizeof other - 1);
                ok = 0;
            }
        }
        free(text);
    }
    if (ok) {
        stage = "refuse a packed schema whose stream is damaged";
        size_t n = 12345;
        why[0] = '\0';
        /* The header intact, the packed stream cut short. */
        ok = packedSize > 17 && SDL_SaveFile(damagedPath, packed, 16 + (packedSize - 16) / 2);
        if (ok) {
            uint8_t* text = readSchema(damagedPath, &n);
            if (text != NULL || n != 12345) {
                snprintf(why, sizeof why, "readSchema took a truncated packed stream");
                ok = 0;
            }
            free(text);
        }
    }
    if (ok) {
        stage = "refuse a packed schema whose size is 2^31 or more";
        size_t n = 12345;
        why[0] = '\0';
        /* The stream is valid; only the size field (bit 31 set) differs. */
        packed[8 + 3] |= 0x80;
        ok = SDL_SaveFile(hugePath, packed, packedSize);
        packed[8 + 3] &= 0x7f;
        if (ok) {
            uint8_t* text = readSchema(hugePath, &n);
            if (text != NULL || n != 12345) {
                snprintf(why, sizeof why, "readSchema took a size field of 2^31 or more");
                ok = 0;
            }
            free(text);
        }
    }
    if (ok) {
        stage = "refuse a packed schema whose raw/packed ratio exceeds STATE_PACK_RATIO";
        size_t n = 12345;
        why[0] = '\0';
        uint8_t bomb[32];
        memset(bomb, 0, sizeof bomb);
        memcpy(bomb, "XGSCHEMA", 8);
        uint64_t rawBomb = STATE_SCHEMA_MOST; /* 64 MiB claimed from 16 packed bytes */
        for (int i = 0; i < 8; i++) bomb[8 + i] = (uint8_t)(rawBomb >> (8 * i));
        ok = SDL_SaveFile(hugePath, bomb, sizeof bomb);
        if (ok) {
            uint8_t* text = readSchema(hugePath, &n);
            if (text != NULL || n != 12345) {
                snprintf(why, sizeof why, "readSchema accepted a ratio bomb");
                ok = 0;
            }
            free(text);
        }
    }
    if (ok) {
        stage = "refuse a schema file that does not exist";
        size_t n = 12345;
        why[0] = '\0';
        ok = !SDL_GetPathInfo(missingPath, NULL);
        if (ok) {
            uint8_t* text = readSchema(missingPath, &n);
            if (text != NULL || n != 12345) {
                snprintf(why, sizeof why, "readSchema returned bytes for a missing file");
                ok = 0;
            }
            free(text);
        }
    }
    if (ok && slotsOn) {
        stage = "keep packed schema bytes before the first save and reuse them for later reads";
        ok = SDL_SaveFile(ownPath(), packed, packedSize);
        statePortablePin();
        if (ok) ok = own.snapshot && SDL_RemovePath(ownPath());
        for (int i = 0; ok && i < 2; ++i) {
            size_t n = 0;
            uint8_t* text = readSchema(ownPath(), &n);
            ok = text && n == sizeof other - 1 && !memcmp(text, other, n) && !text[n];
            free(text);
        }
        SDL_free(own.snapshot);
        own.snapshot = NULL;
        own.snapshotSize = 0;
        if (ok) ok = SDL_SaveFile(ownPath(), schema, sizeof schema - 1);
    }
    free(packed);
    if (ok) {
        stage = "convert from a held StateFileImage without re-reading disk";
        ok = checkHeldImageNoReRead(portable, why, sizeof why);
    }
    if (ok) {
        stage = "refuse a zero safe point without leaving a trailer or filing a schema";
        ok = checkMake(dir, 0, why, sizeof why);
    }
    if (ok) {
        stage = "make a trailer at safe point 7 and file its trusted schema";
        ok = checkMake(dir, 7, why, sizeof why);
    }
    if (ok) {
        stage = "Step 5 embedded schema priority, no-.mac foreign cache, and verbatim shared forwarding";
        ok = checkSharingPortable(dir, why, sizeof why);
    }
    if (!ok) {
        fprintf(stderr, "stateportabletest: %s: %s\n", stage, why[0] ? why : SDL_GetError());
    }
    SDL_RemovePath(rawPath);
    SDL_RemovePath(packedPath);
    SDL_RemovePath(damagedPath);
    SDL_RemovePath(hugePath);

    if (path[0]) {
        snprintf(mac, sizeof mac, "%s.mac", path);
        SDL_RemovePath(mac);
        SDL_RemovePath(path);
    }
    if (foreignPath[0]) {
        snprintf(mac, sizeof mac, "%s.mac", foreignPath);
        SDL_RemovePath(mac);
        SDL_RemovePath(foreignPath);
    }
    SDL_RemovePath(plain);
    SDL_RemovePath(portable);
    SDL_RemovePath(schemas);
    SDL_RemovePath(ownPath());
    SDL_RemovePath(hidden);
    SDL_RemovePath(key);
    if (!SDL_RemovePath(dir)) {
        fprintf(stderr, "stateportabletest: removing scratch directory: %s\n", SDL_GetError());
        return 1;
    }
    if (ok) {
        puts("stateportabletest: ok (XG_STATE_SCHEMA=none, a missing file and a directory gave no path and slots off, an "
             "existing file gave its path and slots on; same-region reader schema from another image refused; "
             "correct schema reused; trusted schema with the wrong hash replaced; "
             "filed schema trusted; released hash with another digest and unknown hash refused; "
             "schema with a removed .mac rewritten and trusted; altered or missing own schema refused, "
             "nothing filed; unversioned writer named another build; CanLoad refused a state without the "
             "portable flag, a portable header with no readable trailer and a state whose schema path was missing, "
             "a directory or another schema's; CanLoad reported this build has no state schema, or one it cannot "
             "use, for a readable trailer; readSchema read raw and packed JSON "
             "NUL-terminated and refused a truncated stream, a size of 2^31 and a missing file)");
        puts("CanLoad took the writer's schema with its .mac and refused it without, as untrusted. Conversion "
             "refused both bad schemas as CanLoad did and left an empty result.");
        puts("Safe point 0 refused, no file. Trailer has point 7 and the trusted filed schema's hash.");
        puts("Converted with own schema, no filed copy. Safe point 7, zero stack pointer, no frames.");
        puts("Truncated writer chunk reported as a damaged body without blaming the reader. Result empty.");
    }
    return ok ? 0 : 1;
}
