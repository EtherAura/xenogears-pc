// F1 > Display > Movies from the pack (port/src/gpu/moviepack.h,
// xg-htn.35.10): a texture pack's pictures for the movies' frames, on or off,
// and what the last movie found.

#include <stdio.h>

#include "l10n.h"
#include "menu.h"
#include "options.h"

extern "C" {
#include "gpu/gpu.h"
#include "gpu/av1video.h"
#include "gpu/moviepack.h"
}

namespace menu {

// moviepack.c's format names (MoviePackStats.format) and the word shown before the pack has named one, for
// the catalogs, shown with trc("movie pack format", ...). "PNG" is the same in every language: no entry.
[[maybe_unused]] static const char* const formatNames[] = {
    NC_("movie pack format", "AV1 video"),
    NC_("movie pack format", "AV1 video (no decoder in this build)"),
    NC_("movie pack format", "pictures"),
};

// Packs > Pack folders: the setting's row from the options table (options.h), what the last movie
// found after it.
void moviePackRows() {
    MoviePackStats s;
    moviePackStats(&s);
    if (opt::specRow("movie_replacements")) {
        if (s.disc > 0) {
            // The last movie's stream (its disc and stream numbers) and whether the pack has its pictures: one
            // whole sentence per state, so a translation words it as its language needs.
            if (!s.active) {
                hint(NC_("movie pack status", "Last movie: disc %d stream %d: no pictures in the pack."), s.disc,
                     s.stream);
            } else if (s.w > 0) {
                hint(NC_("movie pack status", "Last movie: disc %d stream %d: pictures from the pack"), s.disc,
                     s.stream);
            } else {
                hint(NC_("movie pack status", "Last movie: disc %d stream %d: pictures from the pack."), s.disc,
                     s.stream);
            }
            if (s.active && s.w > 0) {
                hint("%s, %dx%d: %llu shown, %llu frames without one, %llu read late (the original or the last picture "
                     "showed); %.1f ms a picture to read, worst %.1f",
                     trc("movie pack format", s.format[0] != '\0' ? s.format : "pictures"), s.w, s.h, (unsigned long long)s.shown,
                     (unsigned long long)s.missing, (unsigned long long)s.late, s.decodeMs, s.decodeMsMax);
                if (s.invalid > 0) {
                    hint("%llu unusable pictures.", (unsigned long long)s.invalid);
                }
            } else if (s.format[0] != '\0') {
                hint("%s.", trc("movie pack format", s.format));
            }
        }
        hint("In the pack's %s/movies: d<disc>s<stream>/<frame>.png (PNG frames; uncompressed ones read fastest) or "
             "d<disc>s<stream>.webm (AV1%s). They show in place of the movie frames, frame for frame: the game plays its "
             "own movie (timing, music, voices). The field's movie backgrounds need upscaling. Discovery writes the "
             "original frames there.",
             texturePackVersion(), movieVideoAvailable() ? "" : ": not in this build");
    }
}

// Packs > For pack makers, after Discovery: how it writes its PNGs, and the movie frames among them.
void discoveryPngRow() {
    if (!opt::specRow("dump_png_uncompressed")) return;
    MoviePackStats s;
    moviePackStats(&s);
    if (s.dumped > 0) hint("%llu movie frames written by discovery.", (unsigned long long)s.dumped);
}

} // namespace menu
