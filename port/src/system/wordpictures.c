/*
 * A Perfect Works Build disc's word pictures, or the release's (perfectworks.h perfectWorksOriginalWords, xg-8w8j5).
 *
 * The menus and the battle draw some words as pictures: sprites of the sprite tables the menu file (10/01, and the
 * world map's copy, 24/26: their third member) and the battle's file (0C/03: its first member) carry, each a list
 * of pieces of a letters' picture. PW redraws some of them ("New Game", "Skills" as "Deathblows", "Abilities", the
 * battle's labels). With the original words chosen, the game's decompression of one of those tables
 * (game/main/lzss.c mallocAndDecompress) gives it with the release's sprite wherever PW's differs, read from the
 * player's own unpatched US disc found beside the discs in use (cd/verify.h cdFindReleaseBeside): none of PW's or
 * the release's data is the port's. The battle's face-button pictures and the attack pages' captions are left to
 * the button pictures' rules (game/battle/pwb_battle.c pwbBattleSprites).
 *
 * A table: u32 sprites, a halfword offset each (from the table's start); a sprite: u32 pieces, 0x1C bytes each.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "main/memory.h"
#include "pc_perfectworks.h"

#include "cd/cd.h"
#include "cd/verify.h"
#include "gametext.h"
#include "perfectworks.h"

enum { MENU, WORLD, BATTLE, TABLES };
static const struct {
    int dir, file, member; /* gametext.h gtImageMember's (the member counted from 1) */
    const char* name;
} tables[TABLES] = {{0x10, 1, 3, "the menu's"}, {0x24, 0x26, 3, "the world map menu's"}, {0xC, 3, 1, "the battle's"}};

/* The battle's sprites the button pictures' rules own (pwb_battle.c): never the release's here. */
static const int battleKept[] = {0, 1, 2, 3, 50, 51, 93, 94, 95, 96};

static struct {
    char swapPaths[2][4096]; /* the discs in use when the release's disc was looked for */
    char path[4096];         /* the release's disc found ("" none) */
    int tried;
    uint8_t* running[TABLES]; /* the disc in use's compressed tables, as the game's source bytes */
    int runningSize[TABLES];
    uint8_t* release[TABLES]; /* the release's, decompressed */
    int releaseSize[TABLES];
} discs[2];

static void forget(int d) {
    for (int t = 0; t < TABLES; t++) {
        free(discs[d].running[t]);
        free(discs[d].release[t]);
        discs[d].running[t] = discs[d].release[t] = NULL;
        discs[d].runningSize[t] = discs[d].releaseSize[t] = 0;
    }
    discs[d].tried = 0;
    discs[d].path[0] = '\0';
}

/* The release's disc `disc` (1 or 2) beside the discs in use, looked for again when those change. */
static int findRelease(int disc) {
    int d = disc - 1;
    for (int which = 0; which < 2 && discs[d].tried; which++) {
        const char* p = cdSwapPath(which);
        if (strcmp(p ? p : "", discs[d].swapPaths[which])) forget(d);
    }
    if (discs[d].tried) return discs[d].path[0] != '\0';
    discs[d].tried = 1;
    for (int which = 0; which < 2; which++) {
        const char* p = cdSwapPath(which);
        snprintf(discs[d].swapPaths[which], sizeof discs[d].swapPaths[which], "%s", p ? p : "");
    }
    for (int which = 0; which < 2 && discs[d].path[0] == '\0'; which++) {
        const char* p = cdSwapPath(which);
        if (p != NULL && p[0] && !cdFindReleaseBeside(p, "US", disc, discs[d].path, sizeof discs[d].path))
            discs[d].path[0] = '\0';
    }
    fprintf(stderr, "words: the original release's Disc %d %s%s\n", disc,
            discs[d].path[0] ? "for its word pictures: " : "not found beside the discs in use: Perfect Works' words",
            discs[d].path);
    if (discs[d].path[0] == '\0') return 0;
    GtImage* running = gtRetailImage(disc);
    char why[256];
    GtImage* release = gtImageOpen(discs[d].path, why, sizeof why);
    for (int t = 0; t < TABLES; t++) {
        int size = 0;
        uint8_t* packed = running ? gtImageMember(running, tables[t].dir, tables[t].file, tables[t].member, &size) : NULL;
        discs[d].running[t] = packed;
        discs[d].runningSize[t] = size;
        packed = release ? gtImageMember(release, tables[t].dir, tables[t].file, tables[t].member, &size) : NULL;
        /* (with the next member's first bytes, as the game's decoder may read them: gtImageMember's slack) */
        discs[d].release[t] = packed ? gtLzss(packed, size + GT_MEMBER_SLACK, &discs[d].releaseSize[t]) : NULL;
        free(packed);
    }
    gtImageClose(release);
    return 1;
}

int pcWordPicturesRelease(void) {
    return perfectWorksOnDisc() && findRelease(gtCurrentDisc());
}

static uint32_t rd32(const uint8_t* p) {
    return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}
static uint16_t rd16(const uint8_t* p) {
    return (uint16_t)(p[0] | p[1] << 8);
}

/* Sprite i of a table: its bytes and length; 0 when it is not whole. */
static int sprite(const uint8_t* t, int size, uint32_t i, const uint8_t** at) {
    if (size < 8 || i >= rd32(t) || 4 + 2 * (i + 1) > (uint32_t)size) return 0;
    uint32_t off = rd16(t + 4 + 2 * i);
    if (off + 4 > (uint32_t)size) return 0;
    uint32_t len = 4 + 0x1C * rd32(t + off);
    if (rd32(t + off) > 256 || off + len > (uint32_t)size) return 0;
    *at = t + off;
    return (int)len;
}

/* The disc's table with the release's sprite wherever it differs (but the kept ones): malloc'd, NULL when the tables do
 * not line up or nothing differs. */
static uint8_t* merged(const uint8_t* mod, int modSize, const uint8_t* rel, int relSize, int battle, int* outSize) {
    uint32_t n = modSize >= 8 ? rd32(mod) : 0;
    if (n == 0 || n > 4096 || relSize < 8) return NULL;
    uint32_t head = (4 + 2 * n + 3) & ~3u, total = head;
    int changed = 0;
    const uint8_t** use = malloc(sizeof *use * n);
    int* len = malloc(sizeof *len * n);
    if (use == NULL || len == NULL) {
        free(use);
        free(len);
        return NULL;
    }
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *m, *r;
        int ml = sprite(mod, modSize, i, &m), rl = sprite(rel, relSize, i, &r);
        if (ml == 0) {
            free(use);
            free(len);
            return NULL;
        }
        int kept = 0;
        for (size_t k = 0; battle && k < sizeof battleKept / sizeof battleKept[0]; k++) kept |= battleKept[k] == (int)i;
        if (!kept && rl > 0 && (rl != ml || memcmp(m, r, (size_t)ml))) {
            use[i] = r;
            len[i] = rl;
            changed++;
        } else {
            use[i] = m;
            len[i] = ml;
        }
        total += (uint32_t)len[i];
    }
    uint8_t* out = changed && total <= 0xFFFF ? calloc(1, total) : NULL;
    if (out == NULL) {
        free(use);
        free(len);
        return NULL;
    }
    memcpy(out, mod, 4);
    uint32_t at = head;
    for (uint32_t i = 0; i < n; i++) {
        out[4 + 2 * i] = (uint8_t)at;
        out[5 + 2 * i] = (uint8_t)(at >> 8);
        memcpy(out + at, use[i], (size_t)len[i]);
        at += (uint32_t)len[i];
    }
    free(use);
    free(len);
    *outSize = (int)total;
    fprintf(stderr, "words: %d sprites as the original release has them\n", changed);
    return out;
}

u8* pcWordPicturesMember(void* src, s32 flags) {
    if (src == NULL || !perfectWorksOnDisc() || !perfectWorksOriginalWords()) return NULL;
    int disc = gtCurrentDisc(), d = disc - 1;
    if (!findRelease(disc)) return NULL;
    for (int t = 0; t < TABLES; t++) {
        int n = discs[d].runningSize[t];
        if (discs[d].running[t] == NULL || discs[d].release[t] == NULL || n < 8 || memcmp(src, discs[d].running[t], n))
            continue;
        int modSize = 0, size = 0;
        uint8_t* mod = gtLzss(src, n + GT_MEMBER_SLACK, &modSize);
        uint8_t* table = mod ? merged(mod, modSize, discs[d].release[t], discs[d].releaseSize[t], t == BATTLE, &size) : NULL;
        free(mod);
        if (table == NULL) return NULL;
        fprintf(stderr, "words: %s word pictures from the original release\n", tables[t].name);
        u8* out = allocateHeap(size, flags);
        if (out != NULL) memcpy(out, table, (size_t)size);
        free(table);
        return out;
    }
    return NULL;
}
