#ifndef PORT_SECONDSCREEN_H
#define PORT_SECONDSCREEN_H

#ifndef __ANDROID__
/* Main thread only. The second screen is a host display, outside save states. */
enum { SECOND_SCREEN_OFF, SECOND_SCREEN_WINDOW, SECOND_SCREEN_FULLSCREEN };
int secondScreenMode(void); /* the setting, even when the other display is absent */
void secondScreenSetMode(int mode);
int secondScreenMissingDisplay(void);
void secondScreenAfterEvents(void); /* also while vblanks are paused */
void secondScreenVBlank(void);
int secondScreenOpen(void);
#endif

#endif
