/*
 * Which release this copy is, and how it was installed (release.h).
 */
#include "release.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RELEASE_FILE_MAX 4096 /* a few key=value lines (version=, kind=, in some release= or setup=), never this long */

static const char* const KIND_NAMES[RELEASE_KINDS] = {
    [RELEASE_DEV] = "dev",         [RELEASE_TARBALL] = "tarball", [RELEASE_ZIP] = "zip",
    [RELEASE_SETUP] = "setup",     [RELEASE_ANDROID] = "android", [RELEASE_DEB] = "deb",
    [RELEASE_ARCH] = "arch",       [RELEASE_GENTOO] = "gentoo",   [RELEASE_FREEBSD] = "freebsd",
};

static struct {
    int known;
    char version[16];
    ReleaseKind kind;
    char path[1024];
    char why[96];   /* a development build's reason, for the log */
    char setup[32]; /* setup=: the setup screen at the next start (release.h) */
    char platform[32]; /* platform=: an archive made for one system (release.h) */
} rel;

const char* releaseKindName(ReleaseKind kind) {
    return (int)kind >= 0 && (int)kind < RELEASE_KINDS ? KIND_NAMES[kind] : KIND_NAMES[RELEASE_DEV];
}

int releaseUpdatesItself(ReleaseKind kind) {
    return kind == RELEASE_TARBALL || kind == RELEASE_ZIP || kind == RELEASE_SETUP || kind == RELEASE_ANDROID;
}

/* The release version's rules are packaging/release_version.py's, their one definition; a check in the
 * development repository runs releaseVersionValid and releaseLegacyVersion on that file's table of versions. */

/* 2000 through 2099: the only century year is 2000, which is a leap year, so every fourth year is. */
static int leapYear(int year) {
    return year % 4 == 0;
}

static int daysInMonth(int year, int month) {
    static const int days[] = {0, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month == 2 && leapYear(year)) return 29;
    return days[month];
}

/* N, or R: 0, or digits without a leading zero, the whole of s. digits is how many there are. */
static int wholeNumber(const char* s, size_t digits, int maxDigits, unsigned long* out) {
    if (digits == 0 || digits > (size_t)maxDigits || s[digits] != '\0' || (digits > 1 && s[0] == '0')) return 0;
    unsigned long n = 0;
    for (size_t i = 0; i < digits; i++) n = n * 10 + (unsigned long)(s[i] - '0');
    *out = n;
    return 1;
}

/* v's parts when it is a release version: 3 for YYYY.MM.N (*third N, *rel 0), 4 for YYYY.MM.DD.R (*third DD,
 * *rel R); 0 when it is none. */
static int versionParts(const char* v, int* year, int* month, unsigned long* third, unsigned long* rel) {
    /* 20YY */
    if (v == NULL || v[0] != '2' || v[1] != '0') return 0;
    for (int i = 2; i < 4; i++)
        if (v[i] < '0' || v[i] > '9') return 0;
    if (v[4] != '.') return 0;
    /* MM, 01-12 */
    if (v[5] < '0' || v[5] > '1' || v[6] < '0' || v[6] > '9') return 0;
    *month = (v[5] - '0') * 10 + (v[6] - '0');
    if (*month < 1 || *month > 12 || v[7] != '.') return 0;
    *year = (v[0] - '0') * 1000 + (v[1] - '0') * 100 + (v[2] - '0') * 10 + (v[3] - '0');
    const char* rest = v + 8;
    /* YYYY.MM.DD.R from 1 December 2026: the day is two digits, so this is not YYYY.MM.N. R is 0 through 99:
     * the Android versionCode keeps two digits for it. The whole is at most 13 characters. */
    if (rest[0] != '\0' && rest[1] != '\0' && rest[2] == '.') {
        if (rest[0] < '0' || rest[0] > '3' || rest[1] < '0' || rest[1] > '9') return 0;
        *third = (unsigned long)((rest[0] - '0') * 10 + (rest[1] - '0'));
        if (*third < 1 || *third > (unsigned long)daysInMonth(*year, *month)) return 0;
        if (*year < 2026 || (*year == 2026 && *month < 12)) return 0;
        if (!wholeNumber(rest + 3, strspn(rest + 3, "0123456789"), 2, rel)) return 0;
        return 4;
    }
    /* YYYY.MM.N through November 2026's counter 40; the whole fits a state header's 15 characters. */
    *rel = 0;
    if (!wholeNumber(rest, strspn(rest, "0123456789"), 7, third)) return 0;
    if (*year > 2026 || (*year == 2026 && *month > 11) || (*year == 2026 && *month == 11 && *third > 40)) return 0;
    return 3;
}

int releaseVersionValid(const char* v) {
    int year, month;
    unsigned long third, rel;
    return versionParts(v, &year, &month, &third, &rel) != 0;
}

int releaseLegacyVersion(const char* v, char* out, size_t size) {
    int year, month;
    unsigned long third, rel;
    int parts = versionParts(v, &year, &month, &third, &rel);
    if (size > 0) out[0] = '\0';
    if (parts == 0 || size == 0) return 0;
    int n = parts == 3 ? snprintf(out, size, "%s", v)
                       : snprintf(out, size, "%04d.%02d.%lu", year, month, third * 100 + rel);
    if (n < 0 || (size_t)n >= size) {
        out[0] = '\0';
        return 0;
    }
    return 1;
}

static ReleaseKind kindNamed(const char* word) {
    for (int k = RELEASE_DEV + 1; k < RELEASE_KINDS; k++)
        if (strcmp(word, KIND_NAMES[k]) == 0) return (ReleaseKind)k;
    return RELEASE_DEV;
}

/* One line's key and value, spaces around each trimmed; 0 for a blank line or a comment. */
static int splitLine(char* line, char** key, char** value) {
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

int releaseParse(const char* text, char* version, size_t size, ReleaseKind* kind) {
    if (size > 0) version[0] = '\0';
    *kind = RELEASE_DEV;
    if (text == NULL || size == 0) return 0;
    size_t length = strlen(text);
    if (length >= RELEASE_FILE_MAX) return 0;
    char copy[RELEASE_FILE_MAX];
    memcpy(copy, text, length + 1);
    char found[16] = "", day[16] = "", legacy[16];
    int dayGiven = 0;
    ReleaseKind named = RELEASE_DEV;
    for (char* line = copy; line != NULL;) {
        char* next = strchr(line, '\n');
        if (next != NULL) *next++ = '\0';
        char *key, *value;
        if (splitLine(line, &key, &value)) {
            if (strcmp(key, "version") == 0) {
                snprintf(found, sizeof found, "%s", strlen(value) < sizeof found ? value : "");
            } else if (strcmp(key, "release") == 0) {
                snprintf(day, sizeof day, "%s", strlen(value) < sizeof day ? value : "");
                dayGiven = 1;
            } else if (strcmp(key, "kind") == 0) {
                named = kindNamed(value);
            }
        }
        line = next;
    }
    /* release=, when given, is the version, and version= its legacy form, which earlier releases read */
    if (dayGiven) {
        if (!releaseLegacyVersion(day, legacy, sizeof legacy) || strcmp(found, legacy) != 0) return 0;
        snprintf(found, sizeof found, "%s", day);
    }
    if (!releaseVersionValid(found) || named == RELEASE_DEV || strlen(found) >= size) return 0;
    snprintf(version, size, "%s", found);
    *kind = named;
    return 1;
}

/* The value of key, the last one given; "" when there is none, or it does not fit. */
static void lastValue(const char* text, const char* wanted, char* out, size_t size) {
    if (size == 0) return;
    out[0] = '\0';
    if (text == NULL) return;
    size_t length = strlen(text);
    if (length >= RELEASE_FILE_MAX) return;
    char copy[RELEASE_FILE_MAX];
    memcpy(copy, text, length + 1);
    for (char* line = copy; line != NULL;) {
        char* next = strchr(line, '\n');
        if (next != NULL) *next++ = '\0';
        char *key, *value;
        if (splitLine(line, &key, &value) && strcmp(key, wanted) == 0) {
            snprintf(out, size, "%s", strlen(value) < size ? value : "");
        }
        line = next;
    }
}

void releaseParseSetupRequest(const char* text, char* out, size_t size) {
    lastValue(text, "setup", out, size);
}

void releaseParsePlatform(const char* text, char* out, size_t size) {
    lastValue(text, "platform", out, size);
    if (size > 0 && out[strspn(out, "abcdefghijklmnopqrstuvwxyz0123456789_-")] != '\0') out[0] = '\0';
}

#ifndef __ANDROID__
/* Where this copy's release file is: XG_RELEASE_FILE, or beside the executable as release.h says. */
static void filePath(char* out, size_t size) {
    const char* given = getenv("XG_RELEASE_FILE");
    if (given != NULL && given[0] != '\0') {
        snprintf(out, size, "%s", given);
        return;
    }
    const char* base = SDL_GetBasePath(); /* the executable's folder, with its separator */
    if (base == NULL) {
        out[0] = '\0';
        return;
    }
#ifdef _WIN32
    snprintf(out, size, "%srelease.txt", base);
#else
    /* <prefix>/bin/ -> <prefix>/share/xenogears-pc/release.txt */
    char prefix[1024];
    snprintf(prefix, sizeof prefix, "%s", base);
    size_t n = strlen(prefix);
    while (n > 1 && prefix[n - 1] == '/') prefix[--n] = '\0';
    char* slash = strrchr(prefix, '/');
    if (slash != NULL) *slash = '\0';
    snprintf(out, size, "%s/share/xenogears-pc/release.txt", prefix);
#endif
}
#endif

static void load(void) {
    if (rel.known) return;
    rel.known = 1;
    rel.kind = RELEASE_DEV;
#ifdef __ANDROID__
    /* The app's versionName: a release's is its tag's version; a development build's is
     * <tag>+<hash>[.changes] (port/android/app/build.gradle), which is no release version. */
    const char* name = getenv("XG_APP_VERSION");
    if (name != NULL && releaseVersionValid(name)) {
        snprintf(rel.version, sizeof rel.version, "%s", name);
        rel.kind = RELEASE_ANDROID;
    } else {
        snprintf(rel.why, sizeof rel.why, "the app's version %s is not a release's",
                 name != NULL && name[0] != '\0' ? name : "(none)");
    }
#else
    filePath(rel.path, sizeof rel.path);
    if (strcmp(rel.path, "none") == 0 || rel.path[0] == '\0') {
        snprintf(rel.why, sizeof rel.why, "%s", rel.path[0] ? "XG_RELEASE_FILE=none" : "no executable folder");
        return;
    }
    size_t size = 0;
    char* text = (char*)SDL_LoadFile(rel.path, &size);
    if (text == NULL) {
        snprintf(rel.why, sizeof rel.why, "no release file");
        return;
    }
    if (size >= RELEASE_FILE_MAX || memchr(text, '\0', size) != NULL ||
        !releaseParse(text, rel.version, sizeof rel.version, &rel.kind)) {
        snprintf(rel.why, sizeof rel.why, "its release file names no release");
    }
    if (size < RELEASE_FILE_MAX && memchr(text, '\0', size) == NULL) {
        releaseParseSetupRequest(text, rel.setup, sizeof rel.setup);
        releaseParsePlatform(text, rel.platform, sizeof rel.platform);
    }
    SDL_free(text);
#endif
}

const char* releaseVersion(void) {
    load();
    return rel.version;
}

ReleaseKind releaseKind(void) {
    load();
    return rel.kind;
}

const char* releasePlatform(void) {
    load();
    return rel.platform;
}

const char* releaseFilePath(void) {
    load();
    return rel.path;
}

const char* releaseSetupRequest(void) {
    load();
    return rel.setup;
}

void releaseForget(void) {
    memset(&rel, 0, sizeof rel);
}

void releaseLog(void) {
    load();
    if (rel.kind != RELEASE_DEV) {
        fprintf(stderr, "release: %s (%s%s%s)%s%s\n", rel.version, releaseKindName(rel.kind),
                rel.platform[0] ? ", " : "", rel.platform, rel.path[0] ? ", " : "", rel.path);
    } else {
        fprintf(stderr, "release: none, a development build (%s%s%s)\n", rel.why, rel.path[0] ? ": " : "", rel.path);
    }
}
