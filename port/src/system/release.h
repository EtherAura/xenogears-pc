#ifndef PORT_SYSTEM_RELEASE_H
#define PORT_SYSTEM_RELEASE_H

/* Which release this copy of the port is, and how it was installed: what the
 * in-app updater may do with it (xg-4oq.14).
 *
 * The executables do not carry it: the Linux tarball holds the .deb's own
 * executable, and a release rebuilt from its sources must give the same bytes
 * whatever it is packaged as. Each package writes a small file instead,
 * release.txt, beside what it installs:
 *
 *   Linux and the BSDs  <prefix>/share/xenogears-pc/release.txt (bin/.. of the executable)
 *   FreeBSD package     an executable per region in libexec/xenogears-pc/<region>/, so the
 *                       one file of both is libexec/xenogears-pc/share/xenogears-pc/release.txt
 *                       (packaging/freebsd_release.py)
 *   Windows             release.txt beside xenogears.exe
 *   Android             none: the app's versionName (XG_APP_VERSION, from the loader)
 *
 *   version=2026.11.26
 *   kind=tarball
 *
 * Lines are key=value; # starts a comment; other keys are left for later
 * versions. A copy without the file, or with one that names no release (the
 * version is not the release tag's, or the kind is unknown), is a
 * development build: it is never offered an update. XG_RELEASE_FILE names
 * another file to read (tests), or "none".
 *
 * The version is YYYY.MM.N for the releases through November 2026's counter
 * 40, then YYYY.MM.DD.R (R that day's release, 0 through 99);
 * packaging/release_version.py defines both. The releases before the day form
 * read version= as YYYY.MM.N only, and the Linux tarball and the Windows zip
 * of a later release must still name a version they read, for them to install
 * it (update_install.c checks the unpacked release.txt names the manifest's
 * version). So the release.txt of those two, like the update manifest, says
 *
 *   version=<the legacy form: YYYY.MM.N, N = DD * 100 + R>
 *   release=<YYYY.MM.DD.R>
 *   kind=tarball
 *
 * and release=, when given, is the version, with version= its legacy form
 * (releaseLegacyVersion) or the file names no release.
 *
 * The Steam Deck's archive (packaging/steamdeck_release.py: the Linux
 * tarball's files, and SDL3 and dav1d in lib/) is a tarball too, and says
 * which one, so that its updater takes the next Steam Deck archive and not the
 * other tarball, which does not start there:
 *
 *   platform=steamdeck-x86_64
 *
 * It is the platform the update manifest lists the archive under. The updaters
 * of the releases before it refuse a whole manifest that names a kind they do
 * not know, so the archive has no kind of its own.
 *
 * The Windows setup adds setup=<the time it ran> when the player ticked its
 * "Setup screen at the next start": the game then opens its setup screen once
 * (main.c, settings.ini setup_request_seen). Every setup writes the file anew,
 * so the request lasts until the next one, and an update (a silent setup)
 * never makes it. */

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    RELEASE_DEV,     /* a development build, or a copy without its release file */
    RELEASE_TARBALL, /* the Linux tarball, unpacked anywhere: replaces its own files */
    RELEASE_ZIP,     /* the Windows .zip: replaces its own files */
    RELEASE_SETUP,   /* the Windows installer: runs the next one */
    RELEASE_ANDROID, /* the APK: hands the next APK to Android's installer */
    RELEASE_DEB,     /* the Ubuntu package: apt updates it */
    RELEASE_ARCH,    /* the PKGBUILD's package: the player's AUR helper or makepkg updates it */
    RELEASE_GENTOO,  /* the ebuild's package: emerge updates it */
    RELEASE_FREEBSD, /* the FreeBSD package: pkg installs the next release's package */
    RELEASE_KINDS
} ReleaseKind;

/* The release's version ("2026.11.26"), or "" for a development build. */
const char* releaseVersion(void);
ReleaseKind releaseKind(void);
/* The release file's platform= ("steamdeck-x86_64"), or "" for none: the build's own (updatePlatform). */
const char* releasePlatform(void);
/* The file read (or looked for), for messages; "" on Android. */
const char* releaseFilePath(void);
/* The setup's request to open the setup screen at the next start: its setup= (at most 31 characters), or "" for
 * none. Read from the release file whether or not it names a release. */
const char* releaseSetupRequest(void);
/* A release file's setup=, the last one (at most size - 1 characters, else none); "" when it has none. */
void releaseParseSetupRequest(const char* text, char* out, size_t size);
/* A release file's platform=, the last one: lower-case letters, digits, _ and - (at most size - 1); else "". */
void releaseParsePlatform(const char* text, char* out, size_t size);
/* The word release.txt spells it with ("tarball"; "dev" for a development build). The menu has the
 * titles for people (port/src/ui/sections.cpp, translated). */
const char* releaseKindName(ReleaseKind kind);
/* 1 when a release of this kind installs the next one itself; 0 when a package manager does, or never. */
int releaseUpdatesItself(ReleaseKind kind);
/* Writes one line to stderr: the release and the file it came from. */
void releaseLog(void);
/* For the tests: the release file read again at the next call (XG_RELEASE_FILE changed). */
void releaseForget(void);

/* 1 when v is a release version, as the release tags spell it (no v): YYYY.MM.N through November 2026's
 * counter 40 (month 01-12, N a whole number from 0 without leading zeros), or YYYY.MM.DD.R from 1 December
 * 2026 (a real day, R that day's release, 0 through 99, no leading zero); at most 15 characters. */
int releaseVersionValid(const char* v);
/* The form of release version v that the releases before the day form read: v itself for YYYY.MM.N,
 * YYYY.MM.N with N = DD * 100 + R for YYYY.MM.DD.R (it sorts after every earlier release for them too).
 * 1 with it in out (size bytes); 0, with "", when v is no release version or out is too small. */
int releaseLegacyVersion(const char* v, char* out, size_t size);
/* A release file's text: 1 with *version (at most size - 1 characters) and *kind when it names a release;
 * 0, with "" and RELEASE_DEV, when it does not. */
int releaseParse(const char* text, char* version, size_t size, ReleaseKind* kind);

#ifdef __cplusplus
}
#endif
#endif
