#ifndef PORT_SECONDWINDOW_H
#define PORT_SECONDWINDOW_H

/* A window for an RGBA picture, independent of the Vulkan device. All calls
 * are on SDL's main thread, including the two event pumps and shutdown. */
union SDL_Event;
int secondWindowOpen(void);
int secondWindowIsOpen(void);
void secondWindowSize(int* w, int* h); /* pixels, zero when closed */
void secondWindowShow(const void* rgba, int w, int h); /* tightly packed, copied before returning */
void secondWindowClose(void);

/* Nonzero consumes the event. A close of the main window becomes a quit
 * for the caller while there are two windows. */
int secondWindowEvent(union SDL_Event* e);

#endif
