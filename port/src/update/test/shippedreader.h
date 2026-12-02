/* FIXTURE, for updatemanifesttest only (never built into the game): the readers of the releases before the
 * day form (YYYY.MM.N, through November 2026's counter 40), kept as they shipped, so the test can show what
 * those updaters make of what later releases publish. Copied from port/src/system/release.c
 * (releaseVersionValid, releaseParse) and port/src/update/update_manifest.c (updateManifestParse, its asset
 * line, updateVersionCompare) as they were before the day form; renamed shipped*, the messages kept. Never
 * change their logic: it is what players' copies run. */
#ifndef PORT_UPDATE_TEST_SHIPPEDREADER_H
#define PORT_UPDATE_TEST_SHIPPEDREADER_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "update/update_manifest.h"

#define SHIPPED_RELEASE_FILE_MAX 4096

/* release.c: YYYY.MM.N only, any year 20YY and month, N without leading zeros, 15 characters at most. */
static int shippedVersionValid(const char* v) {
    if (v == NULL || v[0] != '2' || v[1] != '0') return 0;
    for (int i = 2; i < 4; i++)
        if (v[i] < '0' || v[i] > '9') return 0;
    if (v[4] != '.') return 0;
    if (v[5] < '0' || v[5] > '1' || v[6] < '0' || v[6] > '9') return 0;
    int month = (v[5] - '0') * 10 + (v[6] - '0');
    if (month < 1 || month > 12 || v[7] != '.') return 0;
    const char* n = v + 8;
    size_t digits = strspn(n, "0123456789");
    if (digits == 0 || n[digits] != '\0' || (digits > 1 && n[0] == '0')) return 0;
    return 8 + digits <= 15;
}

static ReleaseKind shippedKindNamed(const char* word) {
    for (int k = RELEASE_DEV + 1; k < RELEASE_KINDS; k++)
        if (strcmp(word, releaseKindName((ReleaseKind)k)) == 0) return (ReleaseKind)k;
    return RELEASE_DEV;
}

static int shippedSplitLine(char* line, char** key, char** value) {
    while (*line == ' ' || *line == '\t') line++;
    if (*line == '\0' || *line == '#') return 0;
    char* eq = strchr(line, '=');
    if (eq == NULL) return 0;
    char* end = eq;
    while (end > line && (end[-1] == ' ' || end[-1] == '\t')) end--;
    *end = '\0';
    char* v = eq + 1;
    while (*v == ' ' || *v == '\t') v++;
    char* vend = v + strlen(v);
    while (vend > v && (vend[-1] == ' ' || vend[-1] == '\t' || vend[-1] == '\r')) vend--;
    *vend = '\0';
    *key = line;
    *value = v;
    return 1;
}

/* release.c: the last version= line and the kind; other keys passed over. update_install.c refuses an
 * archive whose release.txt this does not read as the manifest's version and the copy's kind. */
static int shippedReleaseParse(const char* text, char* version, size_t size, ReleaseKind* kind) {
    if (size > 0) version[0] = '\0';
    *kind = RELEASE_DEV;
    if (text == NULL || size == 0) return 0;
    size_t length = strlen(text);
    if (length >= SHIPPED_RELEASE_FILE_MAX) return 0;
    char copy[SHIPPED_RELEASE_FILE_MAX];
    memcpy(copy, text, length + 1);
    char found[16] = "";
    ReleaseKind named = RELEASE_DEV;
    for (char* line = copy; line != NULL;) {
        char* next = strchr(line, '\n');
        if (next != NULL) *next++ = '\0';
        char *key, *value;
        if (shippedSplitLine(line, &key, &value)) {
            if (strcmp(key, "version") == 0) {
                snprintf(found, sizeof found, "%s", strlen(value) < sizeof found ? value : "");
            } else if (strcmp(key, "kind") == 0) {
                named = shippedKindNamed(value);
            }
        }
        line = next;
    }
    if (!shippedVersionValid(found) || named == RELEASE_DEV || strlen(found) >= size) return 0;
    snprintf(version, size, "%s", found);
    *kind = named;
    return 1;
}

static int shippedHexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static int shippedHexBytes(const char* text, size_t digits, uint8_t* out) {
    for (size_t i = 0; i < digits / 2; i++) {
        int hi = shippedHexDigit(text[2 * i]), lo = shippedHexDigit(text[2 * i + 1]);
        if (hi < 0 || lo < 0) return 0;
        out[i] = (uint8_t)(hi * 16 + lo);
    }
    return 1;
}

static int shippedNameOk(const char* s) {
    if (s[0] == '\0' || s[0] == '.') return 0;
    for (const char* p = s; *p; p++) {
        char c = *p;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' ||
              c == '-' || c == '+'))
            return 0;
    }
    return 1;
}

static int shippedUrlOk(const char* s) {
    if (strncmp(s, "https://", 8) != 0 || s[8] == '\0') return 0;
    for (const char* p = s; *p; p++)
        if ((unsigned char)*p <= ' ' || (unsigned char)*p >= 0x7F || *p == '"' || *p == '\\') return 0;
    return 1;
}

static int shippedParseAsset(char* value, UpdateAsset* a, char* why, size_t whySize) {
    char* field[5];
    int n = 0;
    for (char* p = strtok(value, " "); p != NULL && n < 6; p = strtok(NULL, " ")) {
        if (n == 5) {
            snprintf(why, whySize, "an asset line has more than five fields");
            return 0;
        }
        field[n++] = p;
    }
    if (n != 5) {
        snprintf(why, whySize, "an asset line has %s fields, not five", n == 0 ? "no" : "too few");
        return 0;
    }
    a->kind = RELEASE_DEV;
    for (int k = RELEASE_DEV + 1; k < RELEASE_KINDS; k++)
        if (strcmp(field[0], releaseKindName((ReleaseKind)k)) == 0) a->kind = (ReleaseKind)k;
    if (a->kind == RELEASE_DEV) {
        snprintf(why, whySize, "an asset of an unknown kind (%s)", field[0]);
        return 0;
    }
    if (strlen(field[1]) >= sizeof a->platform || !shippedNameOk(field[1])) {
        snprintf(why, whySize, "an asset's platform is not a name (%.40s)", field[1]);
        return 0;
    }
    snprintf(a->platform, sizeof a->platform, "%s", field[1]);
    size_t digits = strspn(field[2], "0123456789");
    if (digits == 0 || digits > 15 || field[2][digits] != '\0' || (digits > 1 && field[2][0] == '0')) {
        snprintf(why, whySize, "an asset's size is not a number of bytes (%.20s)", field[2]);
        return 0;
    }
    a->size = strtoull(field[2], NULL, 10);
    if (strlen(field[3]) != 128 || !shippedHexBytes(field[3], 128, a->sha512)) {
        snprintf(why, whySize, "an asset's SHA-512 is not 128 lower-case hex digits");
        return 0;
    }
    if (strlen(field[4]) >= sizeof a->name || !shippedNameOk(field[4])) {
        snprintf(why, whySize, "an asset's file name is not one (%.60s)", field[4]);
        return 0;
    }
    snprintf(a->name, sizeof a->name, "%s", field[4]);
    return 1;
}

/* update_manifest.c: a version= that is not YYYY.MM.N refuses the whole manifest; unknown keys are passed
 * over. */
static int shippedManifestParse(const char* text, size_t n, UpdateManifest* m, char* why, size_t whySize) {
    memset(m, 0, sizeof *m);
    m->format = -1;
    m->updates = -1;
    if (text == NULL || n == 0 || n > UPDATE_MANIFEST_MAX) {
        snprintf(why, whySize, "empty, or longer than a manifest");
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)text[i];
        if (c == 0 || c >= 0x80 || (c < ' ' && c != '\n' && c != '\r' && c != '\t')) {
            snprintf(why, whySize, "not a text file (byte %s)", c == 0 ? "0" : "out of range");
            return 0;
        }
    }
    char* copy = malloc(n + 1);
    if (copy == NULL) {
        snprintf(why, whySize, "out of memory");
        return 0;
    }
    memcpy(copy, text, n);
    copy[n] = '\0';
    int ok = 1;
    for (char *line = copy, *next; ok && line != NULL; line = next) {
        next = strchr(line, '\n');
        if (next != NULL) *next++ = '\0';
        size_t len = strlen(line);
        if (len > 0 && line[len - 1] == '\r') line[--len] = '\0';
        if (len == 0 || line[0] == '#') continue;
        char* eq = strchr(line, '=');
        if (eq == NULL) {
            snprintf(why, whySize, "a line is not key=value (%.40s)", line);
            ok = 0;
            break;
        }
        *eq = '\0';
        const char* key = line;
        char* value = eq + 1;
        if (strcmp(key, "format") == 0) {
            if (m->format != -1 || strcmp(value, "1") != 0) {
                snprintf(why, whySize, "format %.20s, or twice: this build reads format 1", value);
                ok = 0;
            } else {
                m->format = 1;
            }
        } else if (strcmp(key, "version") == 0) {
            if (m->version[0] != '\0' || !shippedVersionValid(value)) {
                snprintf(why, whySize, "version %.20s is not a release's, or given twice", value);
                ok = 0;
            } else {
                snprintf(m->version, sizeof m->version, "%s", value);
            }
        } else if (strcmp(key, "page") == 0 || strcmp(key, "download") == 0) {
            char* dest = key[0] == 'p' ? m->page : m->download;
            if (dest[0] != '\0' || strlen(value) >= sizeof m->page || !shippedUrlOk(value)) {
                snprintf(why, whySize, "%s is not an https address, or given twice", key);
                ok = 0;
            } else {
                snprintf(dest, sizeof m->page, "%s", value);
            }
        } else if (strcmp(key, "updates") == 0) {
            if (m->updates != -1 || (strcmp(value, "on") != 0 && strcmp(value, "off") != 0)) {
                snprintf(why, whySize, "updates is %.10s, not on or off, or given twice", value);
                ok = 0;
            } else {
                m->updates = strcmp(value, "on") == 0;
            }
        } else if (strcmp(key, "asset") == 0) {
            if (m->assets == UPDATE_ASSETS_MAX) {
                snprintf(why, whySize, "more assets than a manifest holds");
                ok = 0;
            } else if (shippedParseAsset(value, &m->asset[m->assets], why, whySize)) {
                m->assets++;
            } else {
                ok = 0;
            }
        } /* other keys: a later format's */
    }
    free(copy);
    if (!ok) return 0;
    if (m->format != 1 || m->version[0] == '\0' || m->page[0] == '\0' || m->updates == -1 ||
        (m->assets > 0 && m->download[0] == '\0')) {
        snprintf(why, whySize, "no %s line", m->format != 1 ? "format" : m->version[0] == '\0' ? "version"
                                             : m->page[0] == '\0'  ? "page" : m->updates == -1 ? "updates" : "download");
        return 0;
    }
    for (int i = 0; i < m->assets; i++)
        for (int j = 0; j < i; j++)
            if (strcmp(m->asset[i].name, m->asset[j].name) == 0 ||
                (m->asset[i].kind == m->asset[j].kind && strcmp(m->asset[i].platform, m->asset[j].platform) == 0)) {
                snprintf(why, whySize, "two assets of one name, or of one kind and platform (%s)", m->asset[i].name);
                return 0;
            }
    return 1;
}

/* update_manifest.c: three numbers compared in turn. */
static int shippedVersionCompare(const char* a, const char* b) {
    unsigned long x[3], y[3];
    const char* v[2] = {a, b};
    unsigned long* part[2] = {x, y};
    for (int i = 0; i < 2; i++) {
        char* end;
        part[i][0] = strtoul(v[i], &end, 10);
        part[i][1] = strtoul(end + 1, &end, 10);
        part[i][2] = strtoul(end + 1, NULL, 10);
    }
    for (int i = 0; i < 3; i++)
        if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    return 0;
}

#endif
