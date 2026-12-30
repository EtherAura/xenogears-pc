#ifndef PORT_UPDATE_CHECK_H
#define PORT_UPDATE_CHECK_H

/* The update check (xg-4oq.14.3), in a build made with XG_UPDATER: at most once
 * a day, when the player chose it, the latest release's signed manifest
 * (update_manifest.h) is fetched in the background and checked; a newer
 * version shows as a corner note and in F1 > System > Engine and updates
 * (ui/updates.cpp), with its release page and "skip this version". Nothing about the player is
 * sent: two GETs of public files, with no version in them.
 *
 * The question (ui.h uiAskUpdates): asked once, before the game starts (right
 * after the disc setup's Start on a first run), while update_check is ask.
 *
 * settings.ini:
 *   update_check      ask (default): the question at the next start; on: once
 *                     a day; off: never (no request at all)
 *   update_last       when the last check started, in seconds since 1970 (UTC):
 *                     the next is due a day later (or at once if the clock went
 *                     back)
 *   update_available  a newer version a verified manifest named, shown until
 *                     this copy is that version or newer; update_page its
 *                     release page
 *   update_skip       a version the player skipped: no note and no notice for it
 *   update_manifest_date  the newest date= of a trusted manifest read (seconds
 *                     since 1970): one dated before it is refused, a replay
 *                     (update_manifest.h)
 * XG_UPDATE_URL=https://.../  where the two files are fetched from (a folder,
 *                     its trailing / added) instead of the latest release's;
 *                     no backup address then
 * XG_UPDATE_SHOW=<version>  the notice as if a check had found that version
 *                     (the menu's screenshots); it makes no request
 * XG_UPDATE_ASK=1    the question even where it is never asked (a development
 *                     build, a headless run: its screenshots); the answer is kept
 *
 * The backup address (xg-wkzu.1): when the latest release's folder has no
 * answer (a failed request, or no manifest there: GitHub unreachable, or the
 * repository gone), the same two files are asked of UPDATE_FALLBACK_URL, the
 * project's own site, before the check gives up. Only a release made before
 * such a day can know where to look, so every release carries it; the site
 * serves nothing there until it is needed. The signature is what is trusted,
 * not the host: a manifest from either must verify with a key this build
 * trusts, and its download= names where its files are.
 *
 * Never in a development build (release.h: RELEASE_DEV), a headless run
 * (XG_HEADLESS) or a netplay session. Network errors are written to the log
 * (stderr, "update: ...") and kept from the game: the menu's status line says
 * what happened, nothing pops up.
 *
 * The fetchers (update_fetch.c) are the system's (system/http.h): WinHTTP on
 * Windows, Java's HttpURLConnection on Android (XgHttp.java), libcurl loaded
 * at run time elsewhere (libcurl.so.4; libcurl.4.dylib on macOS):
 * without it no check can run, and the menu says so. https only, GitHub's
 * redirect to its download host followed. */

#include <stddef.h>
#include <stdint.h>

#include "update/update_manifest.h"

#ifdef __cplusplus
extern "C" {
#endif

#define UPDATE_DEFAULT_URL "https://github.com/EtherAura/xenogears-pc/releases/latest/download/"
#define UPDATE_FALLBACK_URL "https://exodus.agartha.digital/update/"
#define UPDATE_DAY (24 * 60 * 60)

typedef enum { UPDATE_ASK, UPDATE_ON, UPDATE_OFF } UpdateSetting;

typedef enum {
    UPDATE_UNCHECKED,   /* no check this run */
    UPDATE_NEWER,       /* a newer version, from a verified manifest */
    UPDATE_LATEST,      /* this copy is the latest release, or newer */
    UPDATE_SKIPPED,     /* a newer version the player skipped */
    UPDATE_NOT_OFFERED, /* the manifest's switch is off: nothing offered yet */
    UPDATE_NO_MANIFEST, /* the latest release carries no manifest (HTTP 404) */
    UPDATE_UNTRUSTED,   /* the signature does not verify with a key this build trusts */
    UPDATE_BAD_MANIFEST,/* not a manifest this build reads */
    UPDATE_FAILED,      /* no connection, a timeout, an HTTP error */
    UPDATE_NO_FETCHER,  /* nothing to fetch with (no libcurl) */
    UPDATE_REFUSED,     /* a trusted manifest this copy does not take: dated before one it has read (a
                           replay), or its min= above this copy's version */
    UPDATE_OUTCOMES
} UpdateOutcome;

typedef struct {
    /* The last check: this run's, or none. */
    UpdateOutcome outcome;
    int running;         /* a check is under way */
    int forced;          /* started by the menu's Check now */
    long long checkedAt; /* when the last check started (seconds since 1970; update_last), 0: never */
    char version[16];    /* the latest release's version, when its manifest was read ("" otherwise) */
    char page[256];      /* its release page */
    long long date;      /* its date= (0: none, or no manifest read): what update_manifest_date keeps */
    char why[256];       /* what happened, for the log and the menu */
    /* A newer version known: this run's check found it, or an earlier one did
     * (update_available); a skipped one is not. A check that fails keeps it. */
    char available[16];
    char availablePage[256];
} UpdateStatus;

/* A GET of url (https) into buf, at most max bytes: the size read, or -1 with
 * the reason in why (-2: HTTP 404, the file is not there). */
typedef long (*UpdateFetch)(const char* url, char* buf, size_t max, char* why, size_t whySize);

/* A download's progress: done of total bytes; 0 cancels it. */
typedef int (*UpdateProgress)(void* user, uint64_t done, uint64_t total);

/* A GET of url (https) into the file path (made or replaced), which must come
 * to exactly size bytes (more stops it at once), progress after each piece: 1,
 * or 0 with the reason in why ("cancelled" when progress said so). */
typedef int (*UpdateDownload)(const char* url, const char* path, uint64_t size, UpdateProgress progress, void* user,
                              char* why, size_t whySize);

/* The choice is part of setup even in builds without the network code.
 * Keep the preference independent of the fetcher and the install path. */
#include "system/settings.h"

static inline UpdateSetting updateSetting(void) {
    int on = settingsBool("update_check", -1);
    return on == 1 ? UPDATE_ON : on == 0 ? UPDATE_OFF : UPDATE_ASK;
}

static inline void updateSetSetting(UpdateSetting s) {
    static const char* const WORDS[] = {"ask", "on", "off"};
    settingsDescribe("update_check", "update_check: on checks for a new version of the port once a day (two small "
                                     "files from GitHub, or from the project's site when GitHub has no answer; "
                                     "nothing about you sent), off never, ask (default) asks before the game starts");
    settingsSet("update_check", WORDS[s]);
    settingsSave();
}

/* What a manifest and its signature mean to a copy of version current, with
 * the version skip skipped (NULL: none), that has read a trusted manifest
 * dated seen (update_manifest_date; 0: none): keys are the ones trusted (NULL:
 * the build's own, update_manifest.c; the tests give theirs). Fills st's
 * outcome, version, page, date and why. A manifest dated before seen, or whose
 * min= is above current, is REFUSED. */
UpdateOutcome updateJudge(const char* text, size_t n, const char* sig, size_t sigSize, const uint8_t (*keys)[32],
                          int keyCount, const char* current, const char* skip, long long seen, UpdateStatus* st);

/* One whole check, blocking: both files fetched from base (a URL ending in
 * '/'), then judged (no manifest read before: seen 0); a signature that does
 * not match is fetched once more with its manifest (a release published
 * between the two GETs). */
UpdateOutcome updateCheckWith(UpdateFetch fetch, const char* base, const uint8_t (*keys)[32], int keyCount,
                              const char* current, const char* skip, UpdateStatus* st);
/* The same with seen, keeping the manifest in out when one was trusted and
 * read (NEWER, LATEST, SKIPPED, NOT_OFFERED, REFUSED): what an install
 * downloads (update_install.c). */
UpdateOutcome updateCheckManifest(UpdateFetch fetch, const char* base, const uint8_t (*keys)[32], int keyCount,
                                  const char* current, const char* skip, long long seen, UpdateStatus* st,
                                  UpdateManifest* out);
/* updateCheckManifest from base, then, when base had no answer (FAILED or
 * NO_MANIFEST) and fallback is not NULL, from fallback: its outcome when it
 * answered (the why says it came from the backup address), else base's
 * outcome with both reasons. */
UpdateOutcome updateCheckFrom(UpdateFetch fetch, const char* base, const char* fallback, const uint8_t (*keys)[32],
                              int keyCount, const char* current, const char* skip, long long seen, UpdateStatus* st,
                              UpdateManifest* out);

/* The newest date= of a trusted manifest this copy has read (update_manifest_date; 0: none), and that
 * kept when date is newer (the settings written). The game's thread only (the settings). */
long long updateSeenDate(void);
void updateSawDate(long long date);

/* A launcher that updates this copy itself started the game: RECOMPLAUNCHER=1, set by the one that reads the
 * recomplauncher.json of the portable downloads (packaging/launcher_setup.py). The game then never looks for,
 * asks about or installs an update: two updaters would undo each other's files. */
int updateByLauncher(void);
/* Why no check may run in this process, or NULL: a development build, a copy
 * its launcher updates, a headless run, a netplay session (the setting is not
 * looked at). */
const char* updateBlocked(void);
/* The daily check is due at now (seconds since 1970): on, not blocked, and a
 * day since update_last. */
int updateDue(long long now);
/* The question is to be asked now: ask, not blocked. */
int updateShouldAsk(void);

/* The check in the background: when due (force 0), or now (force 1: the
 * menu's Check now, still only while on and not blocked). 1 when it started. */
int updateStart(int force);
/* The status now: a check that finished meanwhile is taken in first (the
 * settings written, the log line, the note when it found a version). */
const UpdateStatus* updateStatus(void);
/* The game's vblank (gpu/libgpu.c): a finished check taken in, and the daily
 * check started in a long session. */
void updateVBlank(void);
/* Skip the version a check found: no note and no notice for it. */
void updateSkip(const char* version);
/* The release page of the version that runs, "" for a development build. */
const char* updateOwnPage(void);

/* This platform's fetcher, or NULL (no libcurl); name: what it is, for the
 * log and the menu ("WinHTTP", "libcurl/8.11.1 ..."), or why there is none. */
UpdateFetch updatePlatformFetch(const char** name);
/* This platform's download (update_fetch.c), or NULL where there is no fetcher. */
UpdateDownload updatePlatformDownload(void);

/* The process is ending (system/quit.c, before SDL_Quit): a check under way
 * is stopped and waited for where its fetcher can stop (libcurl, within a
 * second: exit() would run its TLS library's exit handlers under it), else
 * left to the process's end. An install under way the same (update_install.h
 * updateInstallShutdown), but one that hashes or inflates its download does
 * that to the end first. updateFetchAbort: the fetch under way gives up soon
 * (1), or cannot be stopped (0). */
void updateShutdown(void);
int updateFetchAbort(void);

/* The base URL in use (XG_UPDATE_URL or the latest release's). */
const char* updateBaseUrl(void);
/* The backup address asked when the base has no answer: UPDATE_FALLBACK_URL
 * while the base is the latest release's, NULL under XG_UPDATE_URL. */
const char* updateFallbackUrl(void);

/* For the tests: the process's state as at its start (no check, nothing taken
 * in), and the fetcher and keys updateStart's check uses instead of the
 * platform's and the build's (NULL: theirs again). */
void updateReset(void);
void updateTestWith(UpdateFetch fetch, const uint8_t (*keys)[32], int keyCount);

#ifdef __cplusplus
}
#endif

#endif /* PORT_UPDATE_CHECK_H */
