#ifndef PORT_EXTRAS_FILES_H
#define PORT_EXTRAS_FILES_H

/*
 * What a file from the disc is, and the formats the asset browser opens
 * (files.c). docs/ASSETS.md has the formats and the file map.
 */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    XG_KIND_UNKNOWN,
    XG_KIND_EMPTY,
    XG_KIND_TIM,      /* a TIM picture */
    XG_KIND_LZSS,     /* an LZSS stream (the decoder's walk checks out) */
    XG_KIND_BUNDLE,   /* an offset bundle (doPointerRelocation's table) */
    XG_KIND_TEXTURES, /* packed VRAM uploads (uploadTextureToVram) */
    XG_KIND_MODEL,    /* a model archive (fieldModelRelocation) */
    XG_KIND_WDS,      /* sample bank */
    XG_KIND_SMDS,     /* music score */
    XG_KIND_SEDS,     /* sound effect bank */
    XG_KIND_EXE,      /* a PS-X EXE */
    XG_KIND_TIMS,     /* TIM pictures back to back (a picture pack) */
    XG_KIND_COUNT
} XgKind;

const char* xgKindName(XgKind k);

/* The kind from the bytes alone. */
XgKind xgIdentify(const uint8_t* data, int size);

/* What docs/ASSETS.md's file map says is at directory dir, file file (from
 * 1) of a disc (1 or 2), in `out`; "" if it says nothing. */
const char* xgKnownLocation(int disc, int dir, int file, char* out, int outSize);

/* ---- LZSS ---------------------------------------------------------------------------- */

/* The stream's decompressed size if `data` is one, checked by walking it
 * without writing (every reference inside the output, the input not run
 * past its end by more than the padding): -1 if not. *used: input bytes. */
int xgLzssCheck(const uint8_t* data, int size, int* used);

/* Decompress with the game's own decoder (lzss.c decompress, in a sandbox:
 * sandbox.h) after xgLzssCheck; malloc'd, NULL if it is no stream. */
uint8_t* xgLzssDecompress(const uint8_t* data, int size, int* outSize);

/* The same two for a caller that may not hold the padding: `room` is how many
 * bytes it holds after `size`, taken as 0 to 16. The check's walk and its
 * limits are the same, but a byte from size + room on counts as 0 and is not
 * read; the decoder gets the first `size` bytes, then zeros. The two above
 * are these with room 16: their data must go on for 16 bytes after `size`. */
int xgLzssCheckIn(const uint8_t* data, int size, int room, int* used);
uint8_t* xgLzssDecompressIn(const uint8_t* data, int size, int room, int* outSize);

/* ---- offset bundles ---------------------------------------------------------------------- */

/* A bundle: u32 count, count u32 offsets from its start (and a u32 end
 * offset after them when offset[0] == 4 * count + 8). Members run from their
 * offset to the next one's (the last to the end offset or the data's end).
 * 0 if `data` is none. */
typedef struct {
    int count;
    int hasEnd;
    int end;
} XgBundle;
int xgBundleParse(const uint8_t* data, int size, XgBundle* out);
int xgBundleMember(const uint8_t* data, int size, const XgBundle* b, int i, int* memberSize); /* offset, -1 */

/* The game's relocation of a bundle's table (pc_convert.h pcRelocTable, the
 * PC's doPointerRelocation) in a sandbox: 1 when each native pointer is the
 * table's offset from the bundle's start. */
int xgBundleCheckRelocation(const uint8_t* data, int size);

/* ---- TIM ---------------------------------------------------------------------------------- */

typedef struct {
    int bpp;                 /* 4, 8, 16 or 24 */
    int hasClut;
    int clutX, clutY, clutW, clutH; /* VRAM halfwords */
    const uint16_t* clut;
    int imgX, imgY, imgW, imgH;     /* VRAM halfwords */
    int width;               /* pixels */
    const uint8_t* pixels;
    int size;                /* bytes the TIM takes */
} XgTim;

int xgTimParse(const uint8_t* data, int size, XgTim* out); /* 0 if not a TIM */
/* TIMs back to back from the start: how many, their offsets into at[] (up
 * to max of them). */
int xgTimRun(const uint8_t* data, int size, int* at, int max);

/* What a TIM uploads: its CLUT block's and its picture block's place in VRAM. */
typedef struct {
    int x, y, w, h; /* VRAM halfwords */
    int pixels;     /* offset of its w * h halfwords in the data */
} XgTimBlock;
/* The blocks of the TIM at offset `at`, the CLUT's first, whatever the bytes
 * say: how many are in out[], each with its pixels inside the data (one whose
 * pixels are not is left out). *next: the offset after the TIM, 0 when it is
 * no TIM or a block's header or length does not fit the data (the blocks up
 * to there are still given, that one too if its pixels fit). */
int xgTimBlocks(const uint8_t* data, int size, uint32_t at, XgTimBlock out[2], int* next);

int xgTimClutCount(const XgTim* t);                        /* CLUTs in its CLUT block (0: none) */
/* The picture through CLUT `clut` as RGBA (width x imgH): 5-bit channels
 * widened as c << 3 | c >> 2; texel value 0 transparent (alpha 0) when
 * zeroClear, as the GPU draws it; without a CLUT, 4/8-bit as grey. */
void xgTimDecode(const XgTim* t, int clut, int zeroClear, uint32_t* rgba);
/* The CLUT word (GP0's) of CLUT `clut` at the TIM's own VRAM place. */
uint16_t xgTimClutWord(const XgTim* t, int clut);

/* ---- packed VRAM uploads and models ----------------------------------------------------------- */

/* uploadTextureToVram's format: count, offsets, then {tag 0x1100/0x1101, x0,
 * y0, x1, y1, w, h, pixels} records. Returns the record count, 0 if not. */
int xgTexturesCheck(const uint8_t* data, int size);

/* uploadNpcSpriteSheet's format, a sheet at offset `at` of the data: u32 page
 * count, a signed 32-bit offset per page from the sheet's start, and each page
 * u16 w, u16 h, w * h halfwords of pixels. Returns the page count, 0 when it is
 * not 1 to 16 or the table or a page does not lie inside the data. */
int xgSheetCheck(const uint8_t* data, int size, int at);

/* A model archive: u32 part count, u32 flags (bit 0 relocated), 8 zero
 * bytes, 0x38-byte parts whose offsets stay inside. Returns the parts, 0. */
int xgModelCheck(const uint8_t* data, int size);

/* A model archive's part count, before fieldModelRelocation (pcConvertModel)
 * walks its parts: 1 to 4096, not relocated yet, the 8 zero bytes zero (the
 * native model's place) and every part's 0x38 bytes inside the data; 0 if
 * not. What the parts point at is not checked (xgModelConvertible). */
int xgModelParts(const uint8_t* data, int size);

/* xgModelParts' count when what pcConvertModel walks from each part lies inside
 * the data too, 0 if not: its mesh blocks, one after another (u8 type below 17,
 * s16 count of 0 or more at 2, 8 bytes a primitive after the 4-byte header), and
 * its dynamic-vertex table, unless its offset is 0 (s32 count of 0 or more, then
 * count + 1 entries of 12 bytes). Not checked: what those entries hold
 * (xgModelMorphsInside), where the vertices and the display list lie
 * (xgModelPartInside), and which vertices and normals the primitives name
 * (xgModelIndicesInside). */
int xgModelConvertible(const uint8_t* data, int size);

/* Whether the lists of a part's dynamic-vertex table can be followed, for an
 * archive xgModelConvertible accepts and a part below its count. Each entry is
 * an s32 count of 0 or more and the u32 offsets, from the archive's start, of
 * its positions and its normals: that many records of 8 bytes, the vertex index
 * an s16 at 6 (the normals' only when the part's flags have bit 0x10); the last
 * entry's positions are bare s16 indices. 1 when every list lies inside the data
 * and every index is below the part's vertex count (an entry of count 0 has no
 * lists, whatever its offsets), or when the part has no table; 0 if not. */
int xgModelMorphsInside(const uint8_t* data, int size, int part);

/* Whether a part's vertices and display list can be read from a copy of the data
 * (xgSandboxCopy's, 16 zero bytes longer), for an archive xgModelConvertible
 * accepts and a part below its count. The vertices are 8 bytes each. The list is
 * walked as initModel2 does, one primitive of the mesh blocks after another: 4
 * bytes for an even type, 8 for an odd one up to 7, 12 for an odd one from 9; an
 * odd type first skips each 4-byte word whose byte 3 is 0xC4 or 0xC8 (a texture
 * page, a CLUT). 1 when both end by the copy's end, 0 if not; a part without
 * vertices has none outside, whatever their offset, and type 16 moves on by 4
 * bytes but reads none. Which vertices and normals the primitives name is
 * xgModelIndicesInside's to check. */
int xgModelPartInside(const uint8_t* data, int size, int part);

/* Whether the vertices and normals a part's primitives name can be read from a copy
 * of the data (xgSandboxCopy's, 16 zero bytes longer), for an archive
 * xgModelConvertible accepts and a part below its count. A primitive starts with a
 * u16 index for each corner, 4 in types 8 to 15 and 3 in the others (the fourth is
 * not read there). 1 when each is below 0x8000 (the set-up reads an s16) and its
 * vertex, 8 bytes, ends by the copy's end, and its normal too in the types that read
 * normals (those with bit 1, and 16); 0 if not. A part without primitives names none,
 * whatever its offsets. The part's vertex count is not looked at. The render loops
 * take the second index's low 13 bits alone; all of it counts here. Not checked: the
 * vertices those loops load ahead, for the 8 bytes after a block's last primitive
 * (even in a block of none), and don't draw. */
int xgModelIndicesInside(const uint8_t* data, int size, int part);

/* A Gear's animation file, before pcConvertMechaData2 follows its tables, each
 * a u32 count and count u32 offsets from the table's start: the file's own (2
 * or more), the animations' (1 or more) and the sound's at its first two
 * offsets, the keyframes' at the animations' first. 1 when all four lie inside
 * the data (an empty one may start at its end), 0 if not. */
int xgMechaAnimCheck(const uint8_t* data, int size);

/* Whether the Gear code can start program `id` (from 0) of a model's own
 * animation file: one xgMechaAnimCheck accepts whose animations' table holds
 * that program after its keyframe slot. An id equal to the number of programs
 * can be fine too: the game then takes the word after the table, the count of
 * the sound's (pcConvertMechaData2 puts it there), for the program's address,
 * and with no sounds that is no program: the model stays at rest. 1 when so, 0
 * if not or when id is below 0. Where the program lies is not checked. The game
 * looks for the ids from 0x50 on in the extra file, not here. */
int xgMechaProgramThere(const uint8_t* data, int size, int id);

/* Whether the Gear loaders, which start program 0, can take the file as a
 * model's own (xgMechaProgramThere for that program): one xgMechaAnimCheck
 * accepts whose animations' table holds a program after its keyframe slot (a
 * count above 1), or whose sound's table is empty (the loaders then find no
 * program, and the model stays at rest). 1 when so, 0 if not. A file of extra
 * keyframes needs no program: xgMechaAnimCheck alone is for those. Where the
 * programs lie is not checked. */
int xgMechaAnimStarts(const uint8_t* data, int size);

/* A Gear's model bundle, before pcConvertMechaData1 follows its tables and the
 * Gear loaders copy its models: a table as above of 4 or more, the offsets of
 * the textures, the models, the bones and the gear table (1 or more, its first
 * the parameters'). 1 when both tables, the parameters and the textures' and
 * bones' offsets lie inside the data, and the models, up to the bones, are an
 * archive of no parts or one xgModelConvertible accepts (its parts, their mesh
 * blocks and their dynamic-vertex tables end by the bones); 0 if not. Where the
 * archive's vertices, normals and display lists lie, and what they, the
 * dynamic-vertex entries, the textures, the bones (xgMechaBoneCount) and the
 * gear table's other entries hold, is not checked. */
int xgMechaModelCheck(const uint8_t* data, int size);

/* The bones of a bundle xgMechaModelCheck accepts, as the Gear loaders count
 * them: entries of 4 bytes, a u16 geometry id first, up to the first id that is
 * neither below the archive's part count nor 0xFFFF (a bone without geometry).
 * 0 when there are none, or when the data stops before that id (in a bundle of
 * no parts the data's end ends the table too): the loaders would have no
 * skeleton, or take the bytes after the data for bones. The parents are not
 * checked. */
int xgMechaBoneCount(const uint8_t* data, int size);

/* A Battling fighter's file, before loadBattlingSkeleton follows its bones and
 * its model archive: a header of 0x28 bytes whose u32s at 0 (the skeleton) and 4
 * (the model archive) are addresses (0, for none, is refused) for a load at the
 * address at 0x1C. The skeleton is a u32 count and that many bones of 16 bytes, an
 * s16 parent at 0 (-1: the root) and an s16 part of the archive at 2 (-1: none).
 * 1 when the header and the bones, 1 to 255, lie inside the data,
 * xgModelConvertible accepts the archive (from its offset to the data's end),
 * every parent is an earlier bone or -1 and every part is one of the archive's or
 * -1; 0 if not. Not checked: the texture block, the animation table and its
 * records and keys, the header's other addresses, what xgModelConvertible leaves
 * out (where a part's vertices, normals and display list lie among it), and
 * whether the bones share bytes with the archive's header, which the loader
 * writes to before it reads them. */
int xgBattlingSkeletonCheck(const uint8_t* data, int size);

/* A Battling fighter's file, before relocateBattlingDataFile uploads its texture
 * block: the u32 at 0xC of the 0x28-byte header is the block's address (0: none)
 * for a load at the address at 0x1C. The block is xgTexturesCheck's format, walked
 * here as uploadTextureToVram does, which takes no size: an s32 count (0 or less:
 * no records), 4 bytes a record, then the records one after another, up to the
 * first whose tag is neither 0x1100 nor 0x1101. A picture is w * h halfwords, its
 * s16 sizes limited to 0 to 1024 and 0 to 512 as LoadImage limits them, and the
 * next record follows it. 1 when the header and all that walk reads lie inside the
 * data (the block, or a record, may start at its end: xgSandboxCopy's zero bytes
 * hold none), 0 if not. Not checked: the offsets after the count and where in VRAM
 * the pictures go (the game follows neither into the data), the skeleton and the
 * model archive (xgBattlingSkeletonCheck), and the animation table, its records
 * and keys. */
int xgBattlingTextureCheck(const uint8_t* data, int size);

/* Whether initBattlingAnim can follow animation i of a Battling fighter's file, for
 * a file whose skeleton and animation table lie inside the data and an i from 0 to
 * below the table's count. The table, at the address at 8 of the 0x28-byte header
 * for a load at the address at 0x1C, is a u32 count and that many addresses (0: no
 * animation). An animation is an 8-byte header, its s16 counts of channels at 4 and
 * of tracks at 6, then a record of 4 bytes for each channel and each track: a u8
 * type at 0 (its low 7 bits: 3 to 5 a bone's rotation, 6 to 8 its position), a u8
 * bone at 1 and a u16 at 2. 1 when there is no animation, or when both counts are 0
 * or more, the header and the records lie inside the data, every type is 3 to 8 and
 * every bone is one of the skeleton's; 0 if not. Not checked: the frame count (the
 * s16 at 0), the key bytes a track's u16 leads to (xgBattlingKeysCheck), and whether
 * the animation shares bytes with the table or the model archive, which the viewer
 * and the loader write to before the game reads it. */
int xgBattlingAnimCheck(const uint8_t* data, int size, int i);

/* Whether the key bytes of animation i of a Battling fighter's file end by the end of
 * a copy of the data (xgSandboxCopy's, 16 zero bytes longer), for a file whose
 * animation table lies inside the data and an i from 0 to below the table's count. A
 * track's keys start at the animation plus the u16 at 2 of its record, and are walked
 * as advanceBattlingAnim does, once for each frame of the s16 count at 0 (0 or less:
 * none are read): a frame reads one byte, a second one after 0xC0 to 0xFF, and after
 * 0x80 to 0xBF the next (byte & 0x3F) frames read nothing. 1 when there is no
 * animation, or when its header and records lie inside the data and every byte so
 * read lies inside the copy: keys that run on into the zero bytes play the same each
 * time. 0 if not. Not checked: the skeleton and the records' types and bones
 * (xgBattlingAnimCheck), what the keys do to a bone, whether they share bytes with
 * the table or the model archive as above, and whether the play keeps to the frame
 * count: updateBattlingGearAnimation counts sixteenths of a frame in an s16, which
 * wraps before an animation of more than 2032 frames is sure to end. */
int xgBattlingKeysCheck(const uint8_t* data, int size, int i);

/* ---- world map archives ------------------------------------------------------------------- */

/* Where the text bank and the four exit lists of a world map archive (decompressed) start,
 * from the archive's start. The u32 at 0x1C is the bank's offset and the u32 at 4 the
 * locations'; from the locations' start, the u32 at 4 there is the offset of four u32s, the
 * lists' offsets. 1 when the archive's first 0x30 bytes, the first 8 of the bank and of the
 * locations and the four u32s lie inside the data; 0 if not, and nothing is given. The lists'
 * offsets are added in 32 bits, so one may lead back before the locations. A list whose first
 * exit, 16 bytes, does not lie inside the data is given as `size`. Not checked: where a list
 * ends, what its exits hold, and the bank after its first 8 bytes. */
int xgWorldExitLists(const uint8_t* a, int size, uint32_t* text, uint32_t lists[4]);

/* ---- sound -------------------------------------------------------------------------------- */

/* A WDS's presets (sample start, loop, ADSR...), 0 if not a WDS. */
int xgWdsPresets(const uint8_t* data, int size);
int xgWdsBank(const uint8_t* data, int size);     /* +0x20 */
/* A SEDS's effects, its default WDS bank (+0x16); 0 if not one. */
int xgSedsEffects(const uint8_t* data, int size, int* bank);
/* An SMDS's name (+0x1E offset), "" if none. */
const char* xgSmdsName(const uint8_t* data, int size, char* out, int outSize);

#ifdef __cplusplus
}
#endif

#endif /* PORT_EXTRAS_FILES_H */
