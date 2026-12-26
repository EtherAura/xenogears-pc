#ifndef PORT_SECONDWINDOW_H
#define PORT_SECONDWINDOW_H

#ifndef __ANDROID__
#include <SDL3/SDL_video.h>

/* A window for an RGBA picture, independent of the Vulkan device. All calls
 * are on SDL's main thread, including the two event pumps and shutdown. */
union SDL_Event;
SDL_DisplayID* secondWindowDisplays(SDL_DisplayID* game); /* zero-terminated, SDL_free the list */
int secondWindowTakeDisplayChange(void); /* since the last call, even while closed */
int secondWindowOpen(SDL_DisplayID display); /* zero for a window beside the game */
int secondWindowIsOpen(void);
void secondWindowSize(int* w, int* h); /* pixels, zero when closed */
void secondWindowShow(const void* rgba, int w, int h); /* tightly packed, copied before returning */
void secondWindowClose(void);

/* Nonzero consumes the event. A close of the main window becomes a quit
 * for the caller while there are two windows. */
int secondWindowEvent(union SDL_Event* e);
#endif

#endif
