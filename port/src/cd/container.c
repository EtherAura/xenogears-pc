/*
 * Disc images in a container file (cd_internal.h): a .chd, MAME's compressed CD image (the file `chdman createcd`
 * writes from a cue sheet), read with libchdr (port/third_party/libchdr); and a .pbp, a PlayStation disc converted
 * for the PSP's PlayStation emulator, its sectors in deflate blocks, read with puff (port/third_party/puff). disc.c
 * sees each track as a cue sheet's file of whole sectors.
 *
 * A .chd (libchdr's chd.h and cdrom.h): its CD track metadata ("CHT2", or the older "CHTR") gives each track's
 * type, frames, pregap and postgap; the frames follow one another, each track's rounded up to CD_TRACK_PADDING;
 * each frame is CD_FRAME_SIZE bytes, the sector's data (as many bytes as its type keeps) and then its subcode
 * (unused here); a hunk holds hunkbytes / CD_FRAME_SIZE frames. A pregap whose PGTYPE starts with V is stored (its
 * frames are the track's first), any other is not (silence, or empty data sectors, as a cue sheet's PREGAP).
 * Audio is stored with each 16-bit sample's bytes the other way round.
 *
 * A .pbp (the PBP and PSISOIMG0000 layouts as psdevwiki and the converters' own format notes describe them; no
 * converter's or emulator's code): a header ("\0PBP", a version, then eight section offsets, the last DATA.PSAR's).
 * DATA.PSAR is one disc ("PSISOIMG0000") or several ("PSTITLEIMG000000", at 0x200 five offsets from its start,
 * one per disc, 0 for none, each to a PSISOIMG0000). A PSISOIMG0000: at 0x800 the table of contents, entries of
 * 10 bytes (control, 0, point, relative MSF, 0, absolute MSF; BCD): point A2 the lead-out, points 01-99 each
 * track's INDEX 01; at 0x4000 an index of 32-byte entries, one per block (offset from 0x100000, then the length,
 * 16 bits); at 0x100000 the blocks, each 16 raw 2352-byte sectors (0x9300 bytes), raw deflate (RFC 1951, no zlib
 * header) or, at that whole length, stored. A PlayStation Store copy is encrypted: its table of contents does
 * not read, and it is refused.
 */

#define _FILE_OFFSET_BITS 64
#define _POSIX_C_SOURCE 200809L

#include "cd_internal.h"
#include "../system/l10n.h" /* N_: the reasons, translated where they are shown (setup.c) */

#include "../../third_party/libchdr/include/libchdr/cdrom.h"
#include "../../third_party/libchdr/include/libchdr/chd.h"
#include "../../third_party/puff/puff.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define fseek64 _fseeki64
#define ftell64 _ftelli64
#else
#define fseek64 fseeko
#define ftell64 ftello
#endif

enum { MAX_TRACKS = 99, PBP_DISCS = 5, PBP_BLOCK_SECTORS = 16, PBP_BLOCK = PBP_BLOCK_SECTORS * CD_RAW_SECTOR };

struct CdContainer {
    FILE* fp;
    int kind;
    int discs; /* in the file: a .pbp of several, 2 to 5; else 1 */
    CdContainerTrack tracks[MAX_TRACKS];
    int first[MAX_TRACKS]; /* .chd: each track's first frame; .pbp: its first sector */
    int trackCount;
    /* .chd */
    chd_file* chd;
    int framesPerHunk;
    uint8_t* hunk;
    int hunkAt; /* the hunk in `hunk`, or -1 */
    /* .pbp */
    int64_t blocksAt;  /* this disc's PSISOIMG0000 + 0x100000 in the file */
    uint8_t* index;    /* its block index, 32 bytes per block */
    int blockCount;
    int64_t fileBytes;
    uint8_t* packed;   /* a block as stored */
    uint8_t* block;    /* the block in it, inflated */
    int blockAt;       /* the block in `block`, or -1 */
};

static void say(char* why, size_t size, const char* fmt, ...) {
    if (why == NULL || size == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(why, size, fmt, ap);
    va_end(ap);
}

static int readAt(FILE* fp, int64_t at, void* out, size_t bytes) {
    return fseek64(fp, at, SEEK_SET) == 0 && fread(out, bytes, 1, fp) == 1;
}

static uint32_t le32(const uint8_t* p) {
    return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

int cdContainerKind(FILE* fp) {
    uint8_t magic[8];
    if (fp == NULL || !readAt(fp, 0, magic, sizeof magic)) return CD_CONTAINER_NONE;
    if (memcmp(magic, "MComprHD", 8) == 0) return CD_CONTAINER_CHD;
    if (memcmp(magic, "\0PBP", 4) == 0) return CD_CONTAINER_PBP;
    return CD_CONTAINER_NONE;
}

/* ---- .chd ---- */

/* A track type's bytes kept per frame (chdman's names), and whether it is audio; 0: one the port does not read. */
static int chdTypeBytes(const char* type, int* audio) {
    static const struct { const char* name; int bytes; } types[] = {
        {"MODE1", 2048}, {"MODE1_RAW", CD_RAW_SECTOR}, {"MODE2", 2336}, {"MODE2_FORM1", 2048},
        {"MODE2_FORM_MIX", 2336}, {"MODE2_RAW", CD_RAW_SECTOR}, {"AUDIO", CD_RAW_SECTOR}};
    *audio = strcmp(type, "AUDIO") == 0;
    for (size_t i = 0; i < sizeof types / sizeof types[0]; i++) {
        if (strcmp(type, types[i].name) == 0) return types[i].bytes;
    }
    return 0;
}

/* Why chd_open_file did not open a .chd, no more than its error proves; NULL for one it does not give here. */
static const char* chdReason(chd_error err) {
    switch (err) {
    case CHDERR_INVALID_FILE: /* the header or the map of the hunks: past the file's end, or values that cannot be */
    case CHDERR_INVALID_DATA:
    case CHDERR_READ_ERROR:
    case CHDERR_DECOMPRESSION_ERROR: /* the map; also an LZMA or Zstandard decoder that got no memory */
        return N_("the .chd cannot be read (it may be damaged or incomplete): copy it again, or make a new one with "
                  "chdman createcd");
    case CHDERR_REQUIRES_PARENT:
        return N_("the .chd was made as the difference from another .chd (its parent) and cannot be used alone: make "
                  "a complete one with chdman createcd");
    case CHDERR_UNSUPPORTED_VERSION:
    case CHDERR_UNSUPPORTED_FORMAT: /* a compression */
        return N_("the .chd is of a version or compression the port does not read: make it again with a current "
                  "chdman createcd");
    case CHDERR_CODEC_ERROR: /* a CD or FLAC decoder's, of the hunks' size alone */
        return N_("the .chd's hunks are not whole CD frames");
    case CHDERR_OUT_OF_MEMORY:
        return N_("out of memory opening the .chd");
    default:
        return NULL;
    }
}

static int chdOpen(CdContainer* c, char* why, size_t size) {
    chd_error err = chd_open_file(c->fp, CHD_OPEN_READ, NULL, &c->chd);
    if (err != CHDERR_NONE) {
        const char* reason = chdReason(err);
        c->chd = NULL;
        if (reason != NULL) say(why, size, "%s", reason);
        else say(why, size, "the .chd cannot be read (%s)", chd_error_string(err));
        return 0;
    }
    const chd_header* h = chd_get_header(c->chd);
    char meta[256];
    uint32_t got = 0;
    if (chd_get_metadata(c->chd, GDROM_TRACK_METADATA_TAG, 0, meta, sizeof meta, &got, NULL, NULL) == CHDERR_NONE ||
        chd_get_metadata(c->chd, GDROM_OLD_METADATA_TAG, 0, meta, sizeof meta, &got, NULL, NULL) == CHDERR_NONE) {
        say(why, size, N_("the .chd is a GD-ROM, not a PlayStation CD"));
        return 0;
    }
    uint32_t tag = CDROM_TRACK_METADATA2_TAG;
    if (chd_get_metadata(c->chd, tag, 0, meta, sizeof meta, &got, NULL, NULL) != CHDERR_NONE) {
        tag = CDROM_TRACK_METADATA_TAG;
        if (chd_get_metadata(c->chd, tag, 0, meta, sizeof meta, &got, NULL, NULL) != CHDERR_NONE) {
            say(why, size, N_("the .chd holds no CD (a hard disk's or a DVD's image: make one with chdman createcd)"));
            return 0;
        }
    }
    if (h == NULL || h->hunkbytes == 0 || h->hunkbytes % CD_FRAME_SIZE != 0 || h->hunkbytes > (1u << 24)) {
        say(why, size, N_("the .chd's hunks are not whole CD frames"));
        return 0;
    }
    c->framesPerHunk = (int)(h->hunkbytes / CD_FRAME_SIZE);
    c->hunk = malloc(h->hunkbytes);
    if (c->hunk == NULL) {
        say(why, size, N_("out of memory opening the .chd"));
        return 0;
    }
    c->hunkAt = -1;
    int64_t frame = 0, frames = (int64_t)h->totalhunks * c->framesPerHunk;
    for (uint32_t i = 0; i < MAX_TRACKS; i++) {
        memset(meta, 0, sizeof meta);
        if (chd_get_metadata(c->chd, tag, i, meta, sizeof meta - 1, &got, NULL, NULL) != CHDERR_NONE) break;
        int number = 0, count = 0, pregap = 0, postgap = 0;
        char type[32] = "", sub[32] = "", pgType[32] = "", pgSub[32] = "";
        int fields = tag == CDROM_TRACK_METADATA2_TAG
                         ? sscanf(meta, "TRACK:%d TYPE:%31s SUBTYPE:%31s FRAMES:%d PREGAP:%d PGTYPE:%31s PGSUB:%31s "
                                  "POSTGAP:%d", &number, type, sub, &count, &pregap, pgType, pgSub, &postgap)
                         : sscanf(meta, "TRACK:%d TYPE:%31s SUBTYPE:%31s FRAMES:%d", &number, type, sub, &count);
        if (fields != (tag == CDROM_TRACK_METADATA2_TAG ? 8 : 4) || number < 1 || number > 99 || count <= 0 ||
            pregap < 0 || postgap < 0 || pregap > 0x100000 || postgap > 0x100000) {
            say(why, size, "the .chd's track %u says nothing usable (%s)", i + 1, meta);
            return 0;
        }
        CdContainerTrack* t = &c->tracks[c->trackCount];
        t->number = number;
        t->sectorBytes = chdTypeBytes(type, &t->audio);
        if (t->sectorBytes == 0) {
            say(why, size, "the .chd's track %d is of type %s, which the port does not read", number, type);
            return 0;
        }
        t->sectors = count;
        t->pregap = pregap;
        t->pregapStored = pgType[0] == 'V';
        t->postgap = postgap;
        if (t->pregapStored && pregap > count) {
            say(why, size, "the .chd's track %d keeps a pregap longer than itself", number);
            return 0;
        }
        c->first[c->trackCount++] = (int)frame;
        frame += count + (CD_TRACK_PADDING - count % CD_TRACK_PADDING) % CD_TRACK_PADDING;
        if (frame > frames + CD_TRACK_PADDING || frame > 0x7FFFFFFF) {
            say(why, size, N_("the .chd's tracks run past its end"));
            return 0;
        }
    }
    if (c->trackCount == 0) {
        say(why, size, N_("the .chd has no tracks"));
        return 0;
    }
    return 1;
}

static int chdRead(CdContainer* c, int track, int sector, uint8_t* out) {
    const CdContainerTrack* t = &c->tracks[track];
    int64_t frame = (int64_t)c->first[track] + sector;
    int hunk = (int)(frame / c->framesPerHunk);
    if (hunk != c->hunkAt) {
        c->hunkAt = -1;
        if (chd_read(c->chd, (uint32_t)hunk, c->hunk) != CHDERR_NONE) return 0;
        c->hunkAt = hunk;
    }
    const uint8_t* data = c->hunk + (size_t)(frame % c->framesPerHunk) * CD_FRAME_SIZE;
    if (t->audio) {
        for (int i = 0; i < t->sectorBytes; i += 2) {
            out[i] = data[i + 1];
            out[i + 1] = data[i];
        }
    } else {
        memcpy(out, data, (size_t)t->sectorBytes);
    }
    return 1;
}

/* ---- .pbp ---- */

static int bcd(uint8_t v) {
    return (v >> 4) <= 9 && (v & 15) <= 9 ? (v >> 4) * 10 + (v & 15) : -1;
}

/* An absolute MSF (BCD) as an LBA: MSF 00:02:00 is LBA 0. -1 if it is not BCD. */
static int msfLba(const uint8_t* msf) {
    int m = bcd(msf[0]), s = bcd(msf[1]), f = bcd(msf[2]);
    if (m < 0 || s < 0 || f < 0 || s > 59 || f > 74) return -1;
    return (m * 60 + s) * 75 + f - 150;
}

static int pbpOpen(CdContainer* c, int disc, char* why, size_t size) {
    uint8_t head[0x28];
    if (fseek64(c->fp, 0, SEEK_END) != 0 || (c->fileBytes = ftell64(c->fp)) <= 0 ||
        !readAt(c->fp, 0, head, sizeof head)) {
        say(why, size, N_("the .pbp cannot be read"));
        return 0;
    }
    int64_t psar = le32(head + 0x24);
    uint8_t magic[16];
    if (psar <= 0 || psar + (int64_t)sizeof magic > c->fileBytes || !readAt(c->fp, psar, magic, sizeof magic)) {
        say(why, size, N_("the .pbp holds no PlayStation disc"));
        return 0;
    }
    int64_t iso = psar;
    c->discs = 1;
    if (memcmp(magic, "PSTITLEIMG000000", 16) == 0) {
        uint8_t offsets[PBP_DISCS * 4];
        if (!readAt(c->fp, psar + 0x200, offsets, sizeof offsets)) {
            say(why, size, N_("the .pbp's list of discs cannot be read"));
            return 0;
        }
        int count = 0;
        iso = 0;
        for (int i = 0; i < PBP_DISCS; i++) {
            uint32_t at = le32(offsets + 4 * i);
            if (at == 0) continue;
            if (++count == disc) iso = psar + at;
        }
        c->discs = count;
        if (count == 0 || iso == 0) {
            say(why, size, count == 0 ? N_("the .pbp lists no discs") : "the .pbp holds %d discs, not a disc %d",
                count, disc);
            return 0;
        }
        if (!readAt(c->fp, iso, magic, sizeof magic)) magic[0] = 0;
    } else if (disc != 1) {
        say(why, size, "the .pbp holds one disc, not a disc %d", disc);
        return 0;
    }
    if (memcmp(magic, "PSISOIMG0000", 12) != 0) {
        say(why, size, N_("the .pbp holds no PlayStation disc (a PSP game, or a kind of .pbp the port does not read)"));
        return 0;
    }
    uint8_t toc[0x3FC];
    if (iso + 0x100000 > c->fileBytes || !readAt(c->fp, iso + 0x800, toc, sizeof toc)) {
        say(why, size, N_("the .pbp's disc is cut short"));
        return 0;
    }
    /* The table of contents: the lead-out and each track. A PlayStation Store copy is encrypted here. */
    int leadOut = -1, starts[MAX_TRACKS], audio[MAX_TRACKS], numbers[MAX_TRACKS], count = 0, bad = 0;
    for (int i = 0; i + 10 <= (int)sizeof toc; i += 10) {
        const uint8_t* e = toc + i;
        if (e[2] == 0) break;
        if (e[2] == 0xA2) {
            leadOut = msfLba(e + 7);
        } else if (e[2] != 0xA0 && e[2] != 0xA1) {
            int number = bcd(e[2]), lba = msfLba(e + 7);
            if (number < 1 || lba < 0 || count == MAX_TRACKS || (count > 0 && lba <= starts[count - 1])) {
                bad = 1;
                break;
            }
            numbers[count] = number;
            starts[count] = lba;
            audio[count++] = (e[0] & 0x40) == 0;
        }
    }
    if (bad || count == 0 || starts[0] != 0 || leadOut <= starts[count - 1]) {
        say(why, size, N_("the .pbp's disc is encrypted (a PlayStation Store copy) or damaged: make a .cue/.bin image "
                          "of your disc instead"));
        return 0;
    }
    c->blockCount = (leadOut + PBP_BLOCK_SECTORS - 1) / PBP_BLOCK_SECTORS;
    if (c->blockCount > (0x100000 - 0x4000) / 32) {
        say(why, size, N_("the .pbp's disc is larger than its index"));
        return 0;
    }
    c->index = malloc((size_t)c->blockCount * 32);
    c->packed = malloc(PBP_BLOCK + 0x100);
    c->block = malloc(PBP_BLOCK);
    if (c->index == NULL || c->packed == NULL || c->block == NULL) {
        say(why, size, N_("out of memory opening the .pbp"));
        return 0;
    }
    if (!readAt(c->fp, iso + 0x4000, c->index, (size_t)c->blockCount * 32)) {
        say(why, size, N_("the .pbp's block index cannot be read"));
        return 0;
    }
    c->blocksAt = iso + 0x100000;
    c->blockAt = -1;
    const uint8_t* last = c->index + (size_t)(c->blockCount - 1) * 32;
    if (c->blocksAt + le32(last) + (last[4] | last[5] << 8) > c->fileBytes) {
        say(why, size, N_("the .pbp's disc is cut short"));
        return 0;
    }
    for (int i = 0; i < count; i++) {
        CdContainerTrack* t = &c->tracks[i];
        memset(t, 0, sizeof *t);
        t->number = numbers[i];
        t->audio = audio[i];
        t->sectorBytes = CD_RAW_SECTOR;
        t->sectors = (i + 1 < count ? starts[i + 1] : leadOut) - starts[i];
        c->first[i] = starts[i];
    }
    c->trackCount = count;
    /* Its first block: deflate the converters write, and the sync of a raw sector. */
    uint8_t sector[CD_RAW_SECTOR];
    static const uint8_t sync[12] = {0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0};
    if (!cdContainerRead(c, 0, 0, sector) || memcmp(sector, sync, sizeof sync) != 0) {
        say(why, size, N_("the .pbp's disc does not unpack (encrypted, as a PlayStation Store copy is, or damaged): "
                          "make a .cue/.bin image of your disc instead"));
        return 0;
    }
    return 1;
}

static int pbpRead(CdContainer* c, int track, int sector, uint8_t* out) {
    int at = c->first[track] + sector, block = at / PBP_BLOCK_SECTORS;
    if (block >= c->blockCount) return 0;
    if (block != c->blockAt) {
        c->blockAt = -1;
        const uint8_t* e = c->index + (size_t)block * 32;
        int64_t offset = c->blocksAt + le32(e);
        unsigned long length = (unsigned long)(e[4] | e[5] << 8);
        if (length == 0 || length > PBP_BLOCK + 0x100 || offset + (int64_t)length > c->fileBytes ||
            !readAt(c->fp, offset, c->packed, length))
            return 0;
        if (length == PBP_BLOCK) {
            memcpy(c->block, c->packed, PBP_BLOCK);
        } else {
            unsigned long made = PBP_BLOCK, used = length;
            if (puff(c->block, &made, c->packed, &used) != 0) return 0;
            memset(c->block + made, 0, PBP_BLOCK - made); /* a last block left short */
        }
        c->blockAt = block;
    }
    memcpy(out, c->block + (size_t)(at % PBP_BLOCK_SECTORS) * CD_RAW_SECTOR, CD_RAW_SECTOR);
    return 1;
}

/* ---- either ---- */

CdContainer* cdContainerOpen(FILE* fp, int disc, char* why, size_t size) {
    say(why, size, N_("not a .chd or .pbp disc image"));
    int kind = cdContainerKind(fp);
    if (kind == CD_CONTAINER_NONE) {
        if (fp != NULL) fclose(fp);
        return NULL;
    }
    CdContainer* c = calloc(1, sizeof *c);
    if (c == NULL) {
        say(why, size, N_("out of memory opening the disc image"));
        fclose(fp);
        return NULL;
    }
    c->fp = fp;
    c->kind = kind;
    c->discs = 1;
    int ok;
    if (kind == CD_CONTAINER_CHD) {
        ok = disc == 1 || (say(why, size, "a .chd holds one disc, not a disc %d", disc), 0);
        ok = ok && chdOpen(c, why, size);
    } else {
        ok = pbpOpen(c, disc, why, size);
    }
    if (!ok) {
        cdContainerClose(c);
        return NULL;
    }
    return c;
}

void cdContainerClose(CdContainer* c) {
    if (c == NULL) return;
    if (c->chd != NULL) chd_close(c->chd);
    if (c->fp != NULL) fclose(c->fp);
    free(c->hunk);
    free(c->index);
    free(c->packed);
    free(c->block);
    free(c);
}

int cdContainerKindOf(const CdContainer* c) { return c->kind; }
int cdContainerDiscCount(const CdContainer* c) { return c->discs; }
int cdContainerTrackCount(const CdContainer* c) { return c->trackCount; }
const CdContainerTrack* cdContainerTrack(const CdContainer* c, int i) { return &c->tracks[i]; }

int cdContainerRead(CdContainer* c, int track, int sector, uint8_t* out) {
    if (track < 0 || track >= c->trackCount || sector < 0 || sector >= c->tracks[track].sectors) return 0;
    return c->kind == CD_CONTAINER_CHD ? chdRead(c, track, sector, out) : pbpRead(c, track, sector, out);
}

int cdImagePathDisc(const char* path, char* file, size_t size) {
    size_t n = path != NULL ? strlen(path) : 0;
    size_t at = n;
    while (at > 0 && isdigit((unsigned char)path[at - 1])) at--;
    int disc = 1;
    if (at > 1 && at < n && n - at <= 2 && path[at - 1] == '#') {
        disc = atoi(path + at);
        n = at - 1;
    }
    if (file != NULL && size > 0) snprintf(file, size, "%.*s", (int)(n < size ? n : size - 1), path ? path : "");
    return disc >= 1 && disc <= PBP_DISCS ? disc : 0;
}

int cdImageDiscs(const char* path) {
    FILE* fp = fopen(path, "rb");
    if (fp == NULL) return 0;
    int discs = 1;
    if (cdContainerKind(fp) == CD_CONTAINER_PBP) {
        CdContainer* c = cdContainerOpen(fp, 1, NULL, 0);
        discs = c != NULL ? cdContainerDiscCount(c) : 0;
        cdContainerClose(c);
    } else {
        fclose(fp);
    }
    return discs;
}
