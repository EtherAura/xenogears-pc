/* A fighter's small picture from its 3D model (port/src/game/main/modelportrait.c), on a made-up one: a green body
 * with a red nose, in a heap of the test's own. Which way it looks, its pose, what lies in front, its texture, its dark
 * edge, and that nothing is written. Then models with spoiled bytes: the heap has unreadable memory on both sides, so a
 * read outside it ends the test. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "common.h"
#include "psyq.h"
#include "field_mecha/mecha.h"
#include "main/memory.h"
#include "pc_modelportrait.h"
#include "pc_state.h"
#include "pc_turnorder.h"

static int checks;
#include "test/check.h"

#ifndef _WIN32
#include <sys/mman.h>

enum {
    SIZE = PC_TURN_PICTURE,
    HEAP = 1 << 18,  /* also the guards' size: more than any system's page */
    BODY = 1,
    NOSE = 2,
    BONES = 3,
    SPOILED = 4000,  /* models */
    CLUT = 0x7C80,   /* (0, 498) */
    PAGE = 5         /* (320, 0), four bits a texel */
};

s16 rcossin_tbl[0x1000 * 2];
sMechaInitVar4 battleMechaInitVar4[20];
static u8* heap;
static s32 used;
unsigned char* portHeapStart(void) { return heap; }
unsigned char* portHeapEnd(void) { return heap + HEAP; }

static u16 vram[512][1024];
static u16 palette[256];
static u8 pixels[SIZE * SIZE];

/* As allocateHeap leaves it: the next block's header behind it. */
static void* block(const char* type, s32 size) {
    HeapBlock* head = (HeapBlock*)(heap + used);

    size = (size + HEAP_GRAIN - 1) & ~(HEAP_GRAIN - 1);
    used += HEAP_HEADER + size;
    head->m0_next = (HeapBlock*)(heap + used) + 1;
    head->m4_user = 5;
    head->mC_pcType = pcStateTypeId(type);
    return head + 1;
}

/* ---- the model ---- */

static sLoadedMechas* gear;
static sMechaBone* bones;
static s16 (*frames[3])[3]; /* each keyframe's numbers: the header, then every bone's turn and place */

/* A box of half sizes w, h, d round its bone, the six sides as seen from outside. A colour, or a texture that covers
 * each side. */
static void box(s32 bone, s32 w, s32 h, s32 d, s32 textured, u8 r, u8 g, u8 b) {
    static const u8 side[6][4] = {{0, 1, 2, 3}, {5, 4, 7, 6}, {4, 0, 6, 2}, {1, 5, 3, 7}, {4, 5, 0, 1}, {2, 3, 6, 7}};
    sModelBlock* shape = block("bytes", sizeof(*shape));
    SVECTOR* at = block("bytes", 8 * sizeof(*at));
    u16* list = block("bytes", 4 + 6 * 8);
    s32 i, k;

    for (i = 0; i < 8; i++) {
        at[i].vx = i & 1 ? w : -w;
        at[i].vy = i & 2 ? h : -h;
        at[i].vz = i & 4 ? d : -d;
    }
    *(u8*)list = textured ? 13 : 12;
    list[1] = 6;
    for (i = 0; i < 6; i++) {
        for (k = 0; k < 4; k++) list[2 + i * 4 + k] = side[i][k];
    }
    shape->m2_numVertices = 8;
    shape->m4_numPrims = 6;
    shape->m6_numMeshBlocks = 1;
    shape->m8_vertices = at;
    shape->m10_meshBlocks = (u8*)list;
    if (textured) {
        POLY_FT4* p = block("PC_PRIMS", 6 * sizeof(*p));

        bones[bone].m68_prims[0] = (u8*)p;
        for (i = 0; i < 6; i++, p++) {
            p->code = 0x2C;
            p->tpage = PAGE;
            p->clut = CLUT;
            p->u1 = p->u3 = p->v2 = p->v3 = 16;
        }
    } else {
        POLY_F4* p = block("PC_PRIMS", 6 * sizeof(*p));

        bones[bone].m68_prims[0] = (u8*)p;
        for (i = 0; i < 6; i++, p++) {
            p->code = 0x28;
            p->r0 = r;
            p->g0 = g;
            p->b0 = b;
        }
    }
    battleMechaInitVar4[3].m0_blocks[bone] = shape;
    bones[bone].m8_geometryId = bone;
}

/* turns and places: how many bones the keyframe holds of each. */
static void frame(s32 id, s32 turns, s32 places) {
    s16* p = block("bytes", (12 + BONES * 6) * sizeof(*p));

    p[3] = 1; /* it stands still */
    p[6] = turns;
    p[7] = places;
    gear->m14_keyframes->m4_keyframes[id] = (sMechaDataTable2_4_4*)p;
    frames[id] = (s16(*)[3])(p + 12);
}

static void build(s32 textured) {
    s32 i;

    memset(heap, 0, HEAP);
    memset(battleMechaInitVar4, 0, sizeof battleMechaInitVar4);
    used = 0;
    gear = block("sLoadedMechas", offsetof(sLoadedMechas, m11C_previousTranslation));
    bones = block("sMechaBone", BONES * sizeof(*bones));
    battleMechaInitVar4[3].m0_blocks = block("sModelBlock*", BONES * sizeof(sModelBlock*));
    battleMechaInitVar4[3].m4_count = BONES;
    gear->m0_model = &battleMechaInitVar4[3];
    gear->m4_bones = bones;
    gear->m14_keyframes = block("bytes", sizeof(sMechaDataTable2_4_4_array) + 2 * sizeof(void*));
    gear->m14_keyframes->m0_count = 3;
    bones[0].mA_numBones = BONES;
    bones[0].m8_geometryId = 0xFFFF;
    for (i = 1; i < BONES; i++) {
        bones[i].mA_numBones = i;
        bones[i].m7_isEnabled = 1;
    }
    bones[NOSE].m0_parentBone = &bones[BODY];
    box(BODY, 100, 150, 100, textured, 40, 200, 40);
    box(NOSE, 40, 40, 60, 0, 200, 40, 40);
    frame(0, 2, 2); /* turn, place, turn, place */
    frames[0][3][2] = -160;    /* the nose, in front of the body */
    frame(1, 1, 1);            /* the pose it waits in: the body only */
    frame(2, 1, 1);
    frames[2][0][1] = 0x800;   /* the body turned round */
}

/* ---- its picture ---- */

static struct {
    s32 red, green, dark; /* pixels */
    s32 redAt, greenAt;   /* their columns, all together */
    s32 left, right, top, bottom;
} seen;

static s32 look(void) {
    s32 ready = pcModelPortrait(gear, (const u16(*)[1024])vram, palette, pixels, NULL);
    s32 x, y;

    memset(&seen, 0, sizeof seen);
    seen.left = seen.top = SIZE;
    for (y = 0; ready && y < SIZE; y++) {
        for (x = 0; x < SIZE; x++) {
            u16 c = palette[pixels[y * SIZE + x]];
            s32 r = c & 31, g = c >> 5 & 31;

            if (!pixels[y * SIZE + x]) continue;
            if (x < seen.left) seen.left = x;
            if (x > seen.right) seen.right = x;
            if (y < seen.top) seen.top = y;
            if (y > seen.bottom) seen.bottom = y;
            if (r > 12 && r > 2 * g) seen.red++, seen.redAt += x;
            else if (g > 12 && g > 2 * r) seen.green++, seen.greenAt += x;
            else if (r < 12 && g < 12) seen.dark++;
        }
    }
    return ready;
}

static int picture(void) {
    static u8 before[HEAP];
    static u16 shown[512][1024];
    sMechaInitVar4 lists[20];
    u8 kept[SIZE * SIZE];
    u8* prims;
    s32 i, x, y;

    build(0);
    memcpy(before, heap, HEAP);
    memcpy(shown, vram, sizeof vram);
    memcpy(lists, battleMechaInitVar4, sizeof lists);
    CHECK(look());
    CHECK(!memcmp(before, heap, HEAP) && !memcmp(shown, vram, sizeof vram) &&
          !memcmp(lists, battleMechaInitVar4, sizeof lists)); /* it only reads */
    CHECK(palette[0] == 0);
    for (i = 0; i < SIZE * SIZE; i++) CHECK(!pixels[i] || (palette[pixels[i]] & 0x8000));
    /* The outer pixel is clear, the rest is used. */
    CHECK(seen.left >= 1 && seen.top >= 1 && seen.right <= SIZE - 2 && seen.bottom <= SIZE - 2);
    CHECK(seen.right - seen.left > 11 || seen.bottom - seen.top > 11);
    CHECK(seen.red > 10 && seen.green > 60 && seen.dark > 20);
    CHECK(seen.redAt * seen.green < (seen.greenAt - 4 * seen.green) * seen.red); /* it looks left */
    for (y = seen.top; y <= seen.bottom; y++) { /* every row ends in the dark edge, on a white ground too */
        for (x = 0; x < SIZE && !pixels[y * SIZE + x]; x++) {}
        if (x == SIZE || x == 1) continue; /* a part that runs over the picture's side has none there */
        CHECK((palette[pixels[y * SIZE + x]] & 31) < 12 && (palette[pixels[y * SIZE + x]] >> 5 & 31) < 12);
    }

    /* What is nearer wins, whichever is drawn first: the same picture with the nose as the first bone. */
    memcpy(kept, pixels, sizeof kept);
    prims = bones[BODY].m68_prims[0];
    bones[BODY].m8_geometryId = NOSE;
    bones[BODY].m68_prims[0] = bones[NOSE].m68_prims[0];
    bones[NOSE].m8_geometryId = BODY;
    bones[NOSE].m68_prims[0] = prims;
    bones[NOSE].m0_parentBone = NULL;
    frames[1][1][2] = frames[0][3][2];
    frames[0][3][2] = 0;
    CHECK(look() && !memcmp(kept, pixels, sizeof kept));
    return 0;
}

static int pose(void) {
    s32 front;

    build(0);
    CHECK(look());
    front = seen.red;
    frames[1][0][1] = 0x400; /* the pose it waits in turns the body, and the nose with it */
    CHECK(look() && seen.red != front);
    build(0);
    gear->m4A_flags = 0x400; /* another one is asked for */
    gear->m2A_animQueue[0] = 0x80 | 2;
    CHECK(look() && seen.redAt * seen.green > (seen.greenAt + 4 * seen.green) * seen.red); /* it looks right */
    gear->m2A_animQueue[0] = 9; /* there is none: as its first keyframe has it */
    CHECK(look() && seen.red == front);
    build(0);
    frames[0][3][2] = 0; /* the nose inside the body: nothing of it shows */
    CHECK(look() && !seen.red && seen.green);
    build(0);
    bones[NOSE].m7_isEnabled = 0;
    CHECK(look() && !seen.red && seen.green);
    return 0;
}

/* The finer picture shows the whole outline, a long gun too, as large as fits with a clear cell round it inside the
 * line. The small one stays as it is. */
static int finer(void) {
    enum { FINE = PC_TURN_FINE, FROM = 4, TO = PC_TURN_FINE - 5 };
    u16 cells[FINE * FINE];
    u16 small[SIZE * SIZE];
    s32 gun, i, k;

    for (gun = 0; gun < 2; gun++) {
        s32 left = FINE, right = 0, top = FINE, bottom = 0, red = 0, green = 0, dark = 0, ends = 0, tip = 0;

        build(0);
        for (i = 0; gun && i < 8; i++) { /* the nose, thin and far out of the small picture */
            SVECTOR* at = &battleMechaInitVar4[3].m0_blocks[NOSE]->m8_vertices[i];

            at->vx /= 5;
            at->vy /= 5;
            if (at->vz < 0) at->vz = -700;
        }
        CHECK(look() && (!gun || seen.left == 1));
        for (i = 0; i < SIZE * SIZE; i++) small[i] = pixels[i] ? palette[pixels[i]] : 0;
        CHECK(pcModelPortrait(gear, (const u16(*)[1024])vram, palette, pixels, cells));
        for (i = 0; i < SIZE * SIZE; i++) CHECK((pixels[i] ? palette[pixels[i]] : 0) == small[i]);
        for (i = 0; i < FINE * FINE; i++) {
            s32 x = i % FINE, y = i / FINE, r = cells[i] & 31, g = cells[i] >> 5 & 31;

            if (!cells[i]) continue;
            CHECK(cells[i] & 0x8000);
            if (x < left) left = x;
            if (x > right) right = x;
            if (y < top) top = y;
            if (y > bottom) bottom = y;
            red += r > 12 && r > 2 * g;
            green += g > 12 && g > 2 * r;
            dark += r < 9 && g < 9;
            tip += x < FINE / 4 && r > 12 && r > 2 * g;
            /* the figure ends in its dark edge wherever a clear cell follows */
            for (k = 0; k < 4; k++) {
                static const s8 step[4] = {-1, 1, -FINE, FINE};
                if (cells[i + step[k]]) continue;
                ends++;
                CHECK(r < 12 && g < 12);
            }
        }
        CHECK(left >= FROM && right <= TO && top >= FROM && bottom <= TO); /* nothing outside */
        /* the longer side takes all there is, the other lies in the middle */
        CHECK(right - left >= TO - FROM - 1 || bottom - top >= TO - FROM - 1);
        CHECK(abs((left - FROM) - (TO - right)) < 2 && abs((top - FROM) - (TO - bottom)) < 2);
        CHECK(!gun || (left == FROM && tip > 4 && top - FROM > 5)); /* to the gun's end */
        CHECK(red > (gun ? 20 : 60) && green > 100 && dark > 60 && ends > 60);
    }
    CHECK(!pcModelPortrait(NULL, (const u16(*)[1024])vram, palette, pixels, cells));
    return 0;
}

/* A side's left half clear, its right half blue: only the half is there, and the colour is the palette's. */
static int texture(void) {
    s32 i, whole, blue = 0;

    build(1);
    bones[NOSE].m7_isEnabled = 0;
    memset(vram, 0, sizeof vram);
    for (i = 0; i < 16; i++) {
        vram[i][PAGE * 64 + 0] = vram[i][PAGE * 64 + 1] = 0x3333;
        vram[i][PAGE * 64 + 2] = vram[i][PAGE * 64 + 3] = 0x3333;
    }
    vram[CLUT >> 6][3] = 0x7C00;
    CHECK(look());
    for (whole = i = 0; i < SIZE * SIZE; i++) whole += pixels[i] != 0;
    for (i = 0; i < 16; i++) vram[i][PAGE * 64 + 0] = vram[i][PAGE * 64 + 1] = 0;
    CHECK(look());
    for (i = 0; i < SIZE * SIZE; i++) {
        u16 c = palette[pixels[i]];

        if (!pixels[i]) continue;
        whole--;
        CHECK(!(c & 0x3FF)); /* blue, lighter or darker */
        blue += (c >> 10 & 31) > 20;
    }
    CHECK(whole > 30 && blue > 20);
    vram[CLUT >> 6][3] = 0; /* nothing but clear texels: no picture */
    CHECK(!look());
    return 0;
}

/* ---- models that aren't whole ---- */

static int broken(void) {
    static const s32 edges[] = {-HEAP, -16, -8, -2, 0, 2, 8, 16, HEAP - 16, HEAP - 8, HEAP - 2, HEAP, HEAP + 8};
    static u8 whole[HEAP];
    u16* last;
    u32 seed = 0x2545F491;
    s32 i, n, drawn = 0;

    build(0);
    gear->m0_model = NULL; /* as a freed one */
    CHECK(!look());
    gear->m0_model = (sMechaInitVar4*)((u8*)&battleMechaInitVar4[3] + 4);
    CHECK(!look());
    build(0);
    ((HeapBlock*)gear)[-1].m4_user = 0;
    CHECK(!look());
    build(0);
    ((HeapBlock*)bones)[-1].mC_pcType ^= 1;
    CHECK(!look());
    build(0);
    bones[BODY].m0_parentBone = &bones[NOSE]; /* a ring */
    CHECK(!look());
    build(0);
    bones[0].mA_numBones = BONES + 1; /* more than its block holds */
    CHECK(!look());
    build(0);
    gear->m4_bones = block("sMechaBone", 600 * sizeof(*bones)); /* more than any model has */
    gear->m4_bones[0].mA_numBones = 600;
    CHECK(!look());
    build(0);
    gear->m14_keyframes->m0_count = 0;
    CHECK(!look());
    CHECK(!pcModelPortrait(NULL, (const u16(*)[1024])vram, palette, pixels, NULL));

    /* Parts that begin in the heap and end outside it. */
    build(0);
    gear->m14_keyframes->m4_keyframes[0] = (sMechaDataTable2_4_4*)(heap + HEAP - sizeof(sMechaDataTable2_4_4));
    memcpy(gear->m14_keyframes->m4_keyframes[0], frames[0] - 4, 24);
    CHECK(!look());
    build(0);
    last = (u16*)(heap + HEAP - 4);
    last[0] = 12;
    last[1] = 6;
    battleMechaInitVar4[3].m0_blocks[BODY]->m10_meshBlocks = (u8*)last;
    CHECK(look() && seen.red && !seen.green);
    build(0);
    battleMechaInitVar4[3].m4_count = 0x20000001; /* times a pointer's size: 8 */
    bones[BODY].m8_geometryId = HEAP / sizeof(void*);
    CHECK(look() && seen.red && !seen.green);

    build(1);
    memcpy(whole, heap, used);
    for (i = 0; i < SPOILED; i++) {
        for (n = 0; n < 3; n++) {
            s32 at;

            seed = seed * 1664525 + 1013904223;
            at = (seed >> 8) % used & ~7;
            seed = seed * 1664525 + 1013904223;
            switch (seed >> 24 & 3) {
            case 0: *(u8**)(heap + at) = heap + edges[(seed >> 8) % (sizeof edges / sizeof edges[0])]; break;
            case 1: *(u8**)(heap + at) = heap + (seed >> 8) % HEAP; break;
            case 2: ((u16*)(heap + at))[seed >> 8 & 3] = seed >> 10; break;
            default: ((u32*)(heap + at))[seed >> 8 & 1] = seed ^ seed >> 16; break;
            }
        }
        drawn += look();
        memcpy(heap, whole, used);
    }
    CHECK(drawn > SPOILED / 4 && drawn < SPOILED); /* some hurt nothing, some everything */
    return 0;
}

int main(void) {
    u8* memory = mmap(NULL, 3 * HEAP, PROT_NONE, MAP_PRIVATE | MAP_ANON, -1, 0);
    s32 i;

    CHECK(memory != MAP_FAILED && !mprotect(memory + HEAP, HEAP, PROT_READ | PROT_WRITE));
    heap = memory + HEAP;
    for (i = 0; i < 0x1000; i++) {
        rcossin_tbl[i * 2] = (s16)floor(sin(i * 6.283185307179586 / 0x1000) * 4096 + 0.5);
        rcossin_tbl[i * 2 + 1] = (s16)floor(cos(i * 6.283185307179586 / 0x1000) * 4096 + 0.5);
    }
    if (picture() || pose() || finer() || texture() || broken()) {
        return 1;
    }
    printf("modelportraittest: %d checks passed\n", checks);
    return 0;
}
#else
int main(void) {
    printf("modelportraittest: skipped, the game's code is not linked into Windows tests\n");
    return 0;
}
#endif
