/*
 * Perfect Works Build's movie subtitles (pwsubs.h; PW_FMV_SUBTITLES; docs/pwb/main-menus-world.md section 2).
 *
 * PW's "FMV undub" plays its Japanese-voiced movies (its own files on the image) with English subtitles. Its
 * program blends each subtitle into the movie's decoded slices; the port draws the same subtitle over the
 * movie's picture instead (a decision for the port: so it also shows over a movie pack's pictures), pixel for
 * pixel where PW blends it and with PW's colours and opacities. Our own C from PW's data and from what its
 * program was measured to do; none of its code.
 *
 * PW's data, all read from the player's image as the game left it in memory:
 *   - the pair list in the disc's file table (the game's fatFileTableBuffer, PS1 0x80010004..; the list at
 *     0x80017208, past the table's last entry): u32 pairs {descriptor address, file entry}, a zero address ends
 *     it. The entry is the movie's place in the table (0-based): a movie of a directory starting at entry 0
 *     (the movies' 0x18/0x19) whose file number is n has n - 1.
 *   - a descriptor (16 bytes, in the same table): u32 the subtitle file's number in directory 0x2B, u32 the
 *     first event's address, u32 the address past the last, u32 PW's load address (meaningless here).
 *   - an event (24 bytes): u32 its bitmap's offset in the file; u16 B, the bytes of one 16-pixel column; u16
 *     where drawing starts in a slice's pixels (row x 48: 16 pixels of 3 bytes a row); u16 (unused); u16 first
 *     slice, u16 end slice (16-pixel columns of the movie's VRAM from x 0); u16 (unused); u16 first frame, u16
 *     end frame (the movie's frame numbers, the end not included); two u16 copies.
 *   - the subtitle file (2B/NN): 16 palette entries {c0, c1, c2, a} (a picture's B, G, R and its opacity out
 *     of 128: 0 leaves the movie, 128 covers it), then each event's bitmap: for each of its columns B bytes, row
 *     by row 8 bytes of 16 pixels, 4 bits each, the low nibble the left pixel.
 * One event shows at a time, the first in the list whose end frame is past the frame (the events are in time
 * order), from its first frame. PW starts on any lookup of a movie in the list, keeps the event cursor and
 * counts the frames it uploads from the first; the port asks the frame's own number of the player at each
 * frame it completes, which is the same count while no frame is skipped (and the same again after a load or a
 * rewind). A PW image whose tables do not read as above shows no subtitles.
 */

#include "pwsubs.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cd/cd.h"
#include "common.h"
#include "gpu/gpu_internal.h"
#include "pc_perfectworks.h"
#include "pc_pwrules.h"

extern u8* fatFileTableBuffer;
extern u16* fatDirectoryTableBuffer;

#define TABLE_ADDRESS 0x80010004u /* the file table in the PS1's memory: PW's addresses point into it */
#define TABLE_BYTES 0x8000u
#define PAIRS_ADDRESS 0x80017208u
#define AREA_START 0x80017200u /* PW's runtime words and tables, past the table's entries */
#define AREA_END 0x80018000u
#define MAX_PAIRS 64
#define MAX_EVENTS 256
#define SUBTITLE_DIRECTORY 0x2B
#define MAX_FILE (1 << 20)
#define MAX_SIZE 320 /* an event's width and height in pixels, at most */

typedef struct {
    uint32_t bitmap;
    unsigned column, start, firstSlice, endSlice, firstFrame, endFrame;
} Event;

/* The subtitle file read last (host: a cache of the disc's file). */
static struct {
    int lba, size;
    uint8_t* bytes;
    unsigned generation;
} file;

/* The last two frames the player completed (its two buffers), and the event each shows: rebuilt at each frame,
 * so nothing to keep across a load. */
typedef struct {
    int valid;
    int y0, y1;          /* the frame's rows in VRAM */
    int x0, x1;          /* ... and its halfwords */
    int shows;           /* an event shows on it */
    Event event;
    unsigned generation; /* of the file the event is in */
} Frame;
static Frame frames[2];
static int nextFrame, subtitled;
static int logged = -1; /* the subtitle last named in the log */

/* The event decoded for the overlay (pwSubsPicture): RGBA of the last event asked for. */
static struct {
    unsigned generation;
    Event event;
    int w, h;
    uint8_t* rgba;
} picture;

static uint32_t le32(const uint8_t* p) {
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static unsigned le16(const uint8_t* p) {
    return p[0] | (unsigned)p[1] << 8;
}

/* PW's address of `bytes` bytes in the table, as an offset into it; -1 outside PW's area. */
static long areaOffset(uint32_t address, uint32_t bytes) {
    if (address < AREA_START || address >= AREA_END || bytes > AREA_END - address || (address & 3) != 0) {
        return -1;
    }
    return (long)(address - TABLE_ADDRESS);
}

/* The descriptor for table entry `entry`: its file number and events (an offset in the table, a count); 0
 * when the list does not name the entry or does not read as PW's. */
static int descriptorFor(int entry, unsigned* fileNumber, long* events, int* count) {
    const uint8_t* t = fatFileTableBuffer;
    long pairs = areaOffset(PAIRS_ADDRESS, 8);
    if (t == NULL || pairs < 0) return 0;
    for (int i = 0; i < MAX_PAIRS; i++) {
        long at = pairs + 8L * i;
        if ((uint32_t)at + 8 > TABLE_BYTES) return 0;
        uint32_t address = le32(t + at);
        if (address == 0) return 0;
        if ((int)le32(t + at + 4) != entry) continue;
        long d = areaOffset(address, 16);
        if (d < 0) return 0;
        uint32_t first = le32(t + d + 4), end = le32(t + d + 8);
        long e = areaOffset(first, end > first ? end - first : 0);
        if (e < 0 || end <= first || (end - first) % 24 != 0 || (end - first) / 24 > MAX_EVENTS) return 0;
        *fileNumber = le32(t + d);
        *events = e;
        *count = (int)((end - first) / 24);
        return 1;
    }
    return 0;
}

/* The subtitle file `number` of directory 0x2B, read from the disc in the drive; 0 if it cannot be. */
static int readFile(unsigned number) {
    const uint8_t* t = fatFileTableBuffer;
    if (t == NULL || fatDirectoryTableBuffer == NULL || number == 0 || number > 0x1000) return 0;
    long entry = (long)fatDirectoryTableBuffer[SUBTITLE_DIRECTORY] - 1 + (long)number - 1;
    if (fatDirectoryTableBuffer[SUBTITLE_DIRECTORY] == 0 || entry < 0 || (entry + 1) * 7 > (long)TABLE_BYTES) return 0;
    const uint8_t* p = t + entry * 7;
    int lba = p[0] | p[1] << 8 | p[2] << 16;
    int size = (int)le32(p + 3);
    if (size <= 64 || size > MAX_FILE || lba == 0 || lba == 0xFFFFFF) return 0;
    if (file.bytes != NULL && file.lba == lba && file.size == size) return 1;
    uint8_t* bytes = malloc((size_t)size);
    if (bytes == NULL) return 0;
    uint8_t raw[CD_RAW_SECTOR];
    for (int done = 0; done < size; done += 2048) {
        if (!cdReadRawSector(lba + done / 2048, raw) || raw[15] != 2 || (raw[18] & 0x20)) {
            free(bytes);
            return 0;
        }
        memcpy(bytes + done, raw + 24, (size_t)(size - done < 2048 ? size - done : 2048));
    }
    free(file.bytes);
    file.bytes = bytes;
    file.lba = lba;
    file.size = size;
    file.generation++;
    fprintf(stderr, "perfect works: movie subtitles 2B/%02X (%d bytes)\n", number, size);
    return 1;
}

static Event eventAt(long offset) {
    const uint8_t* p = fatFileTableBuffer + offset;
    Event e;
    e.bitmap = le32(p);
    e.column = le16(p + 4);
    e.start = le16(p + 6);
    e.firstSlice = le16(p + 10);
    e.endSlice = le16(p + 12);
    e.firstFrame = le16(p + 16);
    e.endFrame = le16(p + 18);
    return e;
}

/* An event whose bitmap lies inside the file and whose picture fits a movie frame. */
static int eventReads(const Event* e) {
    unsigned columns = e->endSlice > e->firstSlice ? e->endSlice - e->firstSlice : 0;
    return columns > 0 && e->endSlice * 16 <= MAX_SIZE * 2 && e->column > 0 && e->column % 8 == 0 &&
           e->column / 8 <= MAX_SIZE && e->start % 48 == 0 && e->bitmap >= 64 &&
           (uint64_t)e->bitmap + (uint64_t)columns * e->column <= (uint64_t)file.size;
}

void pcPwSubsFrame(s32 fileIndex, s32 directory, s32 frame, s32 x0, s32 y0, s32 x1, s32 y1, s32 rgb24, s32 single) {
    Frame* f = &frames[nextFrame];
    nextFrame ^= 1;
    memset(f, 0, sizeof(*f));
    subtitled = 0;
    if (!pcPerfectWorks(PW_FMV_SUBTITLES) || !rgb24 || single || fatDirectoryTableBuffer == NULL || directory < 0 ||
        directory >= 0x40) {
        return;
    }
    /* PW's movies are the files of a directory that starts at entry 0 (setCurrentDirectory's base) */
    int base = (int)fatDirectoryTableBuffer[directory] - 1;
    unsigned number;
    long events;
    int count;
    if (base > 0 || !descriptorFor(fileIndex - 1, &number, &events, &count) || !readFile(number)) {
        return;
    }
    subtitled = 1;
    f->valid = 1;
    f->x0 = x0;
    f->y0 = y0;
    f->x1 = x1;
    f->y1 = y1;
    int shown = -1;
    for (int i = 0; i < count; i++) {
        Event e = eventAt(events + 24L * i);
        if ((unsigned)frame >= e.endFrame) continue;
        if ((unsigned)frame >= e.firstFrame && eventReads(&e)) {
            f->shows = 1;
            f->event = e;
            f->generation = file.generation;
            shown = i;
        }
        break;
    }
    if (shown != logged) {
        logged = shown;
        if (shown >= 0) {
            fprintf(stderr, "perfect works: movie file %d frame %d: subtitle %d (frames %u-%u)\n", fileIndex, frame,
                    shown, f->event.firstFrame, f->event.endFrame - 1);
        }
    }
}

void pcPwSubsStop(void) {
    memset(frames, 0, sizeof(frames));
    subtitled = 0;
    logged = -1;
}

int pwSubsMovie(void) {
    return subtitled;
}

/* The event's pixels as RGBA, from the file's palette. */
static int decode(const Event* e) {
    if (picture.rgba != NULL && picture.generation == file.generation &&
        !memcmp(&picture.event, e, sizeof(*e))) {
        return 1;
    }
    int columns = (int)(e->endSlice - e->firstSlice), rows = (int)(e->column / 8);
    int w = columns * 16;
    uint8_t* rgba = realloc(picture.rgba, (size_t)w * rows * 4);
    if (rgba == NULL) return 0;
    picture.rgba = rgba;
    picture.w = w;
    picture.h = rows;
    picture.event = *e;
    picture.generation = file.generation;
    const uint8_t* palette = file.bytes;
    for (int c = 0; c < columns; c++) {
        const uint8_t* src = file.bytes + e->bitmap + (size_t)c * e->column;
        for (int y = 0; y < rows; y++) {
            for (int x = 0; x < 16; x++) {
                unsigned index = src[y * 8 + x / 2] >> (x & 1) * 4 & 15;
                const uint8_t* entry = palette + index * 4;
                unsigned a = entry[3] > 128 ? 128 : entry[3];
                uint8_t* out = rgba + ((size_t)y * w + c * 16 + x) * 4;
                out[0] = entry[2]; /* PW blends c2 into a pixel's first byte, red */
                out[1] = entry[1];
                out[2] = entry[0];
                out[3] = (uint8_t)((a * 255 + 64) / 128);
            }
        }
    }
    return 1;
}

int pwSubsPicture(const int dest[4], PwSubsPicture* out) {
    const GpuDisplay* d = gpuDisplay();
    if (!subtitled || d == NULL || !d->rgb24 || !d->enabled || d->w <= 0 || d->h <= 0 || dest[2] <= 0 ||
        dest[3] <= 0) {
        return 0;
    }
    /* The frame the display shows: the one whose rows hold the display area's middle row. */
    int middle = d->y + d->h / 2;
    const Frame* f = NULL;
    for (int i = 0; i < 2; i++) {
        if (frames[i].valid && middle >= frames[i].y0 && middle < frames[i].y1 && d->x >= frames[i].x0 &&
            d->x < frames[i].x1) {
            f = &frames[i];
        }
    }
    if (f == NULL || !f->shows || f->generation != file.generation || !decode(&f->event)) {
        return 0;
    }
    /* Where PW blends it: from column firstSlice x 16 of VRAM's 24-bit pixels, from row start / 48 of the
     * frame; in the display area's pixels from its own origin. */
    double sx = (double)dest[2] / d->w, sy = (double)dest[3] / d->h;
    int px = (int)f->event.firstSlice * 16 - d->x * 2 / 3;
    int py = f->y0 + (int)(f->event.start / 48) - d->y;
    out->w = picture.w;
    out->h = picture.h;
    out->rgba = picture.rgba;
    out->x = (float)(dest[0] + px * sx);
    out->y = (float)(dest[1] + py * sy);
    out->sx = (float)sx;
    out->sy = (float)sy;
    return 1;
}
