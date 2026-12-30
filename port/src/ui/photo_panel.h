/* The lines of photo mode's panel (photo.cpp draws them). Each tool has its
 * line in a file of its own and adds nothing to the drawing. */
#pragma once

#include "imgui.h"

/* All texts come back translated. A list opens in the same box and has the
 * same kind of lines. */
struct PhotoLine {
    const char* name;                    /* N_() */
    bool (*shown)();                     /* nullptr: always */
    const char* (*value)();              /* nullptr: none. Valid until the next call */
    void (*change)(int step);            /* left -1, right 1. nullptr: the value can't be changed */
    void (*enter)();                     /* confirm on this line. nullptr: confirm takes the picture */
    const PhotoLine* (*list)(int* count); /* right or confirm opens it. nullptr: no list */
    const struct PhotoPage* page = nullptr; /* confirm opens it, left and right still change the value */
    const char* (*inactive)() = nullptr;  /* why the value has no effect now. It can still be changed */
};

/* What a line can open under itself, in place of the others. */
struct PhotoPage {
    float (*height)(float width, float room); /* the most it needs of that room. 0: it has nothing to show */
    void (*draw)(float x, float y, float width, float height, int down, bool locked); /* down: a key, -1 for up */
};

/* The next picture has to be drawn anew: a line changed something that shows
 * in the game's picture (photo.cpp). */
void photoPanelRedraw();
/* Confirm waits, and the moment is drawn again and again, while a tool says
 * that its picture isn't finished yet. */
typedef bool (*PhotoSettling)();

extern const PhotoLine photoPeopleLine; /* photo.cpp */
extern const PhotoLine photoTurnLine;
extern const PhotoLine photoDistanceLine;
extern const PhotoLine photoLookLine;   /* photo_look.cpp: the picture effects for this one photo */
extern const PhotoLine photoFigureLine; /* photo_pose.cpp */
extern const PhotoLine photoFacingLine;
extern const PhotoLine photoPoseLine;
extern const PhotoLine photoFrameLine;  /* photo_frame.cpp: frame and caption */

/* While the panel shows (photo_pose.cpp): the mark over the chosen figure's
 * head, and a click or a tap at a place in the window, which chooses whoever
 * stands there. */
void photoFigureMark();
void photoFigureTap(float x, float y);

/* Register after changing a tool. A new moment forgets the callback. */
void photoPanelSettling(PhotoSettling fn);

namespace photo {
/* A button that names its key, if it has one: the pad's sign, or the key in
 * a cap of its own, and what it does. */
struct Hint {
    const char *id, *action, *key, *label;
};
/* Side by side over the row's width, all in one size of letters however long
 * a language's words are. Returns the pressed ones, the first in the lowest
 * bit (photo.cpp). */
unsigned hints(const Hint* list, int count, ImVec2 at, float width, float height);
} // namespace photo
