#ifndef PORT_UI_SECONDPANEL_H
#define PORT_UI_SECONDPANEL_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { SECOND_PANEL_WIDTH = 320, SECOND_PANEL_HEIGHT = 224, SECOND_PANEL_MAX_SCALE = 4 };

typedef struct {
    unsigned hours, minutes, seconds;
    int money;
} SecondPanelValues;

/* Main thread. Load only when opening with a disc. The menu may also
 * supply the look later, so readiness is separate from the load. */
void secondPanelLoad(void);
int secondPanelReady(void);

/* Tightly packed RGBA, each game pixel scale x scale (1 to 4).
 * No game (values == NULL): frame only. No look: plain dark. */
void secondPanelDraw(uint32_t* rgba, int scale, const SecondPanelValues* values);

#ifdef __cplusplus
}
#endif

#endif
