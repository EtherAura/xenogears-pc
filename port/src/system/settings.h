#ifndef PORT_SETTINGS_H
#define PORT_SETTINGS_H

#include <stddef.h>

/*
 * Settings (port/src/system/settings.c): the player's settings.ini, a small
 * key=value store any module can use.
 *
 *   settings.ini     in the save folder (userFolder below): ~/.local/share/
 *                    xenogears/ on Linux, %APPDATA%\xenogears\ on Windows,
 *                    a portable copy's own folder. One "key=value" per
 *                    line; lines starting with '#' or ';' are comments. Keys
 *                    are lower case. Comments, blank lines and keys no module
 *                    knows are kept when the file is written again.
 *   XG_<KEY>=value   overrides a key for one run (the key in upper case:
 *                    XG_ASPECT=1:1, XG_WINDOW_WIDTH=640). An override is never
 *                    written to the file; a change made during the run (a
 *                    hotkey) replaces it.
 *   XG_SETTINGS=file another settings file; XG_SETTINGS=none reads and writes
 *                    none (every key at its default unless overridden).
 *
 * The file is loaded on first use and saved by settingsSave() (the display
 * hotkeys call it). What changed since (the window's size and position) is
 * written at a quit, before the GPU's shutdown (quit.c shutdownAll), and
 * again at exit if something is still unsaved.
 */

/* Read settings before launch and let the caller print the load messages
 * once the start has been accepted. The returned text belongs to settings. */
const char* settingsLoadDeferred(void);

/* The value of a key: the environment's override, else the file's, else
 * NULL. The text stays valid until the key is set again. */
const char* settingsGet(const char* key);
/* The environment's XG_<KEY> when it overrides the key now (it does until
 * the key is set during the run), else NULL: the settings menu shows it. */
const char* settingsOverride(const char* key);
/* An integer key (decimal or 0x hex), or def when unset or not a number. */
int settingsInt(const char* key, int def);
/* A yes/no key: 1/0, true/false, yes/no, on/off; def otherwise. */
int settingsBool(const char* key, int def);

/* Change a key for this run and for the file's next write. */
void settingsSet(const char* key, const char* value);
void settingsSetInt(const char* key, int value);
/* Store a chosen path (including "") as with settingsSet. Return 0 without
 * changes if the reader would split or trim it, or the key is pinned.
 * A NULL key checks the text alone, before any other changes are made. */
int settingsSetPath(const char* key, const char* path);
/* Remove a key from this run and the file (its default applies again; an
 * XG_<KEY> override no longer does). */
void settingsUnset(const char* key);

/* Hold a key at a value for this run (a netplay session: the settings that
 * change the game are the host's on both sides): it reads as that value
 * whatever the file or the environment say, settingsSet leaves it alone, and
 * it is never written. settingsPinned: the settings menu shows it locked. */
void settingsPin(const char* key, const char* value);
int settingsPinned(const char* key);
/* Every pin let go (a session's end): each key reads as before it again. */
void settingsUnpinAll(void);

/* The file's keys, each with its value there: not an override's or a pin's. (Of a key that is in it twice the last
 * counts: it comes last.) */
void settingsEach(void (*each)(void* user, const char* key, const char* value), void* user);

/* Changes with every settingsSet and settingsPin (not with the environment,
 * which is read as it is): a module that keeps a value it reads on a hot path
 * reads it again when this differs (speedup.c). */
unsigned settingsRevision(void);

/* One comment line written above a key when it is first added to the file. */
void settingsDescribe(const char* key, const char* comment);

/* Save changes since the first read or last successful save. Other keys keep
 * their current values on disk, including another window's changes. Numbered
 * shader presets and the text image library each save as a whole list. The
 * running game's values stay as they were. A missing file gets all of them.
 * Returns 1 on success (also with nothing to save), 0 on failure. A read or
 * write failure at save time leaves changes pending for the next attempt.
 * A file unreadable on first use, or one reported by settingsReplaced, is
 * left alone for the rest of the run, even at exit. settingsPath still names it. */
int settingsSave(void);
/* 1 when a save attempt could not be written (and no later save succeeded);
 * 0 with XG_SETTINGS=none or after settingsReplaced/settingsAbandon. */
int settingsSaveFailed(void);
/* 1 when the file existed at startup but could not be read (saves stay off
 * for the whole run so the player's file is not replaced). */
int settingsUnreadable(void);
/* The save folder's settings.ini was replaced from outside (a restored backup,
 * system/backup.c), and this run still holds the settings of the old one: it
 * is not written again in this run, so the next start reads the new one.
 * Changes not saved yet are not written either. Settings kept in another file
 * (XG_SETTINGS=file) are saved as before. Any thread may call this. */
void settingsReplaced(void);
/* This copy of the settings is never written again (system/engine.c enginePass: an executable
 * with both engines has the settings in each engine's part, and the part that runs keeps them). */
void settingsAbandon(void);

/* The file's path, or NULL with XG_SETTINGS=none or no pref path. */
const char* settingsPath(void);
/* 1 when the file was not there, or held no key but those a start writes by
 * itself (system/startnotes.h; main.c setup_request_seen), as this run read it:
 * a new player. 0 also where none is kept, or it could not be read. */
int settingsFirstRun(void);

/*
 * The folder the game writes its own files in: settings.ini, the memory
 * cards, save states, caches, update downloads (the "save folder"; the menu's
 * Memory cards > Save folder shows it). Every module asks here, never
 * SDL_GetPrefPath, so a portable copy keeps nothing anywhere else:
 *
 *   XG_DATA_DIR=folder  that folder
 *   portable.txt        beside the executable (not on Android): a portable
 *                       copy. Its first line that is not blank or a comment
 *                       (# or ;) names the folder, a full path or one
 *                       relative to the executable's; with none, userdata
 *                       beside the executable. A folder that cannot be made
 *                       or written, a name too long, and a portable.txt that
 *                       cannot be read or is over 65536 bytes are reported
 *                       (userFolderMode) and SDL's folder below is used
 *                       instead, so nothing is lost.
 *   otherwise           SDL_GetPrefPath's: ~/.local/share/xenogears/ on
 *                       Linux, %APPDATA%\xenogears\ on Windows
 *
 * The path ends with its separator and the folder exists; SDL_free it. NULL
 * when there is none (SDL_GetError says why). Worked out once, by the first
 * caller (thread-safe), and the same for the whole run.
 */
char* userFolder(void);

typedef enum {
    USER_FOLDER_DEFAULT,  /* SDL_GetPrefPath's */
    USER_FOLDER_ENV,      /* XG_DATA_DIR */
    USER_FOLDER_PORTABLE, /* portable.txt's */
    USER_FOLDER_PORTABLE_FAILED /* portable.txt or its folder could not be used: the default one instead */
} UserFolderMode;

/* How userFolder chose (its first call, if none yet); for
 * USER_FOLDER_PORTABLE_FAILED, why: the folder, or portable.txt itself (with
 * the start of a name too long), and what went wrong. */
UserFolderMode userFolderMode(char* why, size_t whySize);

typedef struct {
    char* name;
    char* file;   /* the exact identifier used by present_shader */
    char* params; /* present_shader_params text, or "" for no overrides */
    int native;   /* 1 for the PS1's resolution, 0 for the upscaled picture */
} SettingsShaderPreset;

/* Read presets in insertion order, starting at 0. Returns 1 on success,
 * 0 at the end, or -1 for an unsupported or malformed record. Only success
 * changes *preset. Release a successful result with settingsShaderPresetFree. */
int settingsShaderPresetGet(unsigned index, SettingsShaderPreset* preset);
void settingsShaderPresetFree(SettingsShaderPreset* preset);

/* Append a preset with a new, case-sensitive name. Returns 0 on invalid
 * input, a duplicate, or when the settings store cannot accept an entry.
 * As with settingsSet, use settingsSave to flush the change to disk. */
int settingsShaderPresetAdd(const char* name, const char* file, const char* params, int native);

/* Replace the preset named oldName in place. Names are case-sensitive and
 * name may equal oldName. Returns 1 on success, or 0 with no change if the
 * target is missing or pinned, the list is malformed, the new name collides,
 * or the input or settings store is invalid. Call settingsSave to persist it. */
int settingsShaderPresetUpdate(const char* oldName, const char* name, const char* file, const char* params, int native);

/* Delete the preset with this exact, case-sensitive name and keep the
 * remaining entries in order. Returns 0 without changing the list if the
 * name is missing or ambiguous, storage is invalid or disabled, or an
 * affected key is pinned. Call settingsSave to persist a successful change. */
int settingsShaderPresetDelete(const char* name);

/* Delete and persist together. Returns 1 on success, 0 on refusal, or -1
 * on write failure. Both failure cases keep the original records. */
int settingsShaderPresetDeleteAndSave(const char* name);

/* The explicitly chosen saved picture preset. NULL clears the choice. */
int settingsShaderPresetSelected(const char* name);
void settingsShaderPresetSelect(const char* name);

#endif /* PORT_SETTINGS_H */
