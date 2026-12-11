/* Exercise schema filing without a running game or a generated schema. */
#include "../stateportable.c"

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

int main(void) {
    static const uint8_t schema[] = "{\"regions\":[]}";
    static const uint8_t other[] = "{\"regions\":[],\"other\":true}";
    char dir[64], key[80], hidden[80], schemas[80];
    char path[1100] = "", mac[1120], why[300] = "";
    snprintf(dir, sizeof dir, "xg-stateportabletest-%llu", (unsigned long long)SDL_GetPerformanceCounter());
    snprintf(key, sizeof key, "%s/local.key", dir);
    snprintf(hidden, sizeof hidden, "%s/hidden.json", dir);
    snprintf(schemas, sizeof schemas, "%s/schemas", dir);
    snprintf(own.path, sizeof own.path, "%s/own.json", dir);
    own.known = 1;
    own.hash = stateHash(schema, sizeof schema - 1, 0);

    if (!SDL_CreateDirectory(dir)) {
        fprintf(stderr, "stateportabletest: creating scratch directory: %s\n", SDL_GetError());
        return 1;
    }

    const char* stage = "prepare schema fixtures";
    int ok = SDL_setenv_unsafe("XG_STATE_DIR", dir, 1) == 0 && SDL_setenv_unsafe("XG_STATE_KEY", key, 1) == 0 &&
             SDL_SaveFile(ownPath(), schema, sizeof schema - 1) && stateSchemaFilePath(own.hash, path, sizeof path) &&
             stateSchemaFileWrite(path, schema, sizeof schema - 1, why, sizeof why);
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
    if (!ok) {
        fprintf(stderr, "stateportabletest: %s: %s\n", stage, why[0] ? why : SDL_GetError());
    }

    if (path[0]) {
        snprintf(mac, sizeof mac, "%s.mac", path);
        SDL_RemovePath(mac);
        SDL_RemovePath(path);
    }
    SDL_RemovePath(schemas);
    SDL_RemovePath(ownPath());
    SDL_RemovePath(hidden);
    SDL_RemovePath(key);
    if (!SDL_RemovePath(dir)) {
        fprintf(stderr, "stateportabletest: removing scratch directory: %s\n", SDL_GetError());
        return 1;
    }
    if (ok) puts("stateportabletest: ok (correct schema reused; trusted schema with the wrong hash replaced)");
    return ok ? 0 : 1;
}
