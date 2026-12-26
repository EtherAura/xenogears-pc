// The settings menu's look, read from the player's disc when the menu first
// opens (assets.cpp): nothing of the game is in this program's own files.
//
//   - The menu resource file (directory 0x10, file 1): its TIM images go into
//     a private copy of VRAM, and its sprite table (the game's "menu font":
//     window frame pieces, cursors, buttons, the menu's own letters) says
//     which piece of VRAM each sprite shows, through which CLUT.
//   - The dialogue font (directory 1, file 6): 11-row 1-bit glyphs that the
//     game prints with an outline, 8 or 12 pixels apart (src/main/dialog.c).
//
// The disc is read through the drive's image (cd.h cdReadRawSector) with its
// own file tables, so the other disc in the drive works the same. Before the
// first start nothing is in the drive: the setup screen names the image it
// chose (load's image), read by a handle of its own.

#ifndef PORT_UI_ASSETS_H
#define PORT_UI_ASSETS_H

#include <stdint.h>

namespace assets {

// One picture: RGBA, alpha 0 where the PS1 draws nothing (texel 0), 255 for
// an opaque texel, 128 for a semi-transparent one (STP set, drawn at 50%).
struct Image {
    int w = 0, h = 0;
    int ox = 0, oy = 0; // where the sprite's origin is inside the picture (the game places sprites by it)
    int scale = 1; // w, h and origin are logical. The bitmap is (w * scale) by (h * scale).
    uint32_t* rgba = nullptr; // caller frees with free()
};

// Reads everything once; true when the disc gave it all. image: the image to
// read while no disc is in the drive (the setup screen's verified starting
// image; nullptr: the drive's only). The text colours are main's data, filled
// from that image first (system/gamedata.h), as main.c fills it at the start.
bool load(const char* image = nullptr);
bool loaded();

// Sprite `id` of the menu sprite table as one picture (its pieces placed as
// the game places them), or empty. semi: STP texels at half alpha (the
// game draws the sprite semi-transparent), else opaque.
Image sprite(int id, bool semi, int cel = 0);

// A rectangle of the menu's VRAM through a CLUT: depth 0 4-bit, 1 8-bit;
// tpage the texture page's VRAM x, y; u, v inside the page.
Image vramImage(int depth, int tpageX, int tpageY, int clutX, int clutY, int u, int v, int w, int h, bool semi, int cel = 0);
// Where the menu file's strip of face-button pictures (8-bit at 448,120, CLUT 0,511) has a picture: 0 circle,
// 1 square, 2 triangle, 3 cross (the release's order, u 0, 12, 24, 36), found by its colour, as a mod may
// ship them in other places (Perfect Works' JPN controls: its Japanese buttons').
int facePictureU(int picture);

// The dialogue font: the game's character code for a Unicode code point
// (-1: none), and that character as the game prints it: a 14 x 13 picture of
// palette indices (0 nothing, 1 body, 2 outline), whose pen advances
// `advance` pixels (8 or 12; a proportional letter, of a translation's font
// or of the fallback, its own width). The picture starts one pixel left of
// the pen.
// Japanese OST characters use the disc's native kana/kanji (a nearby JP
// image supplies US-disc kanji), with an outlined pixel fallback for absent
// glyphs. menu_jp_disc can name that image explicitly or disable discovery.
int fallbackFontCode(uint32_t codepoint);
int fontCode(uint32_t codepoint);
// Optional indices: the compact dialogue plane (13 rows of advance bytes)
// for the glyph pack, preserving places where ink and outline overlap.
bool fontGlyph(int code, uint8_t pixels[13][14], int* advance, uint8_t* indices = nullptr);

// The text colours (fontPalettes, main's data): body and outline, 15-bit.
void fontColors(uint16_t* body, uint16_t* outline);

// The game's 15-bit colour as RGBA (alpha as for Image).
uint32_t rgba(uint16_t c, bool semi);

// File `file` (from 1) of directory `dir` of the disc in the drive (with none
// in it: of load's image), whole sectors; nullptr if there is none. Freed
// with free().
uint8_t* readDiscFile(int dir, int file, int* size);

} // namespace assets

#endif
