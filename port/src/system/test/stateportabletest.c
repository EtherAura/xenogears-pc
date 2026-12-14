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

    /* The slot menu's reasons (statePortableCanLoad) for a state of another build. */
    static const uint64_t foreign = 0x0123456789abcdefull;
    static uint8_t body[64];
    StateHeader h;
    memset(&h, 0, sizeof h);
    memcpy(h.region, "US", 3);
    h.bodySize = sizeof body;
    h.bodyHash = stateHash(body, sizeof body, 0);
    char plain[80], portable[80], foreignPath[1100] = "", writer[64];
    snprintf(plain, sizeof plain, "%s/plain.xgs", dir);
    snprintf(portable, sizeof portable, "%s/portable.xgs", dir);
    if (ok) {
        stage = "name a writer with no app version";
        writer[0] = '\0';
        statePortableWriter(&h, writer, sizeof writer);
        if (strstr(writer, "another build of the port") == NULL) {
            snprintf(why, sizeof why, "statePortableWriter named an unversioned writer \"%s\"", writer);
            ok = 0;
        }
    }
    if (ok) {
        stage = "refuse a state saved without a trailer";
        why[0] = '\0';
        ok = stateFileWrite(plain, &h, NULL, body, why, sizeof why);
        if (ok) {
            why[0] = '\0';
            if (statePortableCanLoad(&h, plain, why, sizeof why)) {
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
        if (statePortableCanLoad(&flagged, plain, why, sizeof why)) {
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
            if (statePortableCanLoad(&read, portable, why, sizeof why)) {
                snprintf(why, sizeof why, "statePortableCanLoad took a state whose schema is not filed");
                ok = 0;
            } else if (strstr(why, expected) == NULL || strstr(why, "missing from the save folder") == NULL) {
                ok = 0;
            }
        }
    }
    if (ok) {
        stage = "take a state whose schema is filed in the save folder";
        StateHeader read;
        why[0] = '\0';
        ok = stateSchemaFileWrite(foreignPath, other, sizeof other - 1, why, sizeof why) &&
             stateFileReadHeader(portable, &read, NULL);
        if (ok) {
            why[0] = '\0';
            if (statePortableCanLoad(&read, portable, why, sizeof why) != 1) {
                if (why[0] == '\0') {
                    snprintf(why, sizeof why, "statePortableCanLoad refused a state whose schema is filed");
                }
                ok = 0;
            }
        }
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
    free(packed);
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
    if (ok)
        puts("stateportabletest: ok (XG_STATE_SCHEMA=none and a missing file gave no path and slots off, an "
             "existing file gave its path and slots on; correct schema reused; trusted schema with the wrong hash replaced; "
             "filed schema trusted; released hash with another digest and unknown hash refused; "
             "schema with a removed .mac rewritten and trusted; altered or missing own schema refused, "
             "nothing filed; unversioned writer named another build; CanLoad refused a state without the "
             "portable flag, a portable header with no readable trailer and a state whose schema is missing "
             "from schemas/, and took it once that schema was filed; readSchema read raw and packed JSON "
             "NUL-terminated and refused a truncated stream, a size of 2^31 and a missing file)");
    return ok ? 0 : 1;
}
