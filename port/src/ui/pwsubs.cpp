// Perfect Works Build's movie subtitles (cd/pwsubs.h): drawn in the present pass over the movie's picture
// (menu.cpp uiRecord, while the menu is closed), so they also show over a movie pack's pictures. Each of the
// subtitle's pixels covers the window pixels its movie pixel does, in PW's colour and opacity: runs of one
// colour along a row as one rectangle, their edges on whole window pixels so neighbours meet without a seam
// or an overlap (an overlap would blend a translucent outline twice).

#include "imgui.h"

#include <math.h>
#include <string.h>

#include "menu.h"

extern "C" {
#include "cd/pwsubs.h"
}

namespace menu {

bool pwSubsShown(const int* picture) {
    PwSubsPicture p;
    return picture != nullptr && pwSubsPicture(picture, &p);
}

void pwSubsDraw(ImDrawList* d, const int* picture) {
    PwSubsPicture p;
    if (picture == nullptr || !pwSubsPicture(picture, &p)) return;
    d->PushClipRect(ImVec2(float(picture[0]), float(picture[1])),
                    ImVec2(float(picture[0] + picture[2]), float(picture[1] + picture[3])), true);
    for (int y = 0; y < p.h; y++) {
        float top = floorf(p.y + y * p.sy + 0.5f), bottom = floorf(p.y + (y + 1) * p.sy + 0.5f);
        if (bottom <= top) continue;
        const uint8_t* row = p.rgba + size_t(y) * p.w * 4;
        for (int x = 0; x < p.w;) {
            const uint8_t* c = row + x * 4;
            int end = x + 1;
            while (end < p.w && memcmp(row + end * 4, c, 4) == 0) end++;
            if (c[3] != 0) {
                float left = floorf(p.x + x * p.sx + 0.5f), right = floorf(p.x + end * p.sx + 0.5f);
                if (right > left) d->AddRectFilled(ImVec2(left, top), ImVec2(right, bottom), IM_COL32(c[0], c[1], c[2], c[3]));
            }
            x = end;
        }
    }
    d->PopClipRect();
}

} // namespace menu
