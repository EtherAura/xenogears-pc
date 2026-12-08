/* Which release a copy is (system/release.c), disc-free: release versions as the
 * tags spell them and nothing else, and their legacy form (what the releases
 * before the day form read); release files with comments, CRLF, spaces and keys
 * of later versions, and a day release's release= with its legacy version=;
 * files that name no release (no kind, an unknown one, dev, a bad version, a
 * version= that is not release='s legacy form) read as a development build;
 * the Windows setup's setup= (the setup screen at the next start);
 * then this process's own release from a file named by XG_RELEASE_FILE, and the
 * save state header's version taken from it (statefile.c, with no
 * XG_APP_VERSION). */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L /* setenv, unsetenv under a strict -std= */
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "system/release.h"
#include "system/statefile.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static void setVar(const char* name, const char* value) {
#ifdef _WIN32
    _putenv_s(name, value != NULL ? value : "");
#else
    if (value != NULL) {
        setenv(name, value, 1);
    } else {
        unsetenv(name);
    }
#endif
}

static int legacyIs(const char* v, const char* want) {
    char got[16] = "x";
    int ok = releaseLegacyVersion(v, got, sizeof got);
    if (want == NULL) return ok == 0 && got[0] == '\0';
    return ok == 1 && strcmp(got, want) == 0;
}

static int parses(const char* text, const char* version, ReleaseKind kind) {
    char got[16] = "x";
    ReleaseKind k = RELEASE_SETUP;
    int ok = releaseParse(text, got, sizeof got, &k);
    if (version == NULL) return ok == 0 && got[0] == '\0' && k == RELEASE_DEV;
    return ok == 1 && strcmp(got, version) == 0 && k == kind;
}

int main(void) {
    /* Versions: the tag's without its v. YYYY.MM.N through 2026.11.40, then YYYY.MM.DD.R
     * (packaging/release_version.py; tools/test_release_version.py runs both on its whole table). */
    CHECK(releaseVersionValid("2026.11.26"));
    CHECK(releaseVersionValid("2026.01.0"));
    CHECK(releaseVersionValid("2026.11.40")); /* the last YYYY.MM.N */
    CHECK(releaseVersionValid("2026.10.1234567")); /* 15 characters: a state header's room, still before the change */
    CHECK(!releaseVersionValid("2026.10.12345678"));
    CHECK(!releaseVersionValid("2026.11.41")); /* after v2026.11.40: the day form */
    CHECK(!releaseVersionValid("2026.12.0"));
    CHECK(!releaseVersionValid("2099.12.9"));
    CHECK(releaseVersionValid("2026.12.01.0")); /* the first day release */
    CHECK(releaseVersionValid("2026.12.01.99"));
    CHECK(releaseVersionValid("2028.02.29.0")); /* a leap day */
    CHECK(releaseVersionValid("2099.12.31.99"));
    CHECK(!releaseVersionValid("2026.12.01.100")); /* R stops at 99 */
    CHECK(!releaseVersionValid("2026.11.30.1")); /* November is still YYYY.MM.N */
    CHECK(!releaseVersionValid("2026.02.29.0"));
    CHECK(!releaseVersionValid("2026.12.32.0"));
    CHECK(!releaseVersionValid("2026.04.31.0"));
    CHECK(!releaseVersionValid("v2026.11.26"));
    CHECK(!releaseVersionValid("2026.1.0"));
    CHECK(!releaseVersionValid("2026.13.0"));
    CHECK(!releaseVersionValid("2026.00.1"));
    CHECK(!releaseVersionValid("2026.11.01"));
    CHECK(!releaseVersionValid("2026.11."));
    CHECK(!releaseVersionValid("2026.12.1.0")); /* the day is two digits */
    CHECK(!releaseVersionValid("2026.11.26+abc1234")); /* an Android development build's versionName */
    CHECK(!releaseVersionValid("1999.11.2"));
    CHECK(!releaseVersionValid("2026.11.26 "));
    CHECK(!releaseVersionValid(""));
    CHECK(!releaseVersionValid(NULL));

    /* The legacy form: YYYY.MM.N as it is, YYYY.MM.DD.R as YYYY.MM.(DD * 100 + R). */
    CHECK(legacyIs("2026.11.40", "2026.11.40"));
    CHECK(legacyIs("2026.10.1234567", "2026.10.1234567"));
    CHECK(legacyIs("2026.12.01.0", "2026.12.100"));
    CHECK(legacyIs("2026.12.01.99", "2026.12.199"));
    CHECK(legacyIs("2026.12.10.3", "2026.12.1003"));
    CHECK(legacyIs("2099.12.31.99", "2099.12.3199"));
    CHECK(legacyIs("2026.12.100", NULL)); /* a legacy form is no version of its own */
    CHECK(legacyIs("2026.11.41", NULL));
    CHECK(legacyIs("", NULL));
    {
        char small[11] = "x"; /* "2026.12.100" needs 12 bytes */
        CHECK(releaseLegacyVersion("2026.12.01.0", small, sizeof small) == 0 && small[0] == '\0');
        CHECK(releaseLegacyVersion("2026.12.01.0", small, 0) == 0);
    }

    /* Release files. */
    CHECK(parses("version=2026.11.26\nkind=tarball\n", "2026.11.26", RELEASE_TARBALL));
    CHECK(parses("kind=setup\r\nversion=2026.11.3\r\n", "2026.11.3", RELEASE_SETUP));
    CHECK(parses("# a comment\n\n  version = 2026.12.01.0 \n\tkind=deb\nchannel=stable\n", "2026.12.01.0", RELEASE_DEB));
    CHECK(parses("version=2026.11.26\nkind=zip", "2026.11.26", RELEASE_ZIP)); /* no last newline */
    CHECK(parses("version=2026.11.26\nkind=arch\n", "2026.11.26", RELEASE_ARCH));
    CHECK(parses("version=2026.11.26\nkind=gentoo\n", "2026.11.26", RELEASE_GENTOO));
    CHECK(parses("version=2026.11.26\nkind=freebsd\n", "2026.11.26", RELEASE_FREEBSD));
    CHECK(parses("version=2026.11.25\nversion=2026.11.26\nkind=zip\n", "2026.11.26", RELEASE_ZIP)); /* the last one */
    /* A day release's tarball and zip: release= is the version, version= its legacy form. */
    CHECK(parses("version=2026.12.100\nrelease=2026.12.01.0\nkind=tarball\n", "2026.12.01.0", RELEASE_TARBALL));
    CHECK(parses("kind=zip\nrelease=2026.12.31.99\nversion=2026.12.3199\n", "2026.12.31.99", RELEASE_ZIP));
    CHECK(parses("version=2026.11.40\nrelease=2026.11.40\nkind=tarball\n", "2026.11.40", RELEASE_TARBALL));
    CHECK(parses("version=2026.12.101\nrelease=2026.12.01.0\nkind=tarball\n", NULL, RELEASE_DEV));
    CHECK(parses("version=2026.12.01.0\nrelease=2026.12.01.0\nkind=tarball\n", NULL, RELEASE_DEV));
    CHECK(parses("release=2026.12.01.0\nkind=tarball\n", NULL, RELEASE_DEV));
    CHECK(parses("version=2026.12.100\nrelease=2026.12.1.0\nkind=tarball\n", NULL, RELEASE_DEV));
    CHECK(parses("version=2026.12.100\nrelease=\nkind=tarball\n", NULL, RELEASE_DEV));
    CHECK(parses("version=2026.12.100\nkind=tarball\n", NULL, RELEASE_DEV)); /* the legacy form alone */
    CHECK(parses("version=2026.11.26\n", NULL, RELEASE_DEV));
    CHECK(parses("kind=tarball\n", NULL, RELEASE_DEV));
    CHECK(parses("version=2026.11.26\nkind=dev\n", NULL, RELEASE_DEV));
    CHECK(parses("version=2026.11.26\nkind=flatpak\n", NULL, RELEASE_DEV));
    CHECK(parses("version=2026.11.26\nkind=Tarball\n", NULL, RELEASE_DEV));
    CHECK(parses("version=v2026.11.26\nkind=tarball\n", NULL, RELEASE_DEV));
    CHECK(parses("version=2026.11.26.changes\nkind=tarball\n", NULL, RELEASE_DEV));
    CHECK(parses("#version=2026.11.26\nkind=tarball\n", NULL, RELEASE_DEV));
    CHECK(parses("", NULL, RELEASE_DEV));
    CHECK(parses(NULL, NULL, RELEASE_DEV));
    {
        char small[6] = "x";
        ReleaseKind k = RELEASE_ZIP;
        CHECK(releaseParse("version=2026.11.26\nkind=zip\n", small, sizeof small, &k) == 0);
        CHECK(small[0] == '\0' && k == RELEASE_DEV);
    }

    /* The setup's request for the setup screen at the next start (setup=): the last one, any release or none. */
    {
        char s[32] = "x";
        releaseParseSetupRequest("version=2026.12.07.0\nkind=setup\nsetup=20261207172101\n", s, sizeof s);
        CHECK(strcmp(s, "20261207172101") == 0);
        releaseParseSetupRequest("setup = a \r\nsetup=b\r\n", s, sizeof s);
        CHECK(strcmp(s, "b") == 0);
        releaseParseSetupRequest("version=2026.12.07.0\nkind=setup\n", s, sizeof s);
        CHECK(s[0] == '\0');
        releaseParseSetupRequest("#setup=1\nsetup=\n", s, sizeof s);
        CHECK(s[0] == '\0');
        releaseParseSetupRequest(NULL, s, sizeof s);
        CHECK(s[0] == '\0');
        char small[4] = "x";
        releaseParseSetupRequest("setup=1234\n", small, sizeof small); /* too long for out: none */
        CHECK(small[0] == '\0');
        releaseParseSetupRequest("setup=123\n", small, sizeof small);
        CHECK(strcmp(small, "123") == 0);
    }

    /* Kinds. */
    CHECK(strcmp(releaseKindName(RELEASE_DEV), "dev") == 0);
    CHECK(strcmp(releaseKindName(RELEASE_ANDROID), "android") == 0);
    CHECK(strcmp(releaseKindName(RELEASE_GENTOO), "gentoo") == 0);
    CHECK(strcmp(releaseKindName(RELEASE_FREEBSD), "freebsd") == 0);
    CHECK(strcmp(releaseKindName((ReleaseKind)RELEASE_KINDS), "dev") == 0);
    CHECK(releaseUpdatesItself(RELEASE_TARBALL) && releaseUpdatesItself(RELEASE_ZIP));
    CHECK(releaseUpdatesItself(RELEASE_SETUP) && releaseUpdatesItself(RELEASE_ANDROID));
    CHECK(!releaseUpdatesItself(RELEASE_DEB) && !releaseUpdatesItself(RELEASE_ARCH));
    CHECK(!releaseUpdatesItself(RELEASE_GENTOO) && !releaseUpdatesItself(RELEASE_DEV));
    CHECK(!releaseUpdatesItself(RELEASE_FREEBSD));

    /* This process's release: the file XG_RELEASE_FILE names (the working folder is the test's own). */
    const char* path = "releasetest-release.txt";
    const char* text = "# xenogears-pc\nversion=2026.11.26\nkind=tarball\nsetup=20261207172101\n";
    SDL_IOStream* io = SDL_IOFromFile(path, "wb");
    CHECK(io != NULL && SDL_WriteIO(io, text, strlen(text)) == strlen(text));
    if (io != NULL) SDL_CloseIO(io);
    setVar("XG_RELEASE_FILE", path);
    setVar("XG_APP_VERSION", NULL);
    CHECK(strcmp(releaseVersion(), "2026.11.26") == 0);
    CHECK(releaseKind() == RELEASE_TARBALL);
    CHECK(strcmp(releaseFilePath(), path) == 0);
    CHECK(strcmp(releaseSetupRequest(), "20261207172101") == 0);
    CHECK(strcmp(stateAppVersion(), "2026.11.26") == 0);
    releaseLog();
    /* A file that names no release still carries the request. */
    const char* bare = "setup=20261207172102\n";
    io = SDL_IOFromFile(path, "wb");
    CHECK(io != NULL && SDL_WriteIO(io, bare, strlen(bare)) == strlen(bare));
    if (io != NULL) SDL_CloseIO(io);
    releaseForget();
    CHECK(releaseKind() == RELEASE_DEV && strcmp(releaseSetupRequest(), "20261207172102") == 0);
    remove(path);

    if (failures) {
        printf("releasetest: %d failure(s)\n", failures);
        return 1;
    }
    printf("releasetest: ok\n");
    return 0;
}
