/* The order of who acts next in battle as it is shown (include/pc_turnorder.h):
 * the log's line and the column. turnforecast.c makes it. */
#include "common.h"
#include "psyq.h"
#include "pc_arena.h"
#include "pc_gameplay.h"
#include "pc_geometry.h"
#include "pc_host.h"
#include "pc_turnorder.h"
#include "pc_wide.h"

extern u32 pcPrimLinkCount;   /* what is linked here is no work of the PS1's (PS1 frame rate, system/ps1time.c) */

/* The battle overlay can call functions in main. Data defined here stays local to main. */
static s32 pcBattleSelectVisible;

s32* pcTurnSelectVisible(void) {
    return &pcBattleSelectVisible;
}

#define LOG_TURNS 8 /* the one who acts and the next seven */

void pcTurnOrderLog(const PcTurnClock* clock) {
    u8 slots[LOG_TURNS];
    u8 sure[LOG_TURNS];
    char next[(LOG_TURNS - 1) * 5 + 1]; /* " (10)" each */
    char* at = next;
    s32 count;
    s32 i;

    if (!pcGameplayTurnBegan(clock->acting)) {
        return;
    }
    count = pcTurnForecast(clock, slots, sure, LOG_TURNS);
    for (i = 1; i < count; i++) {
        *at++ = ' ';
        if (!sure[i]) {
            *at++ = '(';
        }
        if (slots[i] >= 10) {
            *at++ = '1';
        }
        *at++ = '0' + slots[i] % 10;
        if (!sure[i]) {
            *at++ = ')';
        }
    }
    *at = 0;
    pcArenaLog("turn order: slot %d acts, then%s", slots[0], count > 1 ? next : " nobody");
}

/* ---- the order as it is drawn ---- */

#define ENEMIES (PC_TURN_SLOTS - 3)
#define PLACES 8
#define GEAR_PLACES 6 /* below the panel, beside the fuel gauge */
#define LAST_ESTIMATE 5 /* beyond this place, only show certain turns */
#define TURNS 32      /* forecast at most: those nobody sees take some of them */
#define SIZE PC_TURN_PICTURE
#define PITCH 18
#define COLUMN_X 0x122
#define TOP_Y 0x2C    /* under the party's boxes */
#define GEAR_Y 0x70   /* under the Gear panel */
#define TILES (PLACES * SIZE * SIZE) /* at worst a run a pixel */
#define TRIES 3         /* copying picture memory for an empty sprite is expensive */
#define PAPER_BOX (3 | 3 << 6 | 42 << 12 | 42 << 18) /* PcTurnFine's cells inside the dark line */

typedef struct {
    u8 enemyId;
    u8 tries;
    u8 ready;
    u8 finer;               /* it has its finer picture */
    u16 pixels[SIZE][SIZE]; /* zero clear, bit 15 set even for opaque black */
} Sprite;

typedef struct {
    u8 slot;
    u8 sure;
} Place;

/* A set for each of the two pictures the game draws in turn. Zeroed memory means that nothing is rendered. */
static Sprite enemies[ENEMIES];
static PcTurnFine fine[ENEMIES];
static POLY_FT4 members[PLACES][2];
static TILE squares[PLACES][2];
static TILE paper[PLACES][2];
static POLY_F4 pulse[2];
static DR_MODE pulseMode[2];
static TILE tiles[2][TILES];
static POLY_F4 boxes[PLACES][2][PC_TURN_BOXES + 1];
static POLY_F4 hostQuads[PLACES][2];
static unsigned long long hostRev;
static DR_MODE restoreMode[2];

/* Keep a second turn only if it falls before someone else's first.
 * Stop at a late estimate rather than skipping a turn in the middle. */
static s32 shownTurns(const PcTurnPicture* p, Place* places, s32 max) {
    u8 slots[TURNS];
    u8 sure[TURNS];
    u16 remaining = p->shown;
    s32 turns = pcTurnForecast(&p->clock, slots, sure, TURNS);
    s32 count = 0;
    s32 i;

    for (i = 0; remaining && i < turns && count < max; i++) {
        if (p->shown & (1 << slots[i])) {
            if (!sure[i] && count >= LAST_ESTIMATE) break;
            places[count].slot = slots[i];
            places[count++].sure = sure[i];
            remaining &= ~(1 << slots[i]);
        }
    }
    return count;
}

/* Each pixel covers three half-pixels each way in the 24 by 24 original.
 * Average the covered colour only where at least half the area has ink. */
static void shrink(Sprite* sprite, const PcTurnPortrait* portrait) {
    s32 y, x;

    for (y = 0; y < SIZE; y++) {
        for (x = 0; x < SIZE; x++) {
            u16* pixel = &sprite->pixels[y][x];
            s32 r = 0, g = 0, b = 0, ink = 0;
            s32 j, i;
            for (j = 0; j < 2; j++) {
                const u8* row = portrait->pixels + (y * 3 / 2 + j) * PC_ARENA_BATTLE_PORTRAIT_SIZE;
                for (i = 0; i < 2; i++) {
                    u8 index = row[x * 3 / 2 + i];
                    s32 weight = (j == (y & 1) ? 2 : 1) * (i == (x & 1) ? 2 : 1);
                    u16 c = portrait->palette[index];
                    if (!index) continue;
                    ink += weight;
                    r += (c & 31) * weight;
                    g += ((c >> 5) & 31) * weight;
                    b += ((c >> 10) & 31) * weight;
                }
            }
            if (ink < 5) {
                *pixel = 0;
            } else {
                r = (r + ink / 2) / ink;
                g = (g + ink / 2) / ink;
                b = (b + ink / 2) / ink;
                *pixel = 0x8000 | r | (g << 5) | (b << 10);
                sprite->ready = 1;
            }
        }
    }
}

/* A picture of the column's own size. */
static void take(Sprite* sprite, const PcTurnPortrait* portrait) {
    s32 i;

    for (i = 0; i < SIZE * SIZE; i++) {
        u8 index = portrait->pixels[i];
        sprite->pixels[i / SIZE][i % SIZE] = index ? 0x8000 | portrait->palette[index] : 0;
    }
    sprite->ready = 1;
}

/* Ask once per slot, even when it takes several places. The battle forgets
 * which slots it sampled on load; hiding the order does not cost more tries.
 * The finer pictures come one after another, in the next few pictures. */
static void portraits(const PcTurnPicture* p, const Place* places, s32 count, s32 finer) {
    PcTurnPortrait source[PC_TURN_SLOTS] = {0};
    u16 cells[PC_TURN_FINE * PC_TURN_FINE];
    u16 wanted = 0;
    u16 tried;
    s32 more = 0;
    s32 i;

    for (i = 0; i < count; i++) {
        s32 slot = places[i].slot;
        Sprite* sprite;

        if (slot < 3) continue;
        sprite = &enemies[slot - 3];
        if (p->fresh & (1 << slot)) sprite->tries = 0;
        /* A new form has its picture taken when the turn that brings it is over: only then it looks like it. */
        if (!sprite->tries || sprite->enemyId != p->clock.who[slot]) {
            sprite->tries = sprite->ready = sprite->finer = 0;
            sprite->enemyId = p->clock.who[slot];
        }
        if (!sprite->ready && sprite->tries < TRIES) wanted |= 1 << slot;
        if (finer && !sprite->finer && sprite->tries <= TRIES) {
            source[slot].cells = cells;
            more = 1;
        }
    }
    if (!(wanted || more) || !p->capture) return;
    tried = p->capture(wanted, source);
    for (i = 3; i < PC_TURN_SLOTS; i++) {
        Sprite* sprite = &enemies[i - 3];
        if (!(tried & (1 << i))) continue;
        sprite->tries++;
        if (!source[i].pixels) continue;
        if (source[i].size == SIZE) take(sprite, &source[i]);
        else shrink(sprite, &source[i]);
        if (source[i].cells) {
            pcTurnFineMake(&fine[i - 3], cells);
            sprite->finer = 1;
        }
    }
}

static void rectangle(OTag* ot, TILE* t, s32 x, s32 y, s32 w, s32 h, u8 r, u8 g, u8 b) {
    setlen(t, 3);
    setcode(t, 0x60);
    setRGB0(t, r, g, b);
    t->x0 = x;
    t->y0 = y;
    t->w = w;
    t->h = h;
    AddPrim(ot, t);
    pcWidePrim(t, pcWideView, 0);
}

/* Dim a newly selected enemy once, then return to its own normal or
 * estimated brightness over 16 vblanks at either battle frame rate.
 * One clock for all appearances of that slot, including its next turn. */
static s32 targetLevel(u16 marked) {
    static u16 previous;
    static u32 began;
    u32 now = hwVSyncCount();
    if (marked != previous) {
        previous = marked;
        began = now;
    }
    u32 age = now - began;
    return age < 16 ? 160 + 6 * age : 256;
}

static u8 shade(s32 value, s32 level) {
    return (value * level) >> 8;
}

static s32 drawSprite(OTag* ot, TILE* t, s32 used, const Sprite* sprite, s32 x, s32 y, s32 level, s32 skipHi) {
    s32 row, col;

    for (row = 0; row < SIZE; row++) {
        for (col = 0; col < SIZE;) {
            s32 start = col;
            u16 c = sprite->pixels[row][col++];
            while (col < SIZE && sprite->pixels[row][col] == c) col++;
            if (c == 0) continue;
            if (used >= TILES) return used;
            /* Store facing left. Mirror each run so the enemies face the party. */
            rectangle(ot, &t[used], x + SIZE - col, y + row, col - start, 1,
                      shade((c & 31) << 3, level), shade(((c >> 5) & 31) << 3, level), shade(((c >> 10) & 31) << 3, level));
            if (skipHi) pcSkipHiPrim(&t[used]);
            used++;
        }
    }
    return used;
}

/* Rasterise an enemy turn picture into a host RGBA8888 buffer (48x48 at scale 3
 * when finer is ready, else 16x16 at scale 1) including its 1px dark rim, so
 * Pre-shader look (Battle portraits) blurs, pixelates and dithers it identically
 * to party portraits while native 1x VRAM keeps the exact TILE picture. */
static void drawEnemyHost(OTag* ot, POLY_F4* q, const Sprite* sprite, const PcTurnFine* picture,
                          s32 useFine, s32 x, s32 y, s32 level) {
    u8 rgba[PC_TURN_FINE * PC_TURN_FINE * 4];
    s32 scale = useFine ? 3 : 1;
    s32 side = SIZE * scale;
    u8 white = shade(0xF8, level);
    s32 row, col, i;

    for (i = 0; i < side * side; i++) {
        rgba[i * 4 + 0] = 0x10;
        rgba[i * 4 + 1] = 0x10;
        rgba[i * 4 + 2] = 0x10;
        rgba[i * 4 + 3] = 0xFF;
    }
    if (useFine) {
        for (i = -1; i < picture->count; i++) {
            u32 box = i < 0 ? PAPER_BOX : picture->box[i];
            s32 right = PC_TURN_FINE - (s32)(box & 63);
            s32 left = right - (s32)(box >> 12 & 63);
            s32 top = (s32)(box >> 6 & 63);
            s32 bottom = top + (s32)(box >> 18 & 63);
            u8 r = shade(i < 0 ? 0xF8 : picture->color[box >> 24][0], level);
            u8 g = shade(i < 0 ? 0xF8 : picture->color[box >> 24][1], level);
            u8 b = shade(i < 0 ? 0xF8 : picture->color[box >> 24][2], level);
            if (left < 0) left = 0;
            if (top < 0) top = 0;
            if (right > side) right = side;
            if (bottom > side) bottom = side;
            for (row = top; row < bottom; row++) {
                for (col = left; col < right; col++) {
                    u8* dst = rgba + (row * side + col) * 4;
                    dst[0] = r; dst[1] = g; dst[2] = b; dst[3] = 0xFF;
                }
            }
        }
    } else {
        for (row = 1; row < SIZE - 1; row++) {
            for (col = 1; col < SIZE - 1; col++) {
                u8* dst = rgba + (row * SIZE + col) * 4;
                dst[0] = white; dst[1] = white; dst[2] = white; dst[3] = 0xFF;
            }
        }
        for (row = 0; row < SIZE; row++) {
            for (col = 0; col < SIZE; col++) {
                u16 c = sprite->pixels[row][col];
                u8* dst;
                if (c == 0) continue;
                dst = rgba + (row * SIZE + (SIZE - 1 - col)) * 4;
                dst[0] = shade((c & 31) << 3, level);
                dst[1] = shade(((c >> 5) & 31) << 3, level);
                dst[2] = shade(((c >> 10) & 31) << 3, level);
                dst[3] = 0xFF;
            }
        }
    }
    setlen(q, 5);
    setcode(q, 0x28);
    setRGB0(q, 0x80, 0x80, 0x80);
    setXYWH(q, x, y, SIZE, SIZE);
    AddPrim(ot, q);
    pcHostImagePrim(q, rgba, SIZE, SIZE, scale, PC_TEX_BATTLE_PORTRAIT, pcWideView, 0, ++hostRev);
}

/* A corner between two pixels: the enhanced display copy draws it exactly there. */
static void corner(s16* at, double x, double y) {
    GtePrecise exact = {0};

    at[0] = (s16)x;
    at[1] = (s16)y;
    exact.x = x;
    exact.y = y;
    exact.z = 4096; /* no depth: every corner is equally far */
    __builtin_memcpy(&exact.word, at, sizeof(exact.word));
    exact.valid = 1;
    gtePrecisionRecord(at, &exact);
}

/* The finer picture, only in the enhanced display copy: paper over the tiles below, then its rectangles. */
static void drawFiner(OTag* ot, POLY_F4* q, const PcTurnFine* picture, s32 x, s32 y, s32 level) {
    _Static_assert(PC_TURN_FINE == 3 * SIZE, "turn order edges in thirds");
    s32 i, k;

    for (i = picture->count - 1; i >= -1; i--, q++) {
        u32 box = i < 0 ? PAPER_BOX : picture->box[i];
        /* Mirrored as the tiles are. Boxes side by side share an edge, so both must come to the same number. */
        s32 right = PC_TURN_FINE - (s32)(box & 63);
        s32 left = right - (s32)(box >> 12 & 63);
        s32 top = (s32)(box >> 6 & 63);
        s32 bottom = top + (s32)(box >> 18 & 63);
        u8 rgb[3];

        for (k = 0; k < 3; k++) rgb[k] = shade(i < 0 ? 0xF8 : picture->color[box >> 24][k], level);
        setlen(q, 5);
        setcode(q, 0x28);
        setRGB0(q, rgb[0], rgb[1], rgb[2]);
        /* Keep the exact corners for the ordinary polygon path (e.g. interpolation). */
        corner(&q->x0, x + left / 3.0, y + top / 3.0);
        corner(&q->x1, x + right / 3.0, y + top / 3.0);
        corner(&q->x2, x + left / 3.0, y + bottom / 3.0);
        corner(&q->x3, x + right / 3.0, y + bottom / 3.0);
        AddPrim(ot, q);
        pcTurnBoxPrim(q, left % 3, top % 3, right % 3, bottom % 3);
    }
}

/* A member: their portrait's own texture on a smaller quad. */
static void drawMember(OTag* ot, POLY_FT4* q, const POLY_FT4* portrait, s32 x, s32 y, s32 sure) {
    s32 level = sure ? 0x80 : 0x40;

    *q = *portrait;
    setlen(q, 9);
    setcode(q, 0x2C); /* opaque, its texture times the level */
    setRGB0(q, level, level, level);
    q->x0 = q->x2 = x;
    q->x1 = q->x3 = x + SIZE;
    q->y0 = q->y1 = y;
    q->y2 = q->y3 = y + SIZE;
    pcTextureClass(q, PC_TEX_BATTLE_PORTRAIT);
    AddPrim(ot, q);
    pcWidePrim(q, pcWideView, 0);
}

/* Follow the party portrait exactly. On an enemy turn the game's level
 * stands still, so keep stepping our copy as battleUpdateInputs_mode1 does. */
static void drawPulse(const PcTurnPicture* p, OTag* ot, s32 odd, s32 y) {
    static s32 level, fadingOut;
    POLY_F4* q = &pulse[odd];

    if (p->highlight) {
        level = p->level;
        fadingOut = p->fadingOut;
    } else if (p->clock.acting >= 3) {
        if (level >= 0x80) fadingOut = 1;
        if (level <= 0) fadingOut = 0;
        level += fadingOut ? -4 : 4;
    } else {
        return;
    }
    setlen(q, 5);
    setcode(q, 0x2A); /* semi-transparent flat quad */
    setXYWH(q, COLUMN_X, y, SIZE, SIZE);
    setRGB0(q, level, level, level);
    pulseMode[odd] = *p->highlightMode;
    AddPrim(ot, q);
    AddPrim(ot, &pulseMode[odd]);
    pcWidePrim(q, pcWideView, 0);
}

s32 pcTurnOrderDraw(const PcTurnPicture* p, OTag* ot, s32 odd) {
    Place places[PLACES];
    u32 links = pcPrimLinkCount;
    s32 max = p->gearHud ? GEAR_PLACES : PLACES;
    s32 top = p->gearHud ? GEAR_Y : TOP_Y;
    s32 count, pitch;
    s32 used = 0;
    s32 finer = pcGeometryActive() && hiresScaleNow() > 1; /* the PlayStation's own resolution has no use for it */
    s32 i;

    if (p->limit < max) max = p->limit;
    count = shownTurns(p, places, max);
    s32 target = targetLevel(count && !p->hidden ? p->marked : 0);
    if (!count) return 0;
    portraits(p, places, count, finer);
    if (p->hidden) return 0;
    /* Keep the sixth place above the bottom of the scene. */
    pitch = p->gearHud && count == GEAR_PLACES ? 17 : PITCH;

    /* What is linked first is drawn last, on top. */
    restoreMode[odd] = *p->after;
    AddPrim(ot, &restoreMode[odd]);
    if (places[0].slot == p->clock.acting) drawPulse(p, ot, odd, top);
    for (i = 0; i < count; i++) {
        s32 slot = places[i].slot;
        s32 sure = places[i].sure;
        s32 y = top + i * pitch;

        if (slot < 3) {
            drawMember(ot, &members[i][odd], p->portraits[slot], COLUMN_X, y, sure);
            rectangle(ot, &squares[i][odd], COLUMN_X, y, SIZE, SIZE, 0x10, 0x10, 0x10);
        } else {
            const Sprite* sprite = &enemies[slot - 3];
            const PcTurnFine* picture = &fine[slot - 3];
            s32 level = (p->marked == (1 << slot) ? target : 256) >> !sure;
            u8 white = shade(0xF8, level);
            s32 useFine = finer && sprite->finer && picture->count;
            s32 useHost = sprite->ready && pcPreLookSampled(PC_TEX_BATTLE_PORTRAIT);
            if (useHost) {
                drawEnemyHost(ot, &hostQuads[i][odd], sprite, picture, useFine, COLUMN_X, y, level);
            } else if (useFine) {
                drawFiner(ot, boxes[i][odd], picture, COLUMN_X, y, level);
            }
            if (sprite->ready) used = drawSprite(ot, tiles[odd], used, sprite, COLUMN_X, y, level, useHost);
            /* The portrait's clear outer pixel leaves the same dark line as a party member's. */
            rectangle(ot, &paper[i][odd], COLUMN_X + 1, y + 1, SIZE - 2, SIZE - 2, white, white, white);
            rectangle(ot, &squares[i][odd], COLUMN_X, y, SIZE, SIZE, 0x10, 0x10, 0x10);
            if (useHost) {
                pcSkipHiPrim(&paper[i][odd]);
                pcSkipHiPrim(&squares[i][odd]);
            }
        }
    }
    pcPrimLinkCount = links;
    return count;
}
