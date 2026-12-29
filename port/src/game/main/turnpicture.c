/* A fighter's picture for the enhanced display copy (include/pc_turnorder.h, PcTurnFine): fine cells as a few hundred
 * painted rectangles. Its colours come down to sixteen. A cell takes a neighbour's colour where that is close, since
 * single odd cells cost a rectangle each. The dark colours are painted first and run on under the lighter ones, so
 * that an edge or a shade needs no gaps cut into it. */
#include "common.h"
#include "psyq.h"
#include "pc_turnorder.h"

#define SIZE PC_TURN_FINE
#define COLORS PC_TURN_COLORS
#define MEANS 3         /* rounds that move the colours to the middle of their cells */
#define ROUNDS 2        /* in which the cells look at their neighbours */
#define WORTH 150       /* what an equal neighbour is worth at the least, as a squared distance of colours */
#define WORTH_MOST 60000

typedef struct {
    s32 count;                        /* the inked cells */
    u8 x[SIZE * SIZE], y[SIZE * SIZE];
    u8 rgb[SIZE * SIZE][3];           /* of 248, as the game's colours are drawn */
    u8 own[SIZE * SIZE];              /* the nearest colour */
    s32 far[SIZE * SIZE][COLORS];     /* the squared distance to each */
    u8 map[SIZE + 2][SIZE + 2];       /* each cell's colour, from 1; 0 clear. An empty row and column on every side */
    s32 colors;
    u8 color[COLORS][3];
} Work;

typedef struct {
    s32 cells;
    u8 low[3], high[3];
} Group;

static void join(Group* g, const u8* rgb) {
    s32 k;

    for (k = 0; k < 3; k++) {
        if (!g->cells || rgb[k] < g->low[k]) g->low[k] = rgb[k];
        if (!g->cells || rgb[k] > g->high[k]) g->high[k] = rgb[k];
    }
    g->cells++;
}

/* The cells in groups: the one that spreads widest is cut in two at its middle, until there are enough. */
static void groups(Work* w) {
    Group group[COLORS];
    s32 i, k;

    __builtin_memset(group, 0, sizeof(group));
    for (i = 0; i < w->count; i++) {
        w->own[i] = 0;
        join(&group[0], w->rgb[i]);
    }
    for (w->colors = 1; w->colors < COLORS; w->colors++) {
        s32 values[32] = {0};
        s32 most = 0, from = 0, channel = 0, below = 0;
        s32 cut;

        for (i = 0; i < w->colors; i++) {
            for (k = 0; k < 3; k++) {
                s32 wide = (group[i].high[k] - group[i].low[k]) / 8;

                if (wide * wide * group[i].cells <= most) continue;
                most = wide * wide * group[i].cells;
                from = i;
                channel = k;
            }
        }
        if (!most) return; /* every group is one colour already */
        for (i = 0; i < w->count; i++) {
            if (w->own[i] == from) values[w->rgb[i][channel] / 8]++;
        }
        for (cut = group[from].low[channel] / 8; cut < group[from].high[channel] / 8 - 1; cut++) {
            below += values[cut];
            if (2 * below >= group[from].cells) break;
        }
        group[from].cells = 0;
        for (i = 0; i < w->count; i++) {
            if (w->own[i] != from) continue;
            if (w->rgb[i][channel] / 8 > cut) w->own[i] = w->colors;
            join(&group[w->own[i]], w->rgb[i]);
        }
    }
}

static void means(Work* w) {
    s32 round, i, k;

    for (round = 0; round < MEANS; round++) {
        s32 sum[COLORS][4] = {{0}};

        for (i = 0; i < w->count; i++) {
            s32* s = sum[w->own[i]];

            for (k = 0; k < 3; k++) s[k] += w->rgb[i][k];
            s[3]++;
        }
        for (i = 0; i < w->colors; i++) {
            for (k = 0; k < 3 && sum[i][3]; k++) w->color[i][k] = (sum[i][k] + sum[i][3] / 2) / sum[i][3];
        }
        for (i = 0; i < w->count; i++) {
            s32* far = w->far[i];
            s32 nearest = 0;

            for (k = 0; k < w->colors; k++) {
                s32 r = w->rgb[i][0] - w->color[k][0];
                s32 g = w->rgb[i][1] - w->color[k][1];
                s32 bl = w->rgb[i][2] - w->color[k][2];

                far[k] = r * r + g * g + bl * bl;
                if (far[k] < far[nearest]) nearest = k;
            }
            w->own[i] = nearest;
        }
    }
}

/* Each cell's best colour, its own or a neighbour's: the distance to it, less worth for every neighbour that has it. */
static void smooth(Work* w, s32 worth) {
    s32 round, i, k, j;

    for (round = 0; round < 2 * ROUNDS; round++) {
        for (i = 0; i < w->count; i++) {
            u8* at = &w->map[w->y[i] + 1][w->x[i] + 1];
            const u8 next[5] = {w->own[i] + 1, at[-1], at[1], at[-(SIZE + 2)], at[SIZE + 2]};
            s32 best = 0x7FFFFFFF;

            if (((w->x[i] + w->y[i]) ^ round) & 1) continue; /* as on a chessboard: the neighbours stand still */
            if (next[1] == *at && next[2] == *at && next[3] == *at && next[4] == *at) continue;
            for (k = 0; k < 5; k++) {
                s32 cost;

                if (!next[k]) continue;
                cost = w->far[i][next[k] - 1];
                for (j = 1; j < 5; j++) cost -= next[j] == next[k] ? worth : 0;
                if (cost >= best) continue;
                best = cost;
                *at = next[k];
            }
        }
    }
}

static s32 bits(u64 v) {
    v -= v >> 1 & 0x5555555555555555ULL;
    v = (v & 0x3333333333333333ULL) + (v >> 2 & 0x3333333333333333ULL);
    v = (v + (v >> 4)) & 0x0F0F0F0F0F0F0F0FULL;
    return v * 0x0101010101010101ULL >> 56;
}

/* One colour's rectangles. Each begins at its first cell that is still bare and takes the shape that covers the most
 * bare ones, inside what this colour or a later one paints. Returns how many there are now, kept or not. */
static s32 cover(PcTurnFine* fine, s32 count, u64* bare, const u64* later, s32 color) {
    s32 y, h, r;

    for (y = 0; y < SIZE; y++) {
        while (bare[y]) {
            s32 x = __builtin_ctzll(bare[y]);
            s32 w = SIZE, area = 0;
            s32 most = 0, bestW = 0, bestH = 0;
            u64 take;

            for (h = 1; y + h <= SIZE; h++) {
                s32 run = __builtin_ctzll(~(later[y + h - 1] >> x));

                if (run < w) {
                    w = run;
                    if (!w) break;
                    for (area = 0, r = 0; r < h - 1; r++) area += bits(bare[y + r] >> x & ((1ULL << w) - 1));
                }
                area += bits(bare[y + h - 1] >> x & ((1ULL << w) - 1));
                if (area <= most) continue;
                most = area;
                bestW = w;
                bestH = h;
            }
            if (count < PC_TURN_BOXES) fine->box[count] = x | y << 6 | bestW << 12 | bestH << 18 | color << 24;
            count++;
            take = ((1ULL << bestW) - 1) << x;
            for (r = 0; r < bestH; r++) bare[y + r] &= ~take;
        }
    }
    return count;
}

/* All of them, dark to light. Returns how many: they may be too many. */
static s32 paint(const Work* w, PcTurnFine* fine) {
    u64 cells[COLORS][SIZE];
    u64 later[SIZE] = {0};
    u8 order[COLORS];
    s32 count = 0;
    s32 i, k, y;

    __builtin_memset(cells, 0, sizeof(cells));
    for (i = 0; i < w->count; i++) {
        u64 cell = 1ULL << w->x[i];

        cells[w->map[w->y[i] + 1][w->x[i] + 1] - 1][w->y[i]] |= cell;
        later[w->y[i]] |= cell;
    }
    for (i = 0; i < w->colors; i++) {
        s32 light = w->color[i][0] + w->color[i][1] + w->color[i][2];

        for (k = i; k > 0; k--) {
            const u8* before = w->color[order[k - 1]];

            if (before[0] + before[1] + before[2] <= light) break;
            order[k] = order[k - 1];
        }
        order[k] = i;
    }
    for (i = 0; i < w->colors; i++) {
        u64 bare[SIZE];

        for (y = 0; y < SIZE; y++) bare[y] = cells[order[i]][y];
        count = cover(fine, count, bare, later, order[i]);
        for (y = 0; y < SIZE; y++) later[y] &= ~cells[order[i]][y];
    }
    return count;
}

void pcTurnFineMake(PcTurnFine* fine, const u16* cells) {
    Work w;
    s32 count, worth;
    s32 i, k;

    w.count = 0;
    __builtin_memset(w.map, 0, sizeof(w.map));
    __builtin_memset(w.color, 0, sizeof(w.color));
    for (i = 0; i < SIZE * SIZE; i++) {
        if (!cells[i]) continue;
        w.x[w.count] = i % SIZE;
        w.y[w.count] = i / SIZE;
        for (k = 0; k < 3; k++) w.rgb[w.count][k] = (cells[i] >> (5 * k) & 31) << 3;
        w.count++;
    }
    groups(&w);
    means(&w);
    for (i = 0; i < w.count; i++) w.map[w.y[i] + 1][w.x[i] + 1] = w.own[i] + 1;
    __builtin_memcpy(fine->color, w.color, sizeof(fine->color));
    count = paint(&w, fine);
    /* The more there are, the smoother it has to be: a first guess, then more until they are few enough. */
    for (k = 100 * count / PC_TURN_BOXES, worth = WORTH * (k * k / 100) / 100 * (k * k / 100) / 100;
         count > PC_TURN_BOXES && worth < WORTH_MOST; worth = worth * 8 / 5) {
        smooth(&w, worth);
        count = paint(&w, fine);
    }
    fine->count = count <= PC_TURN_BOXES ? count : 0;
}
