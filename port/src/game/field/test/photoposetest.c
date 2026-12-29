/* A figure turned and posed for a photo (photo_figure.h), through the
 * game's own actor code. The sheet is made up: 20 drawings, and one
 * animation each of eight, four and two sides. */
#include <string.h>
#include "common.h"
#include "../../photo_figure.h"
#include "test/check.h"

enum { SHEET = 20, STEPS = 3, PERSON = 7 };
static int checks, failures, sent;
static u16 sheet[1];
static SpriteVramData vram;
static SpriteObject object;
static u16 animation[3][32];
static const int sidesOf[3] = {2, 4, 8}, tables[3] = {1, 3, 5};

Vec2s16 tpageLocationTable[8];
int pcWideView, pcVerticalCull;
u32 gteCfc2(int reg) { return reg == 24 ? 160 << 16 : reg == 25 ? 112 << 16 : 512; }
/* Never used: the made-up animations only show drawings. */
u8 sizePerBytecodeTable[0x80];
u8* portHeapStart(void) { return NULL; }

void addToSpriteTransferList(SpriteActorCore* actor, s32 frame) {
    actor->m34_currentSpriteFrame = (s16)frame;
    sent++;
}

/* A table of drawings for each side that was drawn, then the program: the
 * side's next drawing, three times over. Offsets count from themselves. */
static void sheets(void) {
    int next = 1, kind, side, i;
    sheet[0] = SHEET;
    vram.m0_spriteData = (uptr)sheet;
    for (kind = 0; kind < 3; kind++) {
        u16* a = animation[kind];
        int at = 2 + tables[kind];
        for (side = 0; side < tables[kind]; side++) {
            a[2 + side] = (u16)((at - (2 + side)) * 2);
            /* The last step of the last side shows its drawing mirrored. */
            for (i = 0; i < STEPS; i++) a[at++] = (u16)(next++ % SHEET + 1) | (side == tables[kind] - 1 && i == STEPS - 1 ? 0x200 : 0);
        }
        a[1] = (u16)((at - 1) * 2);
        memcpy(&a[at], (u8[]){0x10, 0x10, 0x10, 0x80}, 4);
    }
}

/* In the middle of its animation, at the last of the three steps. */
static SpriteActorCore person(int kind, int eighths) {
    SpriteActorCore a = {0};
    a.m3C_x0_type = 1;
    a.m20_object = &object;
    a.m24_vramData = &vram;
    a.m48_defaultAnimationBundle = a.m58_startOfCurrentAnimation = (u8*)animation[kind];
    a.mA8_x14 = kind;
    a.mA8_x11 = 7;
    a.m64_spriteByteCode = (u8*)&animation[kind][1] + animation[kind][1] + STEPS;
    a.mA8_x16_bytecodeStep = STEPS;
    a.m9E_wait = 5;
    if (kind == 0) { /* the game starts it with the only table */
        a.mA8_x11 = 0;
        a.mAC_x3 = 1;
        a.m34_currentSpriteFrame = animation[0][2 + tables[0] + STEPS - 1] & 0x1FF;
    }
    setSpriteActorAngle(&a, (s16)(eighths * 0x200));
    return a;
}

static int look(const SpriteActorCore* a) {
    return a->m34_currentSpriteFrame * 2 + a->m3C_x3_flipX;
}

static void turns(void) {
    int kind, start, i, k;
    for (kind = 0; kind < 3; kind++) {
        for (start = 0; start < 8; start++) {
            SpriteActorCore own = person(kind, start);
            int seen[8];
            for (i = 0; i < sidesOf[kind]; i++) {
                SpriteActorCore a = own, game;
                int turn = i * 8 / sidesOf[kind];
                photoSetPose(PERSON, (PhotoPose){.turn = turn});
                figureStand(&a, PERSON, 0);
                seen[i] = look(&a);
                for (k = 0; k < i; k++)
                    EXPECTF(seen[k] != seen[i], "%d sides, from %d: turns %d and %d look the same", sidesOf[kind], start, k, i);
                /* As if the figure had looked that way in the game. */
                game = person(kind, start + turn);
                if (kind) EXPECTF(look(&a) == look(&game), "%d sides, from %d, turned %d", sidesOf[kind], start, turn);
                EXPECT(a.m9E_wait == 5 && a.mA8_x16_bytecodeStep == STEPS && a.m64_spriteByteCode == own.m64_spriteByteCode);
            }
        }
    }
    /* Eight sides, from the one that looks at the camera: an eighth goes to
     * the picture's left, the mirrored fourth drawing. */
    {
        SpriteActorCore a = person(2, 2);
        const u16* fourth = &animation[2][2 + 5 + 3 * STEPS];
        photoSetPose(PERSON, (PhotoPose){.turn = 1});
        figureStand(&a, PERSON, 0);
        EXPECT(a.m34_currentSpriteFrame == fourth[STEPS - 1] && a.mAC_x2_facing && a.m3C_x3_flipX);
    }
}

static void poses(void) {
    int kind, pose, mirrored, flipped;
    for (kind = 0; kind < 3; kind++)
        for (pose = 1; pose <= SHEET; pose++)
            for (mirrored = 0; mirrored < 2; mirrored++)
                for (flipped = 0; flipped < 2; flipped++) {
                    SpriteActorCore a = person(kind, 3);
                    a.m3C_x4 = pose & 1;
                    /* A pose keeps its two sides, however the figure was turned. */
                    photoSetPose(PERSON, (PhotoPose){.turn = pose & 7, .pose = pose, .mirrored = mirrored});
                    sent = 0;
                    figureStand(&a, PERSON, flipped);
                    EXPECTF(sent && a.m34_currentSpriteFrame == pose, "pose %d: got %d", pose, a.m34_currentSpriteFrame);
                    /* A place that draws the other side turns both of these round. */
                    EXPECT((a.m3C_x3_flipX ^ flipped) == mirrored && (a.mAC_x2_facing ^ flipped) == mirrored);
                    EXPECT(a.m3C_x4 == (pose & 1) && a.mA8_x14 == 0);
                    EXPECT((a.m40_draw.raw & 0x180000) == 0x180000);
                    /* The game's own animation leaves it alone after the picture. */
                    EXPECT(a.m9E_wait == 0);
                }
}

/* For the panel's small pictures: where its sheet is, and the drawing that a
 * pose has taken the place of. */
static void pictures(void) {
    static SubSprite part;
    static SpriteActorExtra extra;
    static s16 pages[16];
    const PhotoFigure* f;
    int flipped, posed;
    object.m30_subSprites = &part;
    object.mC_matrix.t[2] = 512;
    vram.m4_vramLocation = (Vec2s16){0x280, 0x140};
    vram.m8_clut = (Vec2s16){0x110, 0x1E3};
    for (flipped = 0; flipped < 2; flipped++)
        for (posed = 0; posed < 2; posed++) {
            SpriteActorCore a = person(2, 3), turned = person(2, 5);
            a.m40_draw.bits.x2_subSpriteCount = 1;
            a.m3C_x5_blendMode = 3;
            a.m3C_x8 = 0x21;
            a.m3C_x1B = posed;
            a.m7C_extra = &extra;
            extra.m18_vramLocations = pages;
            a.mA8_x0 = flipped;
            photoSetPose(PERSON, (PhotoPose){.turn = 2, .pose = posed ? 9 : 0, .mirrored = 1});
            figureStand(&a, PERSON, flipped);
            figuresBegin(224);
            figureShown(&a, PERSON, flipped);
            f = photoFigure(0);
            EXPECT(photoFigures() == 1 && f->poses == SHEET);
            EXPECTF(f->own == turned.m34_currentSpriteFrame && f->ownMirrored == (turned.m3C_x3_flipX ^ flipped),
                    "posed %d, flipped %d: %d %d", posed, flipped, f->own, f->ownMirrored);
            EXPECT(f->sheet.data == (u8*)sheet && f->sheet.x == 0x280 && f->sheet.y == 0x140 && f->sheet.clutX == 0x110 &&
                   f->sheet.clutY == 0x1E3 && f->sheet.blend == 3 && f->sheet.hidden == 0x21 && f->sheet.layered == posed);
            EXPECT(f->sheet.pages == (flipped ? pages : NULL) && f->sheet.shared == &tpageLocationTable[0].vx);
            /* Drawn in two halves. The second one's groups are still set. */
            a.m3C_x8 = 0xF7;
            a.m7C_extra = NULL;
            figuresBegin(224);
            figureShown(&a, PERSON, flipped);
            EXPECT(photoFigure(0)->sheet.hidden == 0xE7 && !photoFigure(0)->sheet.pages);
        }
    /* Turned, then posed, then as it was. */
    photoSetPose(PERSON, (PhotoPose){0});
    photoFigureOwn(PERSON, 12, 1); /* nobody's */
    figuresBegin(224);
    {
        SpriteActorCore a = person(2, 3);
        a.m40_draw.bits.x2_subSpriteCount = 1;
        figureShown(&a, PERSON, 0);
        EXPECT(photoFigure(0)->own == a.m34_currentSpriteFrame && photoFigure(0)->ownMirrored == a.m3C_x3_flipX);
    }
}

/* Nothing of the actor changes. */
static void kept(SpriteActorCore a, PhotoPose pose) {
    SpriteActorCore before;
    memcpy(&before, &a, sizeof a);
    photoSetPose(PERSON, pose);
    sent = 0;
    figureStand(&a, PERSON, 0);
    EXPECT(!sent && memcmp(&a, &before, sizeof a) == 0);
}

int main(void) {
    SpriteActorCore a;
    PhotoPose asked = {.turn = 2, .pose = 5, .mirrored = 1};
    sheets();
    turns();
    poses();
    pictures();
    a = person(2, 0);
    EXPECT(figurePoses(&a) == SHEET);
    kept(a, (PhotoPose){0});
    kept(a, (PhotoPose){.pose = SHEET + 1, .mirrored = 1});
    photoSetPose(PERSON, asked);
    sent = 0;
    figureStand(&a, PERSON + 1, 0); /* somebody else */
    EXPECT(!sent);
    sheet[0] = 0;
    kept(a, asked);
    sheet[0] = 0x8000 | SHEET; /* the other way to store a sheet */
    EXPECT(figurePoses(&a) == SHEET);
    a.m3C_x0_type = 0; /* a model, not a drawing */
    kept(a, asked);
    a.m3C_x0_type = 2; /* an effect */
    kept(a, asked);
    a = person(2, 0);
    a.m48_defaultAnimationBundle = NULL; /* only tracks a Gear's place */
    kept(a, asked);
    figureStand(NULL, PERSON, 0);
    printf("photoposetest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
