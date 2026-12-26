/*
 * Saves backup (system/backup.c; xg-mrj.3.7): the save folder (settings.h userFolder:
 * settings.ini, the memory card images and their history, the save states)
 * as one .zip file the player puts where they like (the system's file
 * dialog), and back. Android keeps an app's own folder only as long as the
 * app is installed; a backup outlives it.
 */
#ifndef XG_SYSTEM_BACKUP_H
#define XG_SYSTEM_BACKUP_H

#include <SDL3/SDL.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Ask where to write the backup, then write it (on a thread of its own). */
void backupExport(SDL_Window* window);
/* Ask for a backup, then restore it over the save folder (the game reads it at its next start). */
void backupImport(SDL_Window* window);
/* The last result ("" while nothing happened); error: it failed, or files were left out. 1 while one runs. */
int backupStatus(char* text, size_t size, int* error);
/* On the game thread before settingsSave and SDL_Quit: ignore further picker answers and join any worker. */
void backupShutdown(void);
/* For the quit watchdog: changes as the worker gets through the files and blocks of data. */
unsigned backupProgress(void);

/* The work itself, for tests: the folder `dir` into/from the zip at `zip`. 0 and *why on failure.
 *
 * backupWrite returns 1 when the archive is written, even if files had to be left out of it: one that is there but
 * cannot be read whole, is too large, or has a name backupRead refuses. *files counts the files written, and *why
 * says how many were left out and names the first ("" when none was; cache/ and a file that is gone by then don't
 * count). It returns 0 with the reason in *why, *files as it was, when it fails; when the files cannot all be listed
 * (a folder that cannot be read, over 65535 files, no memory), that is before the archive is opened, and an older
 * one at `zip` stays as it was. */
int backupWrite(const char* dir, const char* zip, int* files, char* why, size_t size);
/* backupRead checks the whole archive, writes every file as <name>.new, and only then renames them into place, so it
 * needs room for the whole backup beside the old files. When it fails before the renames (a damaged archive, a full
 * disk, a folder where a file goes), every old file is as it was (but for an older <name>.new it wrote over), *files
 * is 0 and the .new files it made are removed; folders it made may stay. Only a rename that fails can leave part of
 * the files replaced: *files then says how many, and the .new files of the others are removed. On success *files
 * counts the archive's files, one named twice as two (the last copy wins). */
int backupRead(const char* zip, const char* dir, int* files, char* why, size_t size);
/* backupRead into the save folder of this run (settings.h userFolder), for the running game. Once a file was replaced,
 * also by a restore that then failed, the settings this run holds are not written over the restored settings.ini
 * (settings.h settingsReplaced); a restore that replaced nothing leaves them as they were. Without a save folder it
 * returns 0 with the reason in *why. files may be NULL. */
int backupRestore(const char* zip, int* files, char* why, size_t size);

/* A ZIP containing only the supplied diagnostic text, never files from the save folder. */
int backupWriteReport(const char* zip, const char* report, size_t n);

#ifdef __cplusplus
}
#endif

#endif
