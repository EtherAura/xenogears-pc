// The frame round a photo and the words on it (photo mode's list "Frame and caption"): over the held moment on the
// screen, and the same in the saved picture.
#pragma once

#include <string>

#include "imgui.h"

namespace photo {

enum Frame { FRAME_NONE, FRAME_WHITE, FRAME_BARS, FRAME_WINDOW, FRAME_COUNT };

// An empty line takes no room.
struct Caption {
    std::string first;  // the place and the play time
    std::string second; // the player's own line

    bool empty() const { return first.empty() && second.empty(); }
};

// What of a typed line goes on the picture: no control characters, no line ends, no blanks at its ends, and at most
// 60 characters and 180 bytes, cut between two characters. An empty result sets unshown only if it lost characters
// the interface cannot display.
std::string frameLine(const char* typed, bool* unshown = nullptr);

// Over [at, at + size], whose sampler has to be the nearest one. `screen` is the picture's size on the screen: a
// picture of twice that size gets the same layout and letters twice as fine, not letters half as large. The caption
// stands in a small window of the game at the lower left. Returns where that begins (its glow), or FLT_MAX.
float frameDraw(ImDrawList* dl, ImVec2 at, ImVec2 size, ImVec2 screen, int frame, const Caption& caption);

void frameBegin(int kind); // a moment is held (pc_photo.h): reads its place and play time; the choices stay
bool frameScreen();        // each frame, before the panel. True: the player's own line is being written
bool frameShown();
void framePicture(ImDrawList* dl, ImVec2 size); // into a saved picture

void captionSwitch(); // shows or hides the caption; with nothing to show, the game's "no"
float captionTop();   // on the screen in this frame, from where the panel leaves it free; FLT_MAX while it is hidden

} // namespace photo
