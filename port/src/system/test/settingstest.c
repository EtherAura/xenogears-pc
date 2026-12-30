/* A described key's comment (settingsDescribe) across settingsUnset and settingsSet (xg-qxfak): the file keeps one
 * copy of it, and a comment of the user's own stays where it is. The settings files are disposable runner fixtures.
 *
 *   settingstest DIR check   set/save, unset/save, set/save in one run, with a user's own comment in the file;
 *                            then the cases below, each a run of its own (a child process) in its own subfolder of DIR
 *   settingstest DIR write   describe and set a key, save (the first run)
 *   settingstest DIR read    unset it, save, set it again, save (a later run), one copy of the comment
 *
 * A settings.ini that is there but cannot be read is never replaced, by a save or at exit:
 *   no-permission   it may not be opened (mode 000; not on Windows, skipped as root, who may open it)
 *   read-error      it opens and its first read fails (a link to /proc/self/mem; Linux only)
 *   utf16-le        a key and a comment in UTF-16 with its little-endian byte order mark
 *   utf16-be        the same in big-endian order
 *   nul-comment     only the key before a comment with a NUL is read
 *   nul-value       a NUL at the end of the last value, without a newline, rules out the whole line
 *   no-file         nothing is there: a first run, written by the save and at exit
 * A UTF-8 byte order mark in front of the first line is not part of it, and a save writes it back (the whole file is
 * compared):
 *   mark-key        the mark, then a key: it is found and changed in place, with no second copy
 *   mark-comment    the mark, then a comment with an '=' and capitals: it stays as it was when another key changes
 *   no-mark         mark-key's file without the mark: none is added
 * A path is used whole, however long, for reading and for a save; another file, whose name is the start of it, stays as
 * it was (not on Windows and macOS, which don't open such long names):
 *   long-file       XG_SETTINGS is 1032 bytes long; the other file is its first 1023 bytes
 *   long-folder     XG_DATA_DIR is 1150 bytes long; the other file is the first 1099 bytes of the .tmp name in it
 * A save under umask 0022 keeps a file private (not on Windows):
 *   private-file    a regular settings.ini stays 0600
 *   private-link    a relative link into another folder and its target's 0600 mode survive a failed save and its retry
 * A first save through two links (not on Windows):
 *   link-chain      an absolute link and a relative one fail in a loop or with a missing folder, then make the file
 * A save that fails returns 0, leaves what is at the path and no .tmp, and the next save writes the change:
 *   close-fails     two short lines and a file size limit of 16 bytes: only closing the .tmp fails (not on Windows)
 *   write-fails     about 20 KB and a limit of 4096 bytes: a write fails before the close (not on Windows)
 *   rename-fails    a directory took the file's place after it was read
 * A file that is not this run's to write any more stays as it is, by a save (which returns 0) and at exit:
 *   abandoned       a key set, then settingsAbandon
 *   restored        a key set, then settingsReplaced, which is about the save folder's own settings.ini
 * Folder choices across restarts:
 *   folders         a chosen path must come back whole and cannot add a second volume line
 * Two windows sharing one file (each case runs in a fresh parent process in its own folder):
 *   two-windows     a child changes volume, then the parent saves latency and a fresh child reads both
 *   other-keys      keep an addition and a removal, with their comments, and honour the parent's own unset
 *   same-key        the later save wins, including a re-pick of a value kept only in memory
 *   retry           a failed write after the child's save, then both changes on retry
 *   bad-reread      a NUL and (where possible) denied read access, then the save at exit retries
 *   presets         a child's deletion, a failed deletion in the parent, then an unrelated save and an append
 *   lists           keep a repaired preset list and save the name and paths of a text image pair together
 * The modes of their child processes:
 *   settingstest DIR unreadable   saves fail, a set key holds in memory, settingsPath names the file
 *   settingstest DIR partial      the same, with fixture_first=1 read before the bad line
 *   settingstest DIR missing      a save writes the file, and a key set after it is left for the save at exit
 *   settingstest DIR set-first    fixture_first is 1 in the file; set it to 5 and save
 *   settingstest DIR set-second   fixture_second is 2 in the file; set it to 5 and save
 *   settingstest FILE by-file     XG_SETTINGS is FILE: settingsPath names it, fixture_long is 1 in it; set it to 3 and
 *                                 save
 *   settingstest DIR by-folder    the same for DIR's settings.ini, with XG_DATA_DIR as DIR and no XG_SETTINGS
 *   settingstest DIR limit-16     fixture_first is 1 in the file; set it to 5, save with a limit of 16 bytes, then
 *                                 without it
 *   settingstest DIR limit-4096   the same with a limit of 4096 bytes
 *   settingstest DIR linked       the 16-byte limit and retry through a link to synced/settings.ini
 *   settingstest DIR blocked      set a key and try to save through a loop or into a missing folder
 *   settingstest DIR replaced     the same with no limit, and a directory in the file's place for the first save
 *   settingstest DIR abandoned    fixture_first is 1 in the file; set it to 5, call settingsAbandon and save
 *   settingstest DIR restored     the same with settingsReplaced, and the file found as by-folder finds it
 *   settingstest DIR folders      refuse paths the reader would split or trim, then save a different key
 *   settingstest DIR read-folders check both old folders and the edit, then save a reset and a name with a tab
 *   settingstest DIR read-tab     check the reset and the exact folder name
 *   settingstest DIR two-windows  load both audio keys, run set-volume, save latency and run read-audio
 *   settingstest DIR set-volume   change volume from 75 to 42 and save
 *   settingstest DIR read-audio   read the saved volume and latency in a new process
 *   settingstest DIR other-keys   unset a key, run change-keys and save
 *   settingstest DIR change-keys  add, remove and change a key
 *   settingstest DIR same-key     change volume on both sides of a set-volume
 *   settingstest DIR retry        block the write lock after set-volume, then retry
 *   settingstest DIR bad-reread   try to save over a NUL, then leave a readable file for exit
 *   settingstest DIR presets      run delete-first, check rollback and both windows' lists
 *   settingstest DIR delete-first delete and save the selected preset
 *   settingstest DIR lists        change one path after a hand edit replaced both lists */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>
#ifndef _WIN32
#include <signal.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "system/settings.h"

static int checks, failures;
#define CHECK_DETAIL SDL_GetError()
#include "test/check.h"

static const char docKey[] = "fixture_doc";
static const char docComment[] = "fixture_doc: a described fixture key";
static const char docLine[] = "# fixture_doc: a described fixture key";
static const char userKey[] = "fixture_user";
static const char userComment[] = "fixture_user: a described fixture key";
static const char userLine[] = "# fixture_user: a described fixture key";
static const char ownLine[] = "# my own note about fixture_user";
static const char deadzoneKey[] = "pad_stick_deadzone";
static const char seeded[] = "# my own note about fixture_user\nfixture_user=1\npad_stick_deadzone=50\n";

/* How many lines of the file are exactly `line` (-1: no file); with a key, lines starting "key=". */
static int countLines(const char* path, const char* line, int isKey) {
    size_t bytes;
    char* text = SDL_LoadFile(path, &bytes);
    if (text == NULL) {
        return -1;
    }
    int count = 0;
    size_t want = strlen(line);
    for (char* at = text; *at != '\0';) {
        char* end = strchr(at, '\n');
        size_t n = end != NULL ? (size_t)(end - at) : strlen(at);
        size_t len = n > 0 && at[n - 1] == '\r' ? n - 1 : n;
        if (isKey ? len > want && memcmp(at, line, want) == 0 && at[want] == '='
                  : len == want && memcmp(at, line, want) == 0) {
            count++;
        }
        at += n + (end != NULL);
    }
    SDL_free(text);
    return count;
}

static void describe(void) {
    settingsDescribe(docKey, docComment);
    settingsDescribe(userKey, userComment);
}

static void joinKey(void* text, const char* key, const char* value) {
    size_t used = strlen((char*)text);
    SDL_snprintf((char*)text + used, 256 - used, "%s=%s;", key, value);
}

static int checkOneRun(const char* path) {
    CHECK(SDL_SaveFile(path, seeded, sizeof(seeded) - 1));
    describe();

    settingsSet(docKey, "1");
    CHECK(settingsSave());
    CHECK(countLines(path, docLine, 0) == 1);
    CHECK(countLines(path, docKey, 1) == 1);

    settingsUnset(docKey);
    CHECK(settingsSave());
    CHECK(countLines(path, docLine, 0) == 0); /* the described comment went with its key */
    CHECK(countLines(path, docKey, 1) == 0);

    settingsSet(docKey, "2");
    CHECK(settingsSave());
    CHECK(countLines(path, docLine, 0) == 1);
    CHECK(countLines(path, docKey, 1) == 1);

    /* A comment above the key that is not its described one is the user's: it stays. */
    settingsUnset(userKey);
    CHECK(settingsSave());
    CHECK(countLines(path, ownLine, 0) == 1);
    CHECK(countLines(path, userKey, 1) == 0);
    CHECK(countLines(path, userLine, 0) == 0);

    settingsSet(userKey, "3");
    CHECK(settingsSave());
    CHECK(countLines(path, ownLine, 0) == 1);
    CHECK(countLines(path, userLine, 0) == 1);
    CHECK(countLines(path, userKey, 1) == 1);
    CHECK(countLines(path, docLine, 0) == 1);

    /* settingsEach gives what the file has, not an override. */
    char keys[256] = "";
    settingsEach(joinKey, keys);
    CHECK(strcmp(keys, "pad_stick_deadzone=50;fixture_doc=2;fixture_user=3;") == 0);

    /* Saving the stored value should clear the active environment override. */
    CHECK(settingsInt(deadzoneKey, 0) == 75);
    const char* override = settingsOverride(deadzoneKey);
    CHECK(override != NULL && strcmp(override, "75") == 0);
    settingsSetInt(deadzoneKey, 50);
    CHECK(settingsInt(deadzoneKey, 0) == 50);
    CHECK(settingsOverride(deadzoneKey) == NULL);
    CHECK(settingsSave());
    CHECK(countLines(path, deadzoneKey, 1) == 1);
    CHECK(countLines(path, "pad_stick_deadzone=50", 0) == 1);
    return 0;
}

static int checkWrite(const char* path) {
    describe();
    settingsSet(docKey, "1");
    CHECK(settingsSave());
    CHECK(countLines(path, docLine, 0) == 1);
    return 0;
}

static int checkRead(const char* path) {
    describe();
    CHECK(countLines(path, docLine, 0) == 1);
    const char* value = settingsGet(docKey);
    CHECK(value != NULL && strcmp(value, "1") == 0);
    settingsUnset(docKey);
    CHECK(settingsSave());
    CHECK(countLines(path, docLine, 0) == 0);
    settingsSet(docKey, "2");
    CHECK(settingsSave());
    CHECK(countLines(path, docLine, 0) == 1);
    CHECK(countLines(path, docKey, 1) == 1);
    return 0;
}

/* ---- a file that cannot be read ------------------------------------------------------------------- */

/* Only whole lines before the error count. The parent looks at the file after the save at exit. */
static int checkUnreadable(const char* path, const char* before) {
    EXPECT(settingsFirstRun() == 0);
    char keys[256] = "";
    settingsEach(joinKey, keys);
    EXPECT(strcmp(keys, before) == 0);
    EXPECT(settingsUnreadable() == 1);
    EXPECT(settingsSaveFailed() == 0);
    EXPECT(settingsSave() == 0); /* no key changed yet */
    EXPECT(settingsSaveFailed() == 0);
    settingsSet(docKey, "1");
    EXPECT(settingsSave() == 0);
    EXPECT(settingsSaveFailed() == 1);
    EXPECT(settingsUnreadable() == 1);
    const char* value = settingsGet(docKey);
    EXPECT(value != NULL && strcmp(value, "1") == 0);
    const char* named = settingsPath();
    EXPECT(named != NULL && strcmp(named, path) == 0);
    settingsSet(userKey, "2"); /* for the save at exit */
    return failures != 0;
}

/* The child of no-file. */
static int checkMissing(const char* path) {
    EXPECT(!SDL_GetPathInfo(path, NULL));
    EXPECT(settingsUnreadable() == 0);
    EXPECT(settingsSaveFailed() == 0);
    settingsSet(docKey, "1");
    EXPECT(settingsSave() == 1);
    EXPECT(settingsSaveFailed() == 0);
    EXPECT(countLines(path, "fixture_doc=1", 0) == 1);
    settingsSet(userKey, "2"); /* for the save at exit */
    return failures != 0;
}

typedef struct {
    char folder[1024];
    char path[1100]; /* its settings.ini */
    char tmp[1200];  /* what a save writes before it replaces settings.ini */
} Fixture;

/* The case's own folder in `scratch`, with neither file in it. */
static int makeFixture(Fixture* f, const char* scratch, const char* name) {
    CHECK(SDL_snprintf(f->folder, sizeof(f->folder), "%s/%s", scratch, name) < (int)sizeof(f->folder));
    CHECK(SDL_snprintf(f->path, sizeof(f->path), "%s/settings.ini", f->folder) < (int)sizeof(f->path));
    CHECK(SDL_snprintf(f->tmp, sizeof(f->tmp), "%s.tmp", f->path) < (int)sizeof(f->tmp));
    CHECK(SDL_CreateDirectory(f->folder));
    SDL_RemovePath(f->path);
    SDL_RemovePath(f->tmp);
    return 0;
}

/* This test in `mode` with `where` as its first argument, to the end of the process: its exit status, -1 when it did
 * not run. */
static int runChildAt(const char* executable, const char* where, const char* mode) {
    const char* args[] = {executable, where, mode, NULL};
    SDL_Process* child = SDL_CreateProcess(args, false);
    if (child == NULL) {
        return -1;
    }
    int code = -1;
    if (!SDL_WaitProcess(child, true, &code)) {
        code = -1;
    }
    SDL_DestroyProcess(child);
    return code;
}

/* The same in the fixture's folder. */
static int runChild(const char* executable, const Fixture* f, const char* mode) {
    return runChildAt(executable, f->folder, mode);
}

#ifndef _WIN32
static int caseNoPermission(const char* executable, const char* scratch) {
    if (geteuid() == 0) {
        printf("settingstest: no-permission skipped (root may open the file)\n");
        return 0;
    }
    Fixture f;
    CHECK(makeFixture(&f, scratch, "no-permission") == 0);
    CHECK(SDL_SaveFile(f.path, seeded, sizeof(seeded) - 1));
    CHECK(chmod(f.path, 0) == 0);
    int code = runChild(executable, &f, "unreadable");
    int restored = chmod(f.path, 0600) == 0;
    EXPECT(code == 0);
    EXPECT(restored);
    size_t bytes = 0;
    char* text = SDL_LoadFile(f.path, &bytes);
    EXPECT(text != NULL && bytes == sizeof(seeded) - 1 && memcmp(text, seeded, bytes) == 0);
    SDL_free(text);
    EXPECT(!SDL_GetPathInfo(f.tmp, NULL));
    return 0;
}
#endif

#ifdef __linux__
static int caseReadError(const char* executable, const char* scratch) {
    static const char memory[] = "/proc/self/mem"; /* nothing is mapped at its start: the first read fails */
    Fixture f;
    CHECK(makeFixture(&f, scratch, "read-error") == 0);
    CHECK(symlink(memory, f.path) == 0);
    EXPECT(runChild(executable, &f, "unreadable") == 0);
    char target[sizeof(memory) + 1];
    ssize_t length = readlink(f.path, target, sizeof(target));
    EXPECT(length == (ssize_t)sizeof(memory) - 1 && memcmp(target, memory, sizeof(memory) - 1) == 0);
    EXPECT(!SDL_GetPathInfo(f.tmp, NULL));
    return 0;
}
#endif

static int caseNoFile(const char* executable, const char* scratch) {
    Fixture f;
    CHECK(makeFixture(&f, scratch, "no-file") == 0);
    EXPECT(runChild(executable, &f, "missing") == 0);
    EXPECT(countLines(f.path, "fixture_doc=1", 0) == 1);
    EXPECT(countLines(f.path, "fixture_user=2", 0) == 1); /* the child's save at exit ran */
    EXPECT(!SDL_GetPathInfo(f.tmp, NULL));
    return 0;
}

/* ---- a byte order mark ---------------------------------------------------------------------------- */

#define MARK "\xEF\xBB\xBF" /* the text after it is a literal of its own: a hex digit would join the last escape */

static const char firstKey[] = "fixture_first";
static const char secondKey[] = "fixture_second";

/* The child of the three cases. */
static int checkChange(const char* key, const char* stored) {
    const char* value = settingsGet(key);
    EXPECT(value != NULL && strcmp(value, stored) == 0);
    settingsSet(key, "5");
    EXPECT(settingsSave() == 1);
    return failures != 0;
}

/* The file is `want`, byte for byte and no longer; if not, what it holds is printed. */
static int fileBytesAre(const char* path, const void* want, size_t length) {
    size_t bytes = 0;
    char* text = SDL_LoadFile(path, &bytes);
    int same = text != NULL && bytes == length && memcmp(text, want, bytes) == 0;
    if (!same) {
        fprintf(stderr, "settingstest: %s holds %d bytes: ", path, text != NULL ? (int)bytes : -1);
        for (size_t i = 0; text != NULL && i < bytes; i++) {
            unsigned char c = (unsigned char)text[i];
            if (c >= ' ' && c < 0x7F) {
                fputc(c, stderr);
            } else {
                fprintf(stderr, "\\x%02X", c);
            }
        }
        fputc('\n', stderr);
    }
    SDL_free(text);
    return same;
}

static int fileIs(const char* path, const char* want) {
    return fileBytesAre(path, want, strlen(want));
}

static int checkNul(const char* executable, const char* scratch, const char* name, const char* mode,
                    const void* data, size_t length) {
    Fixture f;
    CHECK(makeFixture(&f, scratch, name) == 0);
    CHECK(SDL_SaveFile(f.path, data, length));
    EXPECT(runChild(executable, &f, mode) == 0);
    EXPECT(fileBytesAre(f.path, data, length));
    EXPECT(!SDL_GetPathInfo(f.tmp, NULL));
    return 0;
}

static int caseUtf16LE(const char* executable, const char* scratch) {
    static const unsigned char data[] = {0xFF, 0xFE, 'k', 0, '=', 0, '1', 0, '\n', 0, '#', 0, 'x', 0, '\n', 0};
    return checkNul(executable, scratch, "utf16-le", "unreadable", data, sizeof(data));
}

static int caseUtf16BE(const char* executable, const char* scratch) {
    static const unsigned char data[] = {0xFE, 0xFF, 0, 'k', 0, '=', 0, '1', 0, '\n', 0, '#', 0, 'x', 0, '\n'};
    return checkNul(executable, scratch, "utf16-be", "unreadable", data, sizeof(data));
}

static int caseNulComment(const char* executable, const char* scratch) {
    static const char data[] = "fixture_first=1\r\n# my note\0continued\r\nfixture_second=2\r\n";
    return checkNul(executable, scratch, "nul-comment", "partial", data, sizeof(data) - 1);
}

static int caseNulValue(const char* executable, const char* scratch) {
    static const char data[] = "fixture_first=1\nfixture_second=2\0";
    return checkNul(executable, scratch, "nul-value", "partial", data, sizeof(data) - 1);
}

/* A settings.ini of `before`, changed by a child in `mode`, is `after`. */
static int checkRewrite(const char* executable, const char* scratch, const char* name, const char* mode,
                        const char* before, const char* after) {
    Fixture f;
    CHECK(makeFixture(&f, scratch, name) == 0);
    CHECK(SDL_SaveFile(f.path, before, strlen(before)));
    EXPECT(runChild(executable, &f, mode) == 0);
    EXPECT(fileIs(f.path, after));
    EXPECT(!SDL_GetPathInfo(f.tmp, NULL));
    return 0;
}

static int caseMarkKey(const char* executable, const char* scratch) {
    return checkRewrite(executable, scratch, "mark-key", "set-first",
                        MARK "fixture_first=1\nfixture_second=2\n",
                        MARK "fixture_first=5\nfixture_second=2\n");
}

static int caseMarkComment(const char* executable, const char* scratch) {
    return checkRewrite(executable, scratch, "mark-comment", "set-second",
                        MARK "# My Note: Key=Value\nfixture_second=2\n",
                        MARK "# My Note: Key=Value\nfixture_second=5\n");
}

static int caseNoMark(const char* executable, const char* scratch) {
    return checkRewrite(executable, scratch, "no-mark", "set-first",
                        "fixture_first=1\nfixture_second=2\n",
                        "fixture_first=5\nfixture_second=2\n");
}

/* ---- a long path ---------------------------------------------------------------------------------- */

static const char longKey[] = "fixture_long";

/* The child of the two cases: the file is `start` with `rest` after it. */
static int checkLong(const char* start, const char* rest) {
    const char* value = settingsGet(longKey);
    EXPECT(value != NULL && strcmp(value, "1") == 0);
    const char* named = settingsPath();
    size_t n = strlen(start);
    EXPECT(named != NULL && strncmp(named, start, n) == 0 && strcmp(named + n, rest) == 0);
    settingsSet(longKey, "3");
    EXPECT(settingsSave() == 1);
    return failures != 0;
}

/* Windows opens no name over 259 characters here, and macOS none over 1023 bytes. */
#if !defined(_WIN32) && !defined(__APPLE__)
static const char longBefore[] = "fixture_long=1\n";
static const char longAfter[] = "fixture_long=3\n";
static const char longOther[] = "fixture_long=2\n"; /* in the other file, before and after */

enum {
    CUT_PATH = 1023,      /* what a 1024-byte buffer keeps of a path */
    CUT_TMP = 1099,       /* what a 1100-byte buffer keeps of the .tmp name */
    FOLDER_LENGTH = 1150, /* long-folder's save folder, */
    PART_LENGTH = 200     /* and its last part, in which both cuts end (a file system's limit for one is 255) */
};

/* `name` in `folder` as a path of `length` bytes, filled up with './' parts and, for an odd number, one more '/'. */
static int fillPath(char* out, size_t size, const char* folder, const char* name, size_t length) {
    size_t at = strlen(folder), end = strlen(name);
    CHECK(length < size && at + 1 + end <= length);
    size_t filler = length - at - 1 - end;
    memcpy(out, folder, at);
    out[at++] = '/';
    if (filler % 2 != 0) {
        out[at++] = '/';
    }
    for (size_t i = 0; i < filler / 2; i++) {
        out[at++] = '.';
        out[at++] = '/';
    }
    memcpy(out + at, name, end + 1);
    CHECK(strlen(out) == length);
    return 0;
}

static int caseLongFile(const char* executable, const char* scratch) {
    Fixture f;
    CHECK(makeFixture(&f, scratch, "long-file") == 0);
    char other[CUT_PATH + 1], otherTmp[CUT_PATH + 16], path[CUT_PATH + 16], tmp[CUT_PATH + 32];
    CHECK(fillPath(other, sizeof(other), f.folder, "settings.ini", CUT_PATH) == 0);
    CHECK(SDL_snprintf(otherTmp, sizeof(otherTmp), "%s.tmp", other) < (int)sizeof(otherTmp));
    CHECK(SDL_snprintf(path, sizeof(path), "%s-long.ini", other) < (int)sizeof(path));
    CHECK(SDL_snprintf(tmp, sizeof(tmp), "%s.tmp", path) < (int)sizeof(tmp));
    CHECK(strlen(path) == 1032);
    SDL_RemovePath(tmp);
    CHECK(SDL_SaveFile(path, longBefore, strlen(longBefore)));
    CHECK(SDL_SaveFile(other, longOther, strlen(longOther)));
    EXPECT(runChildAt(executable, path, "by-file") == 0);
    EXPECT(fileIs(path, longAfter));
    EXPECT(fileIs(other, longOther));
    EXPECT(!SDL_GetPathInfo(tmp, NULL));
    EXPECT(!SDL_GetPathInfo(otherTmp, NULL));

    /* A single component with room for the old .tmp, but not .lock. */
    CHECK(SDL_snprintf(path, sizeof path, "%s/%0251d", f.folder, 1) < (int)sizeof path);
    CHECK(SDL_SaveFile(path, longBefore, strlen(longBefore)));
    EXPECT(runChildAt(executable, path, "by-file") == 0);
    EXPECT(fileIs(path, longAfter));
    return 0;
}

static int caseLongFolder(const char* executable, const char* scratch) {
    Fixture f;
    CHECK(makeFixture(&f, scratch, "long-folder") == 0);
    char part[PART_LENGTH + 1];
    memset(part, 'n', PART_LENGTH);
    part[PART_LENGTH] = '\0';
    char folder[FOLDER_LENGTH + 1], path[FOLDER_LENGTH + 16], tmp[FOLDER_LENGTH + 32], other[CUT_TMP + 1];
    CHECK(fillPath(folder, sizeof(folder), f.folder, part, FOLDER_LENGTH) == 0);
    CHECK(strlen(folder) >= 1110 && strlen(folder) <= 1200);
    CHECK(SDL_snprintf(path, sizeof(path), "%s/settings.ini", folder) < (int)sizeof(path));
    CHECK(SDL_snprintf(tmp, sizeof(tmp), "%s.tmp", path) < (int)sizeof(tmp));
    memcpy(other, tmp, CUT_TMP);
    other[CUT_TMP] = '\0';
    CHECK(strlen(other) == 1099);
    CHECK(strrchr(other, '/') == other + FOLDER_LENGTH - PART_LENGTH - 1); /* a file beside the folder, not in it */
    CHECK(SDL_CreateDirectory(folder));
    SDL_RemovePath(tmp);
    CHECK(SDL_SaveFile(path, longBefore, strlen(longBefore)));
    CHECK(SDL_SaveFile(other, longOther, strlen(longOther)));
    EXPECT(runChildAt(executable, folder, "by-folder") == 0);
    EXPECT(fileIs(path, longAfter));
    EXPECT(fileIs(other, longOther));
    EXPECT(!SDL_GetPathInfo(tmp, NULL));
    return 0;
}
#endif

/* ---- a save that fails ---------------------------------------------------------------------------- */

static const char noteLine[] = "# one of the many lines that make this a long file of settings\n";

enum { NOTE_LINES = 320 }; /* about 20 KB of them */

/* settings.ini before the change and after it. */
static char failBefore[64 + NOTE_LINES * sizeof(noteLine)], failAfter[sizeof(failBefore)];

static void fillText(char* out, const char* firstLine, int notes) {
    static const char lastLine[] = "fixture_second=2\n";
    size_t n = strlen(firstLine);
    memcpy(out, firstLine, n);
    out += n;
    for (int i = 0; i < notes; i++) {
        memcpy(out, noteLine, sizeof(noteLine) - 1);
        out += sizeof(noteLine) - 1;
    }
    memcpy(out, lastLine, sizeof(lastLine));
}

/* Both texts, with `notes` lines between their two keys. */
static void fillTexts(int notes) {
    fillText(failBefore, "fixture_first=1\n", notes);
    fillText(failAfter, "fixture_first=5\n", notes);
}

/* The file is read, and the key is changed in memory only. */
static int startFailing(const char* path, char* tmp, size_t size, int notes) {
    CHECK(SDL_snprintf(tmp, size, "%s.tmp", path) < (int)size);
    fillTexts(notes);
    const char* value = settingsGet(firstKey);
    CHECK(value != NULL && strcmp(value, "1") == 0);
    settingsSet(firstKey, "5");
    return 0;
}

#ifndef _WIN32
/* settingsSave while no file may grow over `bytes` bytes: its result, -1 when the limit was not set or not put back.
 * It prints nothing itself, since a message may go to a file too. */
static int saveLimited(rlim_t bytes) {
    struct rlimit old;
    if (signal(SIGXFSZ, SIG_IGN) == SIG_ERR || getrlimit(RLIMIT_FSIZE, &old) != 0) {
        return -1;
    }
    struct rlimit limit = old;
    limit.rlim_cur = bytes;
    if (setrlimit(RLIMIT_FSIZE, &limit) != 0) {
        return -1;
    }
    int saved = settingsSave();
    return setrlimit(RLIMIT_FSIZE, &old) == 0 ? saved : -1;
}

/* The child of close-fails and write-fails. */
static int checkLimited(const char* path, int notes, rlim_t bytes) {
    char tmp[1200];
    CHECK(startFailing(path, tmp, sizeof(tmp), notes) == 0);
    EXPECT(settingsSaveFailed() == 0);
    int saved = saveLimited(bytes);
    EXPECT(saved == 0);
    EXPECT(settingsSaveFailed() == 1);
    EXPECT(fileIs(path, failBefore));
    EXPECT(!SDL_GetPathInfo(tmp, NULL));
    EXPECT(settingsSave() == 1);
    EXPECT(settingsSaveFailed() == 0);
    EXPECT(fileIs(path, failAfter)); /* here, before a save at exit could write it */
    return failures != 0;
}

static int caseCloseFails(const char* executable, const char* scratch) {
    fillTexts(0);
    return checkRewrite(executable, scratch, "close-fails", "limit-16", failBefore, failAfter);
}

static int caseWriteFails(const char* executable, const char* scratch) {
    fillTexts(NOTE_LINES);
    return checkRewrite(executable, scratch, "write-fails", "limit-4096", failBefore, failAfter);
}

/* ---- a private file, also through a link ---------------------------------------------------------- */

static int seedPrivate(const Fixture* f) {
    fillTexts(0);
    CHECK(SDL_SaveFile(f->path, failBefore, strlen(failBefore)));
    CHECK(chmod(f->path, 0600) == 0);
    return 0;
}

static void expectPrivate(const Fixture* f, const char* text) {
    struct stat info;
    EXPECT(stat(f->path, &info) == 0 && (info.st_mode & 07777) == 0600);
    EXPECT(fileIs(f->path, text));
    EXPECT(!SDL_GetPathInfo(f->tmp, NULL));
}

static int runWithMask(const char* executable, const Fixture* f, const char* mode) {
    mode_t old = umask(0022);
    int code = runChild(executable, f, mode);
    umask(old);
    return code;
}

static int casePrivateFile(const char* executable, const char* scratch) {
    Fixture f;
    CHECK(makeFixture(&f, scratch, "private-file") == 0);
    CHECK(seedPrivate(&f) == 0);
    EXPECT(runWithMask(executable, &f, "set-first") == 0);
    expectPrivate(&f, failAfter);
    return 0;
}

static const char relativeTarget[] = "synced/settings.ini";

static void expectLinkText(const char* path, const char* want) {
    size_t n = strlen(want);
    char* link = SDL_malloc(n + 1);
    EXPECT(link != NULL && readlink(path, link, n + 1) == (ssize_t)n && memcmp(link, want, n) == 0);
    SDL_free(link);
}

static void expectLinked(const char* path, const char* tmp, const Fixture* target, const char* text) {
    expectLinkText(path, relativeTarget);
    EXPECT(!SDL_GetPathInfo(tmp, NULL));
    expectPrivate(target, text);
    const char* named = settingsPath();
    EXPECT(named != NULL && strcmp(named, path) == 0);
}

/* Check both folders before the retry can hide a leftover .tmp. */
static int checkLinked(const char* folder, const char* path) {
    Fixture target;
    CHECK(makeFixture(&target, folder, "synced") == 0);
    CHECK(seedPrivate(&target) == 0);
    CHECK(symlink(relativeTarget, path) == 0);
    char tmp[1200];
    CHECK(startFailing(path, tmp, sizeof(tmp), 0) == 0);
    EXPECT(saveLimited(16) == 0);
    expectLinked(path, tmp, &target, failBefore);
    EXPECT(settingsSave() == 1);
    expectLinked(path, tmp, &target, failAfter);
    EXPECT(fileIs(path, failAfter));
    return failures != 0;
}

static int casePrivateLink(const char* executable, const char* scratch) {
    Fixture f;
    CHECK(makeFixture(&f, scratch, "private-link") == 0);
    EXPECT(runWithMask(executable, &f, "linked") == 0);
    return 0;
}

static int caseLinkChain(const char* executable, const char* scratch) {
    Fixture f, next, target;
    CHECK(makeFixture(&f, scratch, "link-chain") == 0);
    char* folder = realpath(f.folder, NULL);
    CHECK(folder != NULL);
    int made = makeFixture(&next, folder, "next");
    free(folder);
    CHECK(made == 0);
    CHECK(makeFixture(&target, next.folder, "synced") == 0);
    CHECK(SDL_RemovePath(target.folder));
    CHECK(symlink(next.path, f.path) == 0);
    CHECK(symlink("settings.ini", next.path) == 0); /* back to itself */
    EXPECT(runChild(executable, &f, "blocked") == 0);
    expectLinkText(f.path, next.path);
    expectLinkText(next.path, "settings.ini");

    CHECK(unlink(next.path) == 0);
    CHECK(symlink(relativeTarget, next.path) == 0);
    EXPECT(runChild(executable, &f, "blocked") == 0);
    expectLinkText(f.path, next.path);
    expectLinkText(next.path, relativeTarget);

    CHECK(SDL_CreateDirectory(target.folder));
    EXPECT(runChild(executable, &f, "missing") == 0);
    expectLinkText(f.path, next.path);
    expectLinkText(next.path, relativeTarget);
    EXPECT(countLines(target.path, "fixture_doc=1", 0) == 1);
    EXPECT(countLines(target.path, "fixture_user=2", 0) == 1);
    EXPECT(!SDL_GetPathInfo(f.tmp, NULL));
    EXPECT(!SDL_GetPathInfo(next.tmp, NULL));
    EXPECT(!SDL_GetPathInfo(target.tmp, NULL));
    return 0;
}
#endif

/* The child of rename-fails. */
static int checkReplaced(const char* path) {
    char tmp[1200];
    CHECK(startFailing(path, tmp, sizeof(tmp), 0) == 0);
    CHECK(SDL_RemovePath(path));
    CHECK(SDL_CreateDirectory(path));
    EXPECT(settingsSaveFailed() == 0);
    EXPECT(settingsSave() == 0);
    EXPECT(settingsSaveFailed() == 1);
    SDL_PathInfo info;
    EXPECT(SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_DIRECTORY);
    EXPECT(!SDL_GetPathInfo(tmp, NULL));
    CHECK(SDL_RemovePath(path));
    EXPECT(settingsSave() == 1);
    EXPECT(settingsSaveFailed() == 0);
    EXPECT(fileIs(path, failAfter)); /* here, before a save at exit could write it */
    return failures != 0;
}

static int caseRenameFails(const char* executable, const char* scratch) {
    fillTexts(0);
    return checkRewrite(executable, scratch, "rename-fails", "replaced", failBefore, failAfter);
}

/* The child of open-fails: parent directory missing so SDL_IOFromFile(tmp, "wb") fails; creating it lets a later save clear saveFailed. */
static int checkOpenFails(const char* folder) {
    char missingDir[1100], file[1200];
    CHECK(SDL_snprintf(missingDir, sizeof(missingDir), "%s/missing", folder) < (int)sizeof(missingDir));
    CHECK(SDL_snprintf(file, sizeof(file), "%s/settings.ini", missingDir) < (int)sizeof(file));
    EXPECT(settingsUnreadable() == 0);
    EXPECT(settingsSaveFailed() == 0);
    settingsSet(firstKey, "5");
    EXPECT(settingsSave() == 0);
    EXPECT(settingsSaveFailed() == 1);
    EXPECT(settingsUnreadable() == 0);
    CHECK(SDL_CreateDirectory(missingDir));
    EXPECT(settingsSave() == 1);
    EXPECT(settingsSaveFailed() == 0);
    EXPECT(countLines(file, "fixture_first=5", 0) == 1);
    return failures != 0;
}

static int caseOpenFails(const char* executable, const char* scratch) {
    Fixture f;
    CHECK(makeFixture(&f, scratch, "open-fails") == 0);
    char missingDir[1100], file[1200];
    CHECK(SDL_snprintf(missingDir, sizeof(missingDir), "%s/missing", f.folder) < (int)sizeof(missingDir));
    CHECK(SDL_snprintf(file, sizeof(file), "%s/settings.ini", missingDir) < (int)sizeof(file));
    SDL_RemovePath(file);
    SDL_RemovePath(missingDir);
    EXPECT(runChild(executable, &f, "open-fails") == 0);
    EXPECT(countLines(file, "fixture_first=5", 0) == 1);
    return 0;
}

/* The child of none: XG_SETTINGS=none returns 0 from settingsSave without flagging saveFailed. */
static int checkNone(void) {
    EXPECT(settingsPath() == NULL);
    EXPECT(settingsUnreadable() == 0);
    EXPECT(settingsSaveFailed() == 0);
    settingsSet(firstKey, "5");
    EXPECT(settingsSave() == 0);
    EXPECT(settingsSaveFailed() == 0);
    EXPECT(settingsUnreadable() == 0);
    return failures != 0;
}

static int caseNone(const char* executable, const char* scratch) {
    Fixture f;
    CHECK(makeFixture(&f, scratch, "none") == 0);
    EXPECT(runChild(executable, &f, "none") == 0);
    EXPECT(!SDL_GetPathInfo(f.path, NULL));
    return 0;
}

/* ---- a file that is not to be written any more ---------------------------------------------------- */

/* The child of the two cases: the key is changed in memory, then `stop` says the file is not to be written. The parent
 * looks at the file after the save at exit. */
static int checkStopped(void (*stop)(void)) {
    const char* value = settingsGet(firstKey);
    CHECK(value != NULL && strcmp(value, "1") == 0);
    settingsSet(firstKey, "5");
    value = settingsGet(firstKey);
    CHECK(value != NULL && strcmp(value, "5") == 0);
    stop();
    EXPECT(settingsSave() == 0);
    EXPECT(settingsSaveFailed() == 0);
    EXPECT(settingsUnreadable() == 0);
    return failures != 0;
}

static const char stoppedText[] = "# a comment\nfixture_first=1\nfixture_second=2\n";

static int caseAbandoned(const char* executable, const char* scratch) {
    return checkRewrite(executable, scratch, "abandoned", "abandoned", stoppedText, stoppedText);
}

static int caseRestored(const char* executable, const char* scratch) {
    return checkRewrite(executable, scratch, "restored", "restored", stoppedText, stoppedText);
}

static const char tabFolder[] = "My packs/HUD\t日本語";

static int checkFolders(void) {
    static const struct {
        const char* key;
        const char* original;
    } folders[] = {{"extras_export", "Exports"}, {"ui_packs", "HUD"}};
    static const char* const bad[] = {
        "Results ", "Results\t", " Results", "\tResults", "Results\r", "Results\nvolume=7",
    };
    unsigned before = settingsRevision();
    for (size_t i = 0; i < SDL_arraysize(folders); i++) {
        const char* key = folders[i].key;
        for (size_t j = 0; j < SDL_arraysize(bad); j++) {
            EXPECT(!settingsSetPath(key, bad[j]));
            const char* value = settingsGet(key);
            EXPECT(value != NULL && strcmp(value, folders[i].original) == 0);
        }
    }
    CHECK(SDL_setenv_unsafe("XG_UI_PACKS", "Override", 1) == 0);
    EXPECT(!settingsSetPath("ui_packs", "Results\nvolume=7"));
    const char* override = settingsOverride("ui_packs");
    EXPECT(override != NULL && strcmp(override, "Override") == 0);
    EXPECT(settingsRevision() == before);
    settingsSetInt("audio_latency", 80);
    CHECK(settingsSave());
    return failures != 0;
}

static int caseFolders(const char* executable, const char* scratch) {
    static const char before[] = "extras_export=Exports\nui_packs=HUD\nvolume=75\n";
    Fixture f;
    CHECK(makeFixture(&f, scratch, "folders") == 0);
    CHECK(SDL_SaveFile(f.path, before, sizeof(before) - 1));
    EXPECT(runChild(executable, &f, "folders") == 0);
    EXPECT(countLines(f.path, "volume", 1) == 1);
    EXPECT(countLines(f.path, "volume=75", 0) == 1);
    CHECK(runChild(executable, &f, "read-folders") == 0);
    CHECK(runChild(executable, &f, "read-tab") == 0);
    return 0;
}

/* ---- two windows sharing settings.ini ------------------------------------------------------------ */

static const char audioBefore[] = "volume=75\naudio_latency=40\n";
static const char audioAfter[] = "volume=42\naudio_latency=80\n";

static int checkTwoWindows(const char* executable, const char* folder) {
    const char* volume = settingsGet("volume");
    CHECK(volume != NULL && strcmp(volume, "75") == 0);
    CHECK(settingsInt("audio_latency", -1) == 40);
    char tmp[1200];
    CHECK(SDL_snprintf(tmp, sizeof tmp, "%s.tmp", settingsPath()) < (int)sizeof tmp);
    CHECK(SDL_SaveFile(tmp, "busy", 4));
    CHECK(runChildAt(executable, folder, "set-volume") == 0);
    settingsSetInt("audio_latency", 80);
    CHECK(settingsSave() == 1);
    CHECK(runChildAt(executable, folder, "read-audio") == 0);
    CHECK(fileIs(tmp, "busy") && SDL_RemovePath(tmp));
    CHECK(settingsGet("volume") == volume && strcmp(volume, "75") == 0);
    return 0;
}

static int caseTwoWindows(const char* executable, const char* scratch) {
    return checkRewrite(executable, scratch, "two-windows", "two-windows", audioBefore, audioAfter);
}

static int checkOtherKeys(const char* executable, const char* folder) {
    describe();
    CHECK(settingsInt(docKey, -1) == 1);
    CHECK(settingsGet(userKey) == NULL);
    settingsUnset(secondKey);
    CHECK(runChildAt(executable, folder, "change-keys") == 0);
    settingsSet(firstKey, "5");
    CHECK(settingsSave() == 1);
    CHECK(settingsInt(docKey, -1) == 1);
    CHECK(settingsGet(userKey) == NULL);
    return 0;
}

static int caseOtherKeys(const char* executable, const char* scratch) {
    return checkRewrite(executable, scratch, "other-keys", "other-keys",
                        MARK "# my note\n\n# fixture_doc: a described fixture key\nfixture_doc=1\n"
                             "fixture_first=1\nfixture_second=2\n",
                        MARK "# my note\n\nfixture_first=5\n# fixture_user: a described fixture key\nfixture_user=3\n");
}

static int checkSameKey(const char* executable, const char* folder, const char* path) {
    settingsSetInt("volume", 75);
    CHECK(settingsSave() == 1);
    CHECK(runChildAt(executable, folder, "set-volume") == 0);
    settingsSetInt("audio_latency", 80);
    CHECK(settingsSave() == 1);
    CHECK(fileIs(path, audioAfter)); /* the first save cleared the parent's change to volume */

    CHECK(settingsInt("volume", -1) == 75);
    settingsSetInt("volume", 75);
    CHECK(settingsSave() == 1);
    CHECK(fileIs(path, "volume=75\naudio_latency=80\n"));
    settingsSetInt("volume", 35);
    CHECK(runChildAt(executable, folder, "set-volume") == 0);
    CHECK(settingsSave() == 1);
    return 0;
}

static int caseSameKey(const char* executable, const char* scratch) {
    return checkRewrite(executable, scratch, "same-key", "same-key",
                        "volume=60\naudio_latency=40\n", "volume=35\naudio_latency=80\n");
}

static int checkRetry(const char* executable, const char* folder, const char* path) {
    char tmp[1200];
    CHECK(SDL_snprintf(tmp, sizeof tmp, "%s.lock", path) < (int)sizeof tmp);
    CHECK(settingsInt("volume", -1) == 75);
    settingsSetInt("audio_latency", 80);
    settingsUnset(firstKey);
    CHECK(runChildAt(executable, folder, "set-volume") == 0);
    CHECK(SDL_RemovePath(tmp)); /* the child has exited */
    CHECK(SDL_CreateDirectory(tmp));
    EXPECT(settingsSave() == 0);
    CHECK(SDL_RemovePath(tmp));
    EXPECT(fileIs(path, "volume=42\naudio_latency=40\nfixture_first=1\n"));
    EXPECT(settingsSave() == 1);
    EXPECT(fileIs(path, audioAfter));
    return failures != 0;
}

static int caseRetry(const char* executable, const char* scratch) {
    return checkRewrite(executable, scratch, "retry", "retry", "volume=75\naudio_latency=40\nfixture_first=1\n",
                        audioAfter);
}

static int checkBadReread(const char* path) {
    static const char damaged[] = "volume=30\n# a\0b\n";
    static const char repaired[] = "volume=42\naudio_latency=40\n";
    char tmp[1200];
    CHECK(SDL_snprintf(tmp, sizeof tmp, "%s.tmp", path) < (int)sizeof tmp);
    CHECK(settingsInt("volume", -1) == 75);
    CHECK(SDL_SaveFile(path, damaged, sizeof damaged - 1));
    settingsSetInt("volume", 75);
    EXPECT(settingsSave() == 1); /* nothing pending, so even this file needs no read */
    settingsSetInt("audio_latency", 80);
    EXPECT(settingsSave() == 0);
    EXPECT(fileBytesAre(path, damaged, sizeof damaged - 1));
    EXPECT(!SDL_GetPathInfo(tmp, NULL));
    CHECK(SDL_SaveFile(path, repaired, sizeof repaired - 1));
#ifndef _WIN32
    if (geteuid() != 0) {
        CHECK(chmod(path, 0) == 0);
        EXPECT(settingsSave() == 0);
        CHECK(chmod(path, 0600) == 0);
        EXPECT(fileIs(path, repaired));
        EXPECT(!SDL_GetPathInfo(tmp, NULL));
    }
#endif
    return failures != 0; /* the save at exit must read the repaired file */
}

static int caseBadReread(const char* executable, const char* scratch) {
    return checkRewrite(executable, scratch, "bad-reread", "bad-reread", audioBefore, audioAfter);
}

static int checkPresets(const char* executable, const char* folder, const char* path) {
    char tmp[1200];
    CHECK(SDL_snprintf(tmp, sizeof tmp, "%s.lock", path) < (int)sizeof tmp);
    CHECK(settingsShaderPresetSelected("First"));
    settingsSetInt("audio_latency", 80);
    CHECK(runChildAt(executable, folder, "delete-first") == 0);
    unsigned revision = settingsRevision();
    CHECK(SDL_RemovePath(tmp)); /* the child has exited */
    CHECK(SDL_CreateDirectory(tmp));
    EXPECT(settingsShaderPresetDeleteAndSave("First") == -1);
    CHECK(SDL_RemovePath(tmp));
    EXPECT(settingsRevision() == revision);
    EXPECT(settingsShaderPresetSelected("First"));
    SettingsShaderPreset preset;
    CHECK(settingsShaderPresetGet(0, &preset) == 1);
    EXPECT(strcmp(preset.name, "First") == 0);
    settingsShaderPresetFree(&preset);

    /* Only latency is pending again. The child's compacted list and cleared selection win. */
    CHECK(settingsSave() == 1);
    EXPECT(fileIs(path, "present_shader_user_preset_0=1\tSecond\tb\t\t0\n"
                        "present_shader_user_selection=\naudio_latency=80\n"));
    /* The live list still has two rows. An append needs both, or row 2 is unreachable. */
    CHECK(settingsShaderPresetAdd("Third", "c", "", 0));
    CHECK(settingsSave() == 1);
    return failures != 0;
}

static int casePresets(const char* executable, const char* scratch) {
    return checkRewrite(executable, scratch, "presets", "presets",
                        "present_shader_user_preset_0=1\tFirst\ta\t\t0\n"
                        "present_shader_user_preset_1=1\tSecond\tb\t\t0\n"
                        "present_shader_user_selection=1\tFirst\t1\n",
                        "present_shader_user_preset_0=1\tFirst\ta\t\t0\n"
                        "present_shader_user_preset_1=1\tSecond\tb\t\t0\n"
                        "present_shader_user_selection=\naudio_latency=80\n"
                        "present_shader_user_preset_2=1\tThird\tc\t\t0\n");
}

static int checkLists(const char* path) {
    static const char edit[] = "present_shader_user_preset_0=1\tSecond\tb\t\t0\n"
                               "text_library_0_name=Other\ntext_library_0_disc1=x\ntext_library_0_disc2=y\n"
                               "text_library_1_name=Extra\ntext_library_1_disc1=z\n";
    CHECK(settingsPath() != NULL); /* load the original pair */
    CHECK(SDL_SaveFile(path, edit, sizeof edit - 1));
    settingsSet("text_library_0_disc2", "c");
    CHECK(settingsSave() == 1);
    return 0;
}

static int caseLists(const char* executable, const char* scratch) {
    return checkRewrite(executable, scratch, "lists", "lists",
                        "present_shader_user_preset_0=1\tFirst\ta\t\t0\n"
                        "present_shader_user_preset_0=1\tSecond\tb\t\t0\n"
                        "text_library_0_name=Pair\ntext_library_0_disc1=a\ntext_library_0_disc2=b\n",
                        "present_shader_user_preset_0=1\tSecond\tb\t\t0\n"
                        "text_library_0_name=Pair\ntext_library_0_disc1=a\ntext_library_0_disc2=c\n");
}

/* Every case, also after one failed. */
static int checkCases(const char* executable, const char* scratch) {
    static const struct {
        const char* name;
        int (*run)(const char* executable, const char* scratch);
    } cases[] = {
#ifndef _WIN32
        {"no-permission", caseNoPermission},
#endif
#ifdef __linux__
        {"read-error", caseReadError},
#endif
        {"utf16-le", caseUtf16LE},
        {"utf16-be", caseUtf16BE},
        {"nul-comment", caseNulComment},
        {"nul-value", caseNulValue},
        {"no-file", caseNoFile},
        {"mark-key", caseMarkKey},
        {"mark-comment", caseMarkComment},
        {"no-mark", caseNoMark},
#if !defined(_WIN32) && !defined(__APPLE__)
        {"long-file", caseLongFile},
        {"long-folder", caseLongFolder},
#endif
#ifndef _WIN32
        {"private-file", casePrivateFile},
        {"private-link", casePrivateLink},
        {"link-chain", caseLinkChain},
        {"close-fails", caseCloseFails},
        {"write-fails", caseWriteFails},
#endif
        {"rename-fails", caseRenameFails},
        {"open-fails", caseOpenFails},
        {"none", caseNone},
        {"abandoned", caseAbandoned},
        {"restored", caseRestored},
        {"folders", caseFolders},
        {"two-windows", caseTwoWindows},
        {"other-keys", caseOtherKeys},
        {"same-key", caseSameKey},
        {"retry", caseRetry},
        {"bad-reread", caseBadReread},
        {"presets", casePresets},
        {"lists", caseLists},
    };
    int failed = 0;
    for (size_t i = 0; i < SDL_arraysize(cases); i++) {
        int before = failures;
        if (cases[i].run(executable, scratch) != 0 || failures != before) {
            fprintf(stderr, "settingstest: case %s FAILED\n", cases[i].name);
            failed = 1;
        }
    }
    return failed;
}

int main(int argc, char** argv) {
    CHECK(argc == 3);
    char path[1024] = "";
    if (strcmp(argv[2], "by-file") == 0) { /* this and by-folder take their long name from argv[1] as it is */
        CHECK(SDL_setenv_unsafe("XG_SETTINGS", argv[1], 1) == 0);
        CHECK(SDL_unsetenv_unsafe("XG_DATA_DIR") == 0);
    } else if (strcmp(argv[2], "by-folder") == 0 || strcmp(argv[2], "restored") == 0) {
        CHECK(SDL_unsetenv_unsafe("XG_SETTINGS") == 0);
        CHECK(SDL_setenv_unsafe("XG_DATA_DIR", argv[1], 1) == 0);
    } else if (strcmp(argv[2], "none") == 0) {
        CHECK(SDL_setenv_unsafe("XG_SETTINGS", "none", 1) == 0);
    } else if (strcmp(argv[2], "open-fails") == 0) {
        CHECK(SDL_snprintf(path, sizeof(path), "%s/missing/settings.ini", argv[1]) < (int)sizeof(path));
        CHECK(SDL_setenv_unsafe("XG_SETTINGS", path, 1) == 0);
    } else {
        CHECK(SDL_snprintf(path, sizeof(path), "%s/settings.ini", argv[1]) < (int)sizeof(path));
        CHECK(SDL_setenv_unsafe("XG_SETTINGS", path, 1) == 0);
    }
    CHECK(SDL_unsetenv_unsafe("XG_FIXTURE_LONG") == 0);
    CHECK(SDL_unsetenv_unsafe("XG_FIXTURE_DOC") == 0);
    CHECK(SDL_unsetenv_unsafe("XG_FIXTURE_USER") == 0);
    CHECK(SDL_unsetenv_unsafe("XG_FIXTURE_FIRST") == 0);
    CHECK(SDL_unsetenv_unsafe("XG_FIXTURE_SECOND") == 0);
    CHECK(SDL_unsetenv_unsafe("XG_VOLUME") == 0);
    CHECK(SDL_unsetenv_unsafe("XG_AUDIO_LATENCY") == 0);
    CHECK(SDL_unsetenv_unsafe("XG_EXTRAS_EXPORT") == 0);
    CHECK(SDL_unsetenv_unsafe("XG_UI_PACKS") == 0);
    int failed;
    if (strcmp(argv[2], "check") == 0) {
        CHECK(SDL_setenv_unsafe("XG_PAD_STICK_DEADZONE", "75", 1) == 0);
        failed = checkOneRun(path);
        failed |= checkCases(argv[0], argv[1]);
    } else if (strcmp(argv[2], "write") == 0) {
        failed = checkWrite(path);
    } else if (strcmp(argv[2], "read") == 0) {
        failed = checkRead(path);
    } else if (strcmp(argv[2], "unreadable") == 0) {
        failed = checkUnreadable(path, "");
    } else if (strcmp(argv[2], "partial") == 0) {
        failed = checkUnreadable(path, "fixture_first=1;");
    } else if (strcmp(argv[2], "missing") == 0) {
        failed = checkMissing(path);
    } else if (strcmp(argv[2], "set-first") == 0) {
        failed = checkChange(firstKey, "1");
    } else if (strcmp(argv[2], "set-second") == 0) {
        failed = checkChange(secondKey, "2");
    } else if (strcmp(argv[2], "by-file") == 0) {
        failed = checkLong(argv[1], "");
    } else if (strcmp(argv[2], "by-folder") == 0) {
        failed = checkLong(argv[1], "/settings.ini");
#ifndef _WIN32
    } else if (strcmp(argv[2], "linked") == 0) {
        failed = checkLinked(argv[1], path);
    } else if (strcmp(argv[2], "blocked") == 0) {
        settingsSet(docKey, "1");
        EXPECT(settingsSave() == 0);
        failed = failures != 0;
    } else if (strcmp(argv[2], "limit-16") == 0) {
        failed = checkLimited(path, 0, 16);
    } else if (strcmp(argv[2], "limit-4096") == 0) {
        failed = checkLimited(path, NOTE_LINES, 4096);
#endif
    } else if (strcmp(argv[2], "replaced") == 0) {
        failed = checkReplaced(path);
    } else if (strcmp(argv[2], "open-fails") == 0) {
        failed = checkOpenFails(argv[1]);
    } else if (strcmp(argv[2], "none") == 0) {
        failed = checkNone();
    } else if (strcmp(argv[2], "abandoned") == 0) {
        failed = checkStopped(settingsAbandon);
    } else if (strcmp(argv[2], "restored") == 0) {
        failed = checkStopped(settingsReplaced);
    } else if (strcmp(argv[2], "folders") == 0) {
        failed = checkFolders();
    } else if (strcmp(argv[2], "read-folders") == 0) {
        const char* exports = settingsGet("extras_export");
        const char* hud = settingsGet("ui_packs");
        CHECK(exports != NULL && strcmp(exports, "Exports") == 0);
        CHECK(hud != NULL && strcmp(hud, "HUD") == 0);
        CHECK(settingsInt("volume", -1) == 75);
        CHECK(settingsInt("audio_latency", -1) == 80);
        CHECK(settingsSetPath("extras_export", ""));
        CHECK(settingsSetPath("ui_packs", tabFolder));
        CHECK(settingsSave());
        failed = 0;
    } else if (strcmp(argv[2], "read-tab") == 0) {
        const char* exports = settingsGet("extras_export");
        const char* hud = settingsGet("ui_packs");
        CHECK(exports != NULL && exports[0] == '\0');
        CHECK(hud != NULL && strcmp(hud, tabFolder) == 0);
        failed = 0;
    } else if (strcmp(argv[2], "two-windows") == 0) {
        failed = checkTwoWindows(argv[0], argv[1]);
    } else if (strcmp(argv[2], "set-volume") == 0) {
        CHECK(settingsInt("volume", -1) == 75);
        settingsSetInt("volume", 42);
        CHECK(settingsSave() == 1);
        failed = 0;
    } else if (strcmp(argv[2], "read-audio") == 0) {
        EXPECT(settingsInt("volume", -1) == 42);
        EXPECT(settingsInt("audio_latency", -1) == 80);
        failed = failures != 0;
    } else if (strcmp(argv[2], "other-keys") == 0) {
        failed = checkOtherKeys(argv[0], argv[1]);
    } else if (strcmp(argv[2], "change-keys") == 0) {
        describe();
        settingsUnset(docKey);
        settingsSet(userKey, "3");
        settingsSet(secondKey, "4");
        CHECK(settingsSave() == 1);
        failed = 0;
    } else if (strcmp(argv[2], "same-key") == 0) {
        failed = checkSameKey(argv[0], argv[1], path);
    } else if (strcmp(argv[2], "retry") == 0) {
        failed = checkRetry(argv[0], argv[1], path);
    } else if (strcmp(argv[2], "bad-reread") == 0) {
        failed = checkBadReread(path);
    } else if (strcmp(argv[2], "presets") == 0) {
        failed = checkPresets(argv[0], argv[1], path);
    } else if (strcmp(argv[2], "delete-first") == 0) {
        CHECK(settingsShaderPresetDeleteAndSave("First") == 1);
        failed = 0;
    } else if (strcmp(argv[2], "lists") == 0) {
        failed = checkLists(path);
    } else {
        fprintf(stderr, "settingstest: unknown mode '%s'\n", argv[2]);
        return 2;
    }
    if (failed) {
        return 1;
    }
    printf("settingstest %s: %d checks passed\n", argv[2], checks);
    return 0;
}
