#ifndef PORT_SYSTEM_OPENURL_H
#define PORT_SYSTEM_OPENURL_H

/* A web page in the player's browser, a folder in the file manager: the one place that asks the system for either.
 *
 * 1 says that the system took it, not that anything opened: Linux starts its opener in the background and hears
 * nothing back when there is no browser, and nobody learns whether a page loads. So what is opened is also shown to
 * the player as text. 0 is a failure, with the reason in SDL_GetError and in the log. A run without a player
 * (XG_HEADLESS) opens nothing: it writes the address to stderr and returns 1. On the main thread. */

#ifdef __cplusplus
extern "C" {
#endif

/* An https:// address, anything after it already encoded; no other kind is opened. */
int openWebAddress(const char* address);

/* A folder by its absolute path or one relative to the process's working directory. */
int openFolder(const char* path);

/* Format an absolute path as a file URL (SDL_free it), e.g. "file:///home/player/my%20saves".
 * With windows set, the path can be "C:\Games" or "\\server\share". NULL without memory. */
char* openFolderAddress(const char* path, int windows);

#ifdef __cplusplus
}
#endif
#endif
