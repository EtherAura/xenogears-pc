#ifndef PORT_SECONDSCREEN_H
#define PORT_SECONDSCREEN_H

/* Main thread only. The second screen is a host display, outside save states. */
void secondScreenVBlank(void);
int secondScreenOpen(void);

#endif
