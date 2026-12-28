#ifndef PORT_UI_MINIGAME_MARK_H
#define PORT_UI_MINIGAME_MARK_H

#include <math.h>

typedef struct {
    float x, y;
} MinigameMarkPoint;

typedef struct {
    MinigameMarkPoint left, right, tip;
} MinigameMark;

/* Window pixels. Move the whole triangle to the visible edge, including
 * its outline. A game pixel need not be square. */
static inline MinigameMark minigameMarkPlace(float x, float y, float sx, float sy, const int rect[4]) {
    float half = fminf(3 * sx, rect[2] * 0.5f);
    float height = fminf(5 * sy, (float)rect[3]);
    float mid = fmaxf(rect[0] + half, fminf(x, rect[0] + rect[2] - half));
    float tip = fmaxf(rect[1] + height, fminf(y - 4 * sy, (float)(rect[1] + rect[3])));
    MinigameMark mark = {{mid - half, tip - height}, {mid + half, tip - height}, {mid, tip}};
    return mark;
}

#endif /* PORT_UI_MINIGAME_MARK_H */
