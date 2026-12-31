/*
 * Optional enemy information window (F1 > Battles > Enemy info, off by
 * default: pcGameplayEnemyInfo, port/src/system/gameplay.c). drawBattleMode1
 * calls this first each frame, under PLATFORM_PC; with the option off it
 * returns at once and the battle is the PS1's.
 *
 * The same Select shows who acts next (pcGameplayTurnOrder, include/
 * pc_turnorder.h): one press for both, each drawn when it is on.
 *
 * Select toggles the window when it is released on its own (edges of what
 * the pad holds: pcPadHeldRemapped, src/main/pad.c, as the retry prompt
 * reads it; the battle's own reader answers Select with a button code
 * nothing consumes). Select with a shoulder button is a chord of the port's
 * (battle speed's Select+R2, rewind's Select+L2) and toggles nothing
 * (pcGameplaySelectTap, port/src/system/gameplay.c).
 * It stands at the bottom center, in a wide picture too, above the message
 * line and the Deathblows a combo can still end in. Several enemies stand
 * side by side in up to two columns where that keeps it lower, so that it
 * hides less of the fight (placeRows). It gives way to what stands at the
 * edges and to the game's own windows, and while a list of the game's is
 * open there it isn't drawn. The frame is
 * the battle's own dialogue window, built by the battle's own window
 * routines (setupBattleDialogWindow, drawBattleDialogWindow in b_8008B478.c
 * and b_800769E8.c) into a window of ours: they address a window by its
 * slot, so slot 6 points at ours while they run and is put back after;
 * nothing of the game's windows changes.
 *
 * Who: every enemy on the field the game itself would name (its slot
 * filled, not hidden, monsterFlags 0x400 clear: the test around the turn's
 * name label, battleTickMain) and not defeated (its knock-out bit or HP 0:
 * pcEnemyInfoListed, enemyinfo.h), one row each in slot order; while one enemy
 * carries the player's target marker (the spinning cursor:
 * updateCharacterBlinkingTask's mask, b_800B7C28.c, in the command ring,
 * the attack menu and ability, item and Gear target selection) only that
 * one. Each targetable part of a multi-part enemy is its own entity with
 * its own HP.
 *
 * What, from live battle state: the name (currentBattleSpecificStrings
 * through battleMonsterMapping, the string the turn's name label shows; a
 * custom team's fighter from its own bank, pcVersusEnemyText), in
 * the dialogue font (include/pc_hudtext.h: into a RAM image, never VRAM,
 * drawn as opaque TILEs, the letters over their outline, in the font's own
 * colours: fontPalettes, the CLUT of an even text line); current/max HP (sBattleEntity
 * m4C/m4E; a Gear's mA4_gear m60/m64) as the ether menu's EP readout draws
 * its numbers (drawCircleMenuChi_updateSub0Sub3, b_8008B478.c): the
 * dialogue font's digits, from the ten 8-pixel digit images the battle
 * loader renders for the battle (itemLabelsIds, renderItemTargetsLabels:
 * the menus upload them to the text plane; here they are drawn from RAM as
 * the name is), 8 pixels apart, the slash the battle font's 0x71 4 pixels
 * on and 11 down, the readout's own spacing; then each
 * active status the game itself can name: setStatusEffectMessage
 * (b_800941A4.c) names a character's statuses by type 0 = m7C[0], 2 = m7C[2],
 * 5 = m84_statusFlags4[0], 7 = m84_statusFlags4[2], 9 = m84[4] (the words
 * startBattleAttackAnimationVar8_2 sets with those types),
 * setGearStatusEffectMessage (b_8009E268.c) a Gear's by type 0 = gear m7C,
 * 1 = m80_statusFlags2, 3 = m84_statusFlags4 (applyGearStatusEffect). Both
 * are called per set bit with pBattleEntities->m5FC7 saved and restored; a
 * bit they leave unnamed is not shown (nothing is invented). The names are
 * the game's own battle messages (battleAttackNameStrings).
 *
 * The "HP once beaten" option (pcGameplayEnemyInfoKnown): a row's HP is
 * left out until the extras' bestiary record (pcBestiaryKnown,
 * include/pc_bestiary.h: bestiary.txt beside settings.ini, kept across
 * games) says the party has defeated that enemy type before, on this disc
 * and region, with the key the battle reports (set currentBattleConfig[0],
 * type battleMonsterMapping - 1, pcBestiaryBattle). A build without the
 * extras has no record: every HP stays out while the option is on.
 *
 * A versus battle (include/pc_arena.h; the user's rule, xg-htn.35.143): the
 * match's own setting decides, not the Enemy info one: with "Opponent's HP
 * and EP" (arena_opponent_hp, off by default; online the host's for both
 * players) Select toggles the window and it lists the opponent's members
 * with their HP and, under each, their EP (m50/m52 as the ether menu's
 * readout has it, "EP" in the dialogue font; not for a Gear or a member
 * without EP, as many enemies are; in a list too tall for the window EP
 * lines go before any member does, the last member's first), every HP
 * shown (no bestiary rule); without it there is no window at all, so no
 * opponent HP or EP shows. The opponent is the other side from the one this
 * screen shows (mirror.c pcVersusInfoFirst): in a mirror match player 2's
 * copy ("Fei (P2)") on player 1's screen, the party ("Fei", the mirror's
 * strings) on player 2's; in a party against a custom enemy team that team
 * on player 1's screen, the party on player 2's (pcVersusRosterOpponentHud;
 * the battle's strings have no name for its members, so theirs come from
 * gameState.m0_names); in a versus battle against a formation the enemies.
 * Select is read from the pad of the player whose screen this is (both pads
 * on one screen).
 */
#include "common.h"
#include "psyq.h"
#include "main/dialog.h"
#include "main/battle.h"
#include "main/sprite.h"
#include "battle/battle.h"
#include "pc_wide.h"
#include "pc_bestiary.h"
#include "pc_arena.h"
#include "versus.h"
#include "pc_gameplay.h"
#include "pc_hudtext.h"
#include "pc_host.h"
#include "pc_modelportrait.h"
#include "pc_game.h"
#include "enemyinfo.h"
#include "turnclock.h"

struct XgSandbox;
struct XgSandbox* xgSandboxCurrent(void); /* the battle viewer's world (port/src/extras/sandbox.c) */
extern u8 currentBattleMode, drawBattleMode1Disabled;
extern u8 currentBattleConfig[0x20]; /* [0]: the enemy set */
s32 pcPadHeldRemapped(void);   /* src/main/pad.c */
s32 pcPadHeldRemappedPort(s32 port);
extern BattleBss_800CCCE8* pBattleEntities;
extern u8* battleAttackNameStrings;
extern u8* currentBattleSpecificStrings; /* this battle's strings: the enemies' names */
extern u8 battleMonsterMapping[11];      /* an entity's name string in them */
extern u8 isEntityReadyForBattle[11];
extern u16 partyMemberSpritesOffset[9];
extern u16 updateTargetSelectionMarkerSub0_var0; /* the marked targets, one bit per entity */
extern void* battleFont;
extern s32 g_playTimeInVsync; /* play time in vsyncs: a gap means another battle, or the window was hidden */
void setStatusEffectMessage(u8 type, u16 flag);
void setGearStatusEffectMessage(u8 type, u16 mask);
s32 battleSetupStringInPolyFT4Large(s32 character, POLY_FT4 (*polys)[2], s16 x, s16 y);
s32 battleSetupStringInPolyFT4Small(s32 character, POLY_FT4 (*polys)[2], s16 x, s16 y);
void battleSetupTextPoly(POLY_FT4* p);
void tintFT4(POLY_FT4* poly, s32 from, s32 to, u8 color);
void battleRenderPolyArray(POLY_FT4* p, s32 count, s32 oddOrEven);
void setupBattleDialogWindow(u8 idx);
void drawBattleDialogWindow(u8 idx, u16 x, u16 y, u16 w, u16 h);

#define WIN_SLOT 6        /* the window slot lent to ours while the game's routines build it */
#define WIN_CENTER 0xA0   /* the middle of the game's 320 pixels, and so of every wide picture */
#define WIN_BORDER 8      /* the frame around the inner edges below */
#define WIN_RIGHT 0x134   /* the inner right edge at the farthest */
#define WIN_BOTTOM 0xBC   /* the inner bottom edge: above the message line and a combo's buttons */
#define COMBO_LINE 16     /* each further Deathblow the game lists above those buttons, three at most */
#define WIN_TOP_MIN 0x48  /* never above the turn's name label window */
#define WIN_TOP_TEAM 0x60 /* nor above a team's second line of boxes */
#define WIN_APART 12      /* how far the game's windows stay away */
#define ORDER_ROOM 28     /* the column of who acts next, at the right edge */
#define GAUGE_RIGHT 0x16  /* the turn gauge, at the left edge */
#define RING_RIGHT 0x68   /* the command ring with its words, there too */
#define RING_BOTTOM 0x60
#define RING_LOWER 16     /* player 2's, in a mirror match (mirror.c) */
#define PANEL_RIGHT 0x5C  /* a Gear's attack level and fuel, in the lower left corner */
#define PANEL_TOP 0xA8
#define MESSAGE_SLOT 4    /* the message line's window */
#define AMMO_TOP 0xA8     /* Billy's ammunition, in slot 0 beside his attack menu; a list there begins higher */
#define WIN_PAD_X 8
#define WIN_PAD_Y 6
#define WIN_GAP 8         /* between the longest name and the HP */
#define WIN_COLUMN_GAP 16 /* between two columns of enemies */
#define ROW_H 14          /* a name line (the dialogue font's 13 rows) */
#define STATUS_H 12
#define STATUS_INDENT 8
#define ENEMIES 8         /* entities 3..10 */
#define FIRST_ENEMY 3
#define BATTLE_SLOTS (FIRST_ENEMY + ENEMIES)
#define PARTY 3           /* a versus battle on player 2's screen: entities 0..2 */
#define STATUSES 4        /* status lines per enemy at most */
#define STRIDE PC_HUDTEXT_STRIDE
#define ROWS PC_HUDTEXT_ROWS
#define TILES 4000
#define HP_DIGITS 10      /* each value is a u32: scaled Gear HP can exceed 99999 */
#define HP_CELL 8         /* a digit cell: the EP readout's pitch */
#define HP_SLASH 8        /* the slash's room between the numbers (0x114..0x11C there) */
#define HP_SLASH_DX 4     /* the slash glyph's anchor in it */
#define HP_SLASH_DY 11    /* and below the digits' top (0xC6 -> 0xD1 there) */
#define HP_STRIDE ((2 | 1) + 3) /* a digit image: renderString at 2 units, (width | 1) + 3 halfwords a row */
#define NO_NAME 0xFF
#define NAME_GEAR 0x80    /* in nameId: a custom team's fighter in its Gear, which has another name */
#define NAME_MEMBER 0x40  /* nameId of the party's slot 0 against a custom team: apart from the team's ids */

typedef struct {
    u8 nameId;              /* the name rendered in nameImage, NO_NAME for none */
    u8 statusCount;         /* statuses rendered in statusImage */
    u8 statusIds[STATUSES];
    s32 nameWidth;
    s32 statusWidth[STATUSES];
    u16 nameImage[STRIDE * ROWS];
    u16 statusImage[STATUSES][STRIDE * ROWS];
} EnemyText;

/* A readout: a value and its maximum, as digits. */
typedef struct {
    u8 digits[2 * HP_DIGITS]; /* the value's then the maximum's */
    s32 hpCount;          /* the value's digits */
    s32 maxCount;
} Readout;

typedef struct {
    const EnemyText* text;
    u8 statusCount; /* shown (dropped when the window would not fit) */
    u8 hpShown;     /* the HP readout (not before a win, under the option) */
    u8 epShown;     /* the EP line (a versus battle's opponent) */
    Readout hp;
    Readout ep;
} Row;

/* Rows one below the other. */
typedef struct {
    s32 first;
    s32 end; /* the row after its last */
    s32 width;
    s32 height;
} RowColumn;

/* The window with its rows in one column or in two side by side. */
typedef struct {
    RowColumn columns[2]; /* the second without rows when there is one */
    s32 x, y, w, h;       /* the inner edges; h 0: no room */
} Place;

static EnemyText texts[BATTLE_SLOTS];
static POLY_FT4 slashPolys[ENEMIES][2];
static POLY_FT4 epSlashPolys[ENEMIES][2];
static u16 epImage[STRIDE * ROWS]; /* "EP" */
static s32 epWidth = -1;          /* -1: to render */
static TILE tiles[2][TILES];
static sBattleDialogWindow frame;
static DR_MODE restoreMode[2];
/* Older games toggle this saved value with XOR 1. Keep it a boolean even
 * when the column is on by itself, or the list is open behind a menu. */
static s32 shown;
static s32 previousHeld;
static int selectChord; /* Select is part of a chord until it is released (pcGameplaySelectTap) */
static s32 lastDrawn = -1000; /* g_playTimeInVsync at the last frame drawn */

/* The message for one status bit of one word, by the game's own mapping. */
static u8 statusName(s32 gear, u8 type, u16 bit) {
    u8 saved = pBattleEntities->m5FC7_battleTickMain_var1;
    u8 id;

    pBattleEntities->m5FC7_battleTickMain_var1 = 0;
    if (gear) {
        setGearStatusEffectMessage(type, bit);
    } else {
        setStatusEffectMessage(type, bit);
    }
    id = pBattleEntities->m5FC7_battleTickMain_var1;
    pBattleEntities->m5FC7_battleTickMain_var1 = saved;
    return id;
}

/* The named statuses of entity e, in the game's word and bit order. */
static s32 collectStatuses(sBattleEntity* e, u8* ids) {
    static const u8 baseTypes[5] = {0, 2, 5, 7, 9};
    static const u8 gearTypes[3] = {0, 1, 3};
    u16 words[5];
    const u8* types;
    s32 count = 0;
    s32 words_n;
    s32 i;
    s32 j;
    s32 k;
    s32 gear = (e->m15A_flags & 0x80) != 0;

    if (gear) {
        words[0] = e->mA4_gear.m7C_statusFlags;
        words[1] = e->mA4_gear.m80_statusFlags2;
        words[2] = e->mA4_gear.m84_statusFlags4;
        types = gearTypes;
        words_n = 3;
    } else {
        words[0] = e->m0_base.m7C_statusFlags[0];
        words[1] = e->m0_base.m7C_statusFlags[2];
        words[2] = e->m0_base.m84_statusFlags2[0];
        words[3] = e->m0_base.m84_statusFlags2[2];
        words[4] = e->m0_base.m84_statusFlags2[4];
        types = baseTypes;
        words_n = 5;
    }
    for (i = 0; i < words_n; i++) {
        for (j = 15; j >= 0; j--) {
            u8 id;
            if (!(words[i] & (1 << j))) {
                continue;
            }
            id = statusName(gear, types[i], 1 << j);
            if (id == 0) {
                continue;
            }
            for (k = 0; k < count && ids[k] != id; k++) {
            }
            if (k == count && count < STATUSES) {
                ids[count++] = id;
            }
        }
    }
    return count;
}

/* A rendered line (stride halfwords a row) as TILE runs at x, y; the tiles
 * used so far, updated. */
static s32 drawImage(OTag* ot, s32 used, const u16* img, s32 stride, s32 width, s32 x, s32 y, int texClass) {
    return pcHudTextDraw(ot, tiles[D_800CCB04.m30_battleOddOrEven], used, TILES, img, stride, width, x, y, 0, texClass);
}

/* Names, statuses and readouts share the Battle HUD look. Keep the
 * general text setting when the HUD needs no filtered image. */
static int infoTextClass(void) {
    return pcPreLookSampled(PC_TEX_BATTLE_HUD) ? PC_TEX_BATTLE_HUD : PC_TEX_TEXT;
}

static s32 drawText(OTag* ot, s32 used, const u16* img, s32 width, s32 x, s32 y) {
    return drawImage(ot, used, img, STRIDE, width, x, y, infoTextClass());
}

/* A readout's digits, the value's then the maximum's, most significant first. */
static void hpDigits(u32 hp, u32 maxHp, Readout* r) {
    u32 values[2];
    s32 counts[2];
    s32 n = 0;
    s32 j;

    values[0] = hp;
    values[1] = maxHp;
    for (j = 0; j < 2; j++) {
        u32 v = values[j];
        s32 i = 0;
        u8 d[HP_DIGITS];
        do {
            d[i++] = (u8)(v % 10);
            v /= 10;
        } while (v != 0);
        counts[j] = i;
        while (i > 0) {
            r->digits[n++] = d[--i];
        }
    }
    r->hpCount = counts[0];
    r->maxCount = counts[1];
}

static s32 readoutWidth(const Readout* r) {
    return (r->hpCount + r->maxCount) * HP_CELL + HP_SLASH;
}

static s32 hpWidthOf(const Row* r) {
    return r->hpShown ? readoutWidth(&r->hp) : 0;
}

/* The readout at x, y (the digits' top), as the EP readout is drawn, its
 * slash in slash; the tiles used so far, updated. */
static s32 drawHp(OTag* ot, s32 odd, s32 used, const Readout* r, POLY_FT4 (*slash)[2], s32 x, s32 y) {
    s32 k;
    int texClass = infoTextClass();

    for (k = 0; k < r->hpCount + r->maxCount; k++) {
        const u16* img = itemLabelsIds[r->digits[k]].m0_image;
        if (img != NULL) {
            used = drawImage(ot, used, img, HP_STRIDE, HP_CELL, x, y, texClass);
        }
        x += HP_CELL;
        if (k == r->hpCount - 1) {
            battleSetupStringInPolyFT4Large(0x71, slash, (s16)(x + HP_SLASH_DX), (s16)(y + HP_SLASH_DY));
            pcBattleHudGlyphPrim(&slash[0][odd]);
            battleRenderPolyArray(slash[0], 1, odd);
            x += HP_SLASH;
        }
    }
    return used;
}

static void entityHp(const sBattleEntity* e, Readout* hp) {
    u32 value;
    u32 maxHp;

    pcEnemyInfoHp(e, &value, &maxHp);
    hpDigits(value, maxHp, hp);
}

/* Enemy rosters occupy slots 3..10. Use the party HUD without its AP row. */
#define ROSTER_TIME_W 56
#define ROSTER_PORTRAIT_SIZE PC_ARENA_BATTLE_PORTRAIT_SIZE
#define ROSTER_PORTRAIT_RIM PC_ARENA_BATTLE_PORTRAIT_RIM
#define ROSTER_PORTRAIT_PARTS 63 /* the sprite actor's six-bit part count */
#define ROSTER_PORTRAIT_PIXELS (ROSTER_PORTRAIT_SIZE * ROSTER_PORTRAIT_SIZE)
#define ROSTER_PORTRAITS_VISIBLE 5

typedef struct {
    OTag* ot;
    s32 odd;
    s32 wideX;
} RosterHud;

static TILE rosterPortraits[ENEMIES][2][2];
typedef struct {
    u16 palette[256];
    u8 pixels[ROSTER_PORTRAIT_PIXELS];
    u8 ready;
    u8 tried; /* in the tail padding: even an empty capture belongs to this battle */
} RosterSpritePortrait;

static RosterSpritePortrait rosterSpritePortrait[ENEMIES];
static POLY_FT4 rosterPortraitDraw[ENEMIES][2];
static s32 rosterPortraitSlot[ROSTER_PORTRAITS_VISIBLE];
static POLY_FT4 rosterHp[ENEMIES][40][2];
static POLY_GT4 rosterTimeBar[ENEMIES][2];
static POLY_FT4 rosterTimer[ENEMIES][12][2];
static POLY_FT4 rosterAp[ROSTER_PORTRAITS_VISIBLE][16][2];
/* Mixed battles use both sprite strips. These portraits draw from their
 * native palette without borrowing any of the sprites' VRAM. */
static TILE mixedPortraitDraw[ROSTER_PORTRAITS_VISIBLE][2][ROSTER_PORTRAIT_PIXELS];

void pcBattleRosterHudReset(void) {
    __builtin_memset(rosterSpritePortrait, 0, sizeof(rosterSpritePortrait));
    __builtin_memset(rosterPortraitSlot, -1, sizeof(rosterPortraitSlot));
}

/* The original tiles are packed into 4-bit or 8-bit texture pages. Sample
 * the loaded pages and CLUTs at native resolution, including shared tiles. */
static u16 rosterSpritePixel(const u16 (*vram)[1024], const SubSprite* p,
                             const SpriteActorCore* actor, s32 u, s32 v) {
    const SpriteVramData* sprite = actor->m24_vramData;
    const u16* cluts = (const u16*)sprite->mC_clutData;
    s32 depth = (p->mA_tpage >> 7) & 1;
    s32 bits = 4 << depth;
    s32 shift = 2 - depth;
    s32 x = (p->mA_tpage & 15) * 64 + (u >> shift);
    s32 y = (p->mA_tpage & 16) * 16 + v;
    u16 word = vram[y & 511][x & 1023];
    s32 color = (word >> ((u & ((1 << shift) - 1)) * bits)) & ((1 << bits) - 1);
    s32 clutX = (p->mC_clut & 63) * 16 + color;
    s32 clutY = (p->mC_clut >> 6) & 511;
    s32 offset = clutX - sprite->m8_clut.vx;

    /* The intro fades the battle's live CLUTs. For the actor's own row,
     * sample the selected palette from the original animation bundle. */
    if (clutY == sprite->m8_clut.vy && cluts != NULL && offset >= 0 && offset < *cluts * 16) {
        return cluts[2 + *cluts * actor->m3C_x14 * 16 + offset];
    }
    return vram[clutY][clutX & 1023];
}

/* Fit the body, leaving one pixel for thin edges. A long tail or antenna
 * can stand well above the first substantial row. */
static s32 bodySpan(const u8* ink, s32 width, s32* start) {
    s32 peak = 0;
    s32 first = 0, last = ROSTER_PORTRAIT_SIZE - 1;
    s32 i;

    for (i = 0; i < ROSTER_PORTRAIT_SIZE; i++) {
        if (ink[i] > peak) peak = ink[i];
    }
    if (!peak) return 0;
    while (4 * ink[first] < peak) first++;
    while (4 * ink[last] < peak) last--;
    if (width && width >= last - first) {
        for (i = first; 2 * ink[i] < peak; i++) {}
        if (i - first > 5) first = i;
    }
    if (first && ink[first - 1]) first--;
    /* Keep the head on a long neck or a very flat body. */
    if (width && (last - first < 8 || width < last - first)) {
        while (first && ink[first - 1]) first--;
    }
    if (last + 1 < ROSTER_PORTRAIT_SIZE && ink[last + 1]) last++;
    *start = first;
    return last - first + 1;
}

/* The enemy faces left here. Trim at the tail or feet when the body is
 * more than twice as long as it is wide. Keep the clear outer pixel. */
static void frameOrderSprite(u16* pixels) {
    u8 rows[ROSTER_PORTRAIT_SIZE] = {0}, columns[ROSTER_PORTRAIT_SIZE] = {0};
    u16 framed[ROSTER_PORTRAIT_PIXELS] = {0};
    const s32 size = ROSTER_PORTRAIT_SIZE;
    const s32 fit = size - 2 * ROSTER_PORTRAIT_RIM;
    s32 left, top, w, h, side, x, y;

    for (y = 0; y < size; y++) {
        for (x = 0; x < size; x++) {
            if (pixels[y * size + x]) {
                columns[x]++;
                rows[y]++;
            }
        }
    }
    w = bodySpan(columns, 0, &left);
    h = bodySpan(rows, w, &top);
    if (!w || !h) return;
    side = w > h ? w : h;
    if (side > 2 * w) side = 2 * w;
    if (side > 2 * h) side = 2 * h;
    /* When cutting width, leave three quarters of the excess at the tail. */
    left += (w - side) / (w < side ? 2 : 4);
    if (h < side) top += (h - side) / 2;
    for (y = 0; y < fit; y++) {
        s32 v = top + (2 * y + 1) * side / (2 * fit);
        if (v < 0 || v >= size) continue;
        for (x = 0; x < fit; x++) {
            s32 u = left + (2 * x + 1) * side / (2 * fit);
            if (u < 0 || u >= size) continue;
            framed[(y + ROSTER_PORTRAIT_RIM) * size + x + ROSTER_PORTRAIT_RIM] = pixels[v * size + u];
        }
    }
    for (x = 0; x < ROSTER_PORTRAIT_PIXELS; x++) pixels[x] = framed[x];
}

/* The sprite's parts on a clear canvas, canvasSize pixels each way: the whole
 * figure fitted in, the rim left clear. Returns 0 when it has none. */
static s32 drawActorParts(u16* canvas, s32 canvasSize, const SpriteActorCore* actor, const u16 (*vram)[1024],
                          s32 flipX) {
    const SubSprite* parts = actor->m20_object->m30_subSprites;
    RECT bounds[ROSTER_PORTRAIT_PARTS];
    const s32 fit = canvasSize - 2 * ROSTER_PORTRAIT_RIM * (canvasSize / ROSTER_PORTRAIT_SIZE);
    s32 count = actor->m40_draw.bits.x2_subSpriteCount;
    s32 left = 32767, top = 32767, right = -32768, bottom = -32768;
    s32 size, marginX, marginY;
    s32 i;

    for (i = 0; i < count; i++) {
        const SubSprite* part = &parts[i];
        const SubgroupTransform* groups = actor->m20_object->m34_perSubgroupTransform;
        s32 x = part->m0_offsetX;
        s32 y = part->m2_offsetY;
        s32 w = part->m6_width + part->m8_widthAdjust;
        s32 h = part->m7_height + part->m9_heightAdjust;

        bounds[i].w = 0;
        if (w <= 0 || h <= 0 || part->m6_width == 0 || part->m7_height == 0) continue;
        if (groups != NULL) {
            const SubgroupTransform* group = &groups[part->m14_attrs.bits.x0_transformId];
            x += group->m0_translateX;
            y += group->m1_translateY;
        }
        bounds[i] = (RECT){x, y, w, h};
        if (x < left) left = x;
        if (y < top) top = y;
        if (x + w > right) right = x + w;
        if (y + h > bottom) bottom = y + h;
    }
    if (right <= left || bottom <= top) return 0;

    size = right - left > bottom - top ? right - left : bottom - top;
    marginX = (canvasSize - (right - left) * fit / size) / 2;
    marginY = (canvasSize - (bottom - top) * fit / size) / 2;
    for (i = count - 1; i >= 0; i--) {
        const SubSprite* part = &parts[i];
        const RECT* rect = &bounds[i];
        s32 x0, y0, x1, y1;
        s32 x, y;

        if (rect->w == 0) continue;
        x0 = marginX + (rect->x - left) * fit / size;
        y0 = marginY + (rect->y - top) * fit / size;
        x1 = marginX + (rect->x + rect->w - left) * fit / size;
        y1 = marginY + (rect->y + rect->h - top) * fit / size;
        if (x0 == x1 || y0 == y1) continue;

        for (y = y0; y < y1; y++) {
            s32 v = (2 * (y - y0) + 1) * part->m7_height / (2 * (y1 - y0));
            if (part->m14_attrs.bits.x5_tileFlipY) v = part->m7_height - 1 - v;
            for (x = x0; x < x1; x++) {
                s32 u = (2 * (x - x0) + 1) * part->m6_width / (2 * (x1 - x0));
                s32 dst = flipX ? canvasSize - 1 - x : x;
                u16 color;
                if (part->m14_attrs.bits.x4_tileFlipX) u = part->m6_width - 1 - u;
                color = rosterSpritePixel(vram, part, actor, (part->m4_texcoordX + u) & 255,
                                         (part->m5_texcoordY + v) & 255);
                if (color != 0) canvas[y * canvasSize + dst] = color;
            }
        }
    }
    return 1;
}

#define ORDER_FINER 8 /* the sprite for the finer picture, so many times as large */

/* The finer picture's cells, from the sprite drawn larger: its whole outline, as large as fits with a cell clear
 * round it inside the dark line. A cell is the mean of what it covers, clear unless half has ink. */
static void finerOrderSprite(u16* cells, const SpriteActorCore* actor, const u16 (*vram)[1024], s32 flipX) {
    u16 canvas[ROSTER_PORTRAIT_PIXELS * ORDER_FINER * ORDER_FINER] = {0};
    const s32 size = ROSTER_PORTRAIT_SIZE * ORDER_FINER;
    const s32 rim = PC_TURN_FINE / PC_TURN_PICTURE + 1;
    const s32 fit = PC_TURN_FINE - 2 * rim;
    s32 left = size, top = size, right = 0, bottom = 0;
    s32 side, x, y, k;

    __builtin_memset(cells, 0, PC_TURN_FINE * PC_TURN_FINE * sizeof(*cells));
    drawActorParts(canvas, size, actor, vram, flipX);
    for (y = 0; y < size; y++) {
        for (x = 0; x < size; x++) {
            if (!canvas[y * size + x]) continue;
            if (x < left) left = x;
            if (x >= right) right = x + 1;
            if (y < top) top = y;
            bottom = y + 1;
        }
    }
    side = right - left > bottom - top ? right - left : bottom - top;
    if (side < fit) side = fit; /* a pixel or more for a cell */
    left = (left + right - side) / 2;
    top = (top + bottom - side) / 2;
    for (y = 0; y < fit; y++) {
        for (x = 0; x < fit; x++) {
            s32 sum[3] = {0, 0, 0};
            s32 ink = 0, all = 0;
            s32 u, v;
            u16 color = 0x8000;

            for (v = top + y * side / fit; v < top + (y + 1) * side / fit; v++) {
                for (u = left + x * side / fit; u < left + (x + 1) * side / fit; u++) {
                    all++;
                    if (u < 0 || v < 0 || u >= size || v >= size || !canvas[v * size + u]) continue;
                    ink++;
                    for (k = 0; k < 3; k++) sum[k] += canvas[v * size + u] >> (5 * k) & 31;
                }
            }
            if (!ink || 2 * ink < all) continue;
            for (k = 0; k < 3; k++) color |= (sum[k] + ink / 2) / ink << (5 * k);
            cells[(y + rim) * PC_TURN_FINE + x + rim] = color;
        }
    }
}

/* cells: for the order, the finer picture's too, or NULL. */
static void captureRosterPortrait(RosterSpritePortrait* portrait, const SpriteActorCore* actor,
                                  const u16 (*vram)[1024], s32 forOrder, u16* cells) {
    u16 silhouette[ROSTER_PORTRAIT_PIXELS] = {0};
    s32 count = 1; /* Palette entry 0 is transparent. */
    s32 flipX;
    s32 i;

    /* The roster's sprite faces right. For the order, store it facing left
     * like the models. Keep the frame's own mirror bit in either case. */
    flipX = actor->mAC_x3 ^ forOrder;

    if (!drawActorParts(silhouette, ROSTER_PORTRAIT_SIZE, actor, vram, flipX)) return;
    if (cells != NULL) finerOrderSprite(cells, actor, vram, flipX);
    if (forOrder) frameOrderSprite(silhouette);
    for (i = 0; i < ROSTER_PORTRAIT_PIXELS; i++) {
        u16 color = silhouette[i];
        s32 entry;
        for (entry = 0; entry < count && portrait->palette[entry] != color; entry++) {}
        if (entry == count && count < 256) portrait->palette[count++] = color;
        if (entry == 256) {
            s32 distance = 32767;
            s32 c;
            /* Several differently coloured parts can exceed one CLUT. */
            for (c = 1; c < 256; c++) {
                u16 p = portrait->palette[c];
                s32 r = (color & 31) - (p & 31);
                s32 g = ((color >> 5) & 31) - ((p >> 5) & 31);
                s32 b = ((color >> 10) & 31) - ((p >> 10) & 31);
                s32 delta = r * r + g * g + b * b;
                if (delta < distance) {
                    distance = delta;
                    entry = c;
                }
            }
        }
        portrait->pixels[i] = entry;
    }
    portrait->ready = count > 1;
}

/* The textures and palettes, without the two screens beside them: those would
 * wait for the card, which is still drawing one. */
static void readTextures(u16* vram) {
    gpuReadVramPart(vram, 320, 0, 704, 512);
    gpuReadVramPart(vram, 0, 448, 320, 64);
}

/* A team keeps its ready portraits. The order requests a new one only for a
 * place without a picture, including when another enemy took that slot. A 3D
 * model and a finer picture take longer: one a call each, the next ones are
 * asked for again. */
static u16 captureRosterPortraits(u16 wanted, PcTurnPortrait* order) {
    static u16 snapshot[512][1024];
    u16 tried = 0;
    s32 models = 0, finer = 0;
    s32 i;
    for (i = pcArenaRosterFirstEnemy() - FIRST_ENEMY; i < ENEMIES; i++) {
        s32 slot = i + FIRST_ENEMY;
        RosterSpritePortrait* portrait = &rosterSpritePortrait[i];
        const SpriteActorCore* actor;
        const sLoadedMechas* model = order != NULL ? battleMechas[slot] : NULL; /* a team's boxes show sprites only */
        u16* cells = order != NULL && !finer ? order[slot].cells : NULL;
        s32 drawn;
        if ((!(wanted & (1 << slot)) && cells == NULL) || (order == NULL && portrait->ready) ||
            !isBattleSlotFilled.m0_isBattleSlotFilled[slot] ||
            pcArenaRosterPortrait(slot, NULL) != NULL) continue;
        actor = battleBssBlock.m8C8C_spriteActorCores[slot];
        if (model == NULL &&
            (actor == NULL || actor->m3C_x0_type != 1 || actor->m24_vramData == NULL ||
             actor->m20_object == NULL || actor->m20_object->m30_subSprites == NULL ||
             actor->m40_draw.bits.x2_subSpriteCount == 0 ||
             actor->m44_currentAnimationBundle != actor->m48_defaultAnimationBundle)) continue;
        if (model != NULL && models++) continue;
        if (!tried) readTextures(snapshot[0]);
        tried |= 1 << slot;
        portrait->ready = 0;
        if (model != NULL) {
            drawn = pcModelPortrait(model, snapshot, portrait->palette, portrait->pixels, cells);
        } else {
            captureRosterPortrait(portrait, actor, snapshot, order != NULL, cells);
            drawn = portrait->ready;
        }
        if (order != NULL) {
            portrait->tried = 1;
            finer |= cells != NULL;
            order[slot].cells = drawn ? cells : NULL;
            if (drawn) {
                order[slot].palette = portrait->palette;
                order[slot].pixels = portrait->pixels;
                order[slot].size = model != NULL ? PC_TURN_PICTURE : ROSTER_PORTRAIT_SIZE;
            }
        }
    }
    return tried;
}

/* Enemy-only Versus has no party actors. Borrow the first row of their
 * sprite strip and the unused party portrait/actor CLUTs for the visible
 * five 8-bit portraits. */
static const s16 rosterPortraitClutY[ROSTER_PORTRAITS_VISIBLE] = {0x1F9, 0x1F8, 0x1F7, 0x1C0, 0x1C1};

/* Both HUD renderers use the fighter's owning side, independent of the
 * camera angle, the attacking actor or the screen used to view the match. */
static s32 rosterPortraitColumn(s32 side, s32 x) {
    return side == 0 ? x : ROSTER_PORTRAIT_SIZE - 1 - x;
}

static void prepareRosterPortraits(const s32* slots, s32 count) {
    s32 uploading = 0;
    s32 i;
    for (i = 0; i < count; i++) {
        s32 slot = slots[i];
        const u16* palette;
        const u8* pixels;
        u8 oriented[ROSTER_PORTRAIT_PIXELS];
        RECT rect;
        if (rosterPortraitSlot[i] == slot) continue;
        pixels = pcArenaRosterPortrait(slot, &palette);
        if (pixels == NULL) {
            RosterSpritePortrait* fallback = &rosterSpritePortrait[slot - FIRST_ENEMY];
            if (!fallback->ready) continue;
            pixels = fallback->pixels;
            palette = fallback->palette;
        }
        if (!uploading) {
            hwClockHold(1);
            pcGpuQuiet(1);
            uploading = 1;
        }
        rect = (RECT){0, rosterPortraitClutY[i], 256, 1};
        LoadImage(&rect, (void*)palette);
        rect = (RECT){0x100 + i * (ROSTER_PORTRAIT_SIZE / 2), 0x1C0, ROSTER_PORTRAIT_SIZE / 2, ROSTER_PORTRAIT_SIZE};
        s32 side = pcArenaRosterSide(slot), y, x;
        for (y = 0; y < ROSTER_PORTRAIT_SIZE; y++) {
            for (x = 0; x < ROSTER_PORTRAIT_SIZE; x++) {
                oriented[y * ROSTER_PORTRAIT_SIZE + x] = pixels[y * ROSTER_PORTRAIT_SIZE + rosterPortraitColumn(side, x)];
            }
        }
        LoadImage(&rect, oriented);
        rosterPortraitSlot[i] = slot;
    }
    if (uploading) {
        pcGpuQuiet(0);
        hwClockHold(0);
    }
}

static void drawMixedPortrait(const RosterHud* hud, s32 index, s32 slot, s32 x, s32 y, s32 rim) {
    const u16* palette;
    const u8* pixels;
    TILE* tile = mixedPortraitDraw[index][hud->odd];
    s32 side = pcArenaRosterSide(slot);
    s32 endPixel = ROSTER_PORTRAIT_SIZE - rim;
    s32 row, col;

    if (slot < pcArenaRosterFirstEnemy()) {
        pixels = pcVersusSavedPortrait(slot, &palette);
    } else {
        pixels = pcArenaRosterPortrait(slot, &palette);
        if (pixels == NULL && rosterSpritePortrait[slot - FIRST_ENEMY].ready) {
            pixels = rosterSpritePortrait[slot - FIRST_ENEMY].pixels;
            palette = rosterSpritePortrait[slot - FIRST_ENEMY].palette;
        }
    }
    if (pixels == NULL) return;
    for (row = rim; row < endPixel; row++) {
        const u8* line = pixels + row * ROSTER_PORTRAIT_SIZE;
        for (col = rim; col < endPixel;) {
            u16 color = palette[line[rosterPortraitColumn(side, col)]];
            s32 end = col + 1;
            while (end < endPixel && palette[line[rosterPortraitColumn(side, end)]] == color) end++;
            if (color != 0 && (color & 0x7FFF) != 0x7FFF) {
                setlen(tile, 3);
                setcode(tile, 0x60);
                setRGB0(tile, (color & 31) << 3, ((color >> 5) & 31) << 3, ((color >> 10) & 31) << 3);
                tile->x0 = x + col;
                tile->y0 = y + row;
                tile->w = end - col;
                tile->h = 1;
                AddPrim(hud->ot, tile);
                pcWidePrim(tile++, hud->wideX, 0);
            }
            col = end;
        }
    }
}

static void drawPortraitSquare(const RosterHud* hud, TILE* tile, s32 x, s32 y, s32 size, u8 r, u8 g, u8 b) {
    setlen(tile, 3);
    setcode(tile, 0x60);
    setRGB0(tile, r, g, b);
    tile->x0 = x;
    tile->y0 = y;
    tile->w = tile->h = size;
    AddPrim(hud->ot, tile);
    pcWidePrim(tile, hud->wideX, 0);
}

static void drawRosterPortrait(const RosterHud* hud, s32 index, s32 slot, s32 x, s32 y) {
    TILE* box = rosterPortraits[index][hud->odd];
    s32 rim = slot < pcArenaRosterFirstEnemy() ? 0 : ROSTER_PORTRAIT_RIM;
    s32 size = ROSTER_PORTRAIT_SIZE - 2 * rim;

    if (battleVar0->m6415_drawHighlight && slot == battleVar2->m2D3_currentEntityTurn) {
        POLY_F4* pulse = &battleVar0->m63C8_portraitHighlight[hud->odd];
        s32 level = battleVar0->m6410_highlightLevel;
        setXYWH(pulse, x, y, ROSTER_PORTRAIT_SIZE, ROSTER_PORTRAIT_SIZE);
        setRGB0(pulse, level, level, level);
        /* The sort order draws the background and portrait before this overlay. */
        AddPrim(hud->ot, pulse);
        AddPrim(hud->ot, &battleVar0->m63F8_portraitHighlightDrMode[hud->odd]);
        pcWidePrim(pulse, hud->wideX, 0);
    }

    if (pcArenaRosterMixed() || pcVersusRosterOpponentHud()) {
        drawMixedPortrait(hud, index, slot, x, y, rim);
    } else if (rosterPortraitSlot[index] == slot) {
        POLY_FT4* p = &rosterPortraitDraw[index][hud->odd];
        s32 u = index * ROSTER_PORTRAIT_SIZE + rim;
        s32 v = 0xC0 + rim;
        SetPolyFT4(p);
        SetShadeTex(p, 1);
        setXY4(p, x + rim, y + rim, x + rim + size, y + rim,
               x + rim, y + rim + size, x + rim + size, y + rim + size);
        setUV4(p, u, v, u + size, v, u, v + size, u + size, v + size);
        p->tpage = GetTPage(1, 0, 0x100, 0x1C0);
        p->clut = GetClut(0, rosterPortraitClutY[index]);
        pcTextureClass(p, PC_TEX_BATTLE_PORTRAIT);
        AddPrim(hud->ot, p);
        pcWidePrim(p, hud->wideX, 0);
    }

    drawPortraitSquare(hud, &box[0], x + rim, y + rim, size, 0xFF, 0xFF, 0xFF);
    /* The saved portraits already have their inner rim in the TIM. */
    if (rim != 0) {
        drawPortraitSquare(hud, &box[1], x, y, ROSTER_PORTRAIT_SIZE, 0x28, 0x18, 0x08);
    }
}

/* Use the party's large numbers, slash, advance and warning colours.
 * Fit long readouts horizontally inside their column without reducing
 * the height of the original glyphs. */
static void drawRosterHp(const RosterHud* hud, s32 index, s32 slot, s32 x, s32 y, s32 width) {
    const sBattleEntity* actor = &battleEntities.m0_entities[slot];
    POLY_FT4 (*polys)[2] = rosterHp[index];
    Readout hp;
    u32 value;
    u32 maxHp;
    s32 count = 0;
    s32 digits;
    s32 naturalWidth;
    u8 tint;
    s32 k;

    pcEnemyInfoHp(actor, &value, &maxHp);
    hpDigits(value, maxHp, &hp);
    digits = hp.hpCount + hp.maxCount;
    naturalWidth = (digits + 1) * HP_CELL;
    for (k = 0; k <= digits; k++) {
        s32 glyph = k == hp.hpCount ? 0x71 : 0x67 + hp.digits[k - (k > hp.hpCount)];
        count += battleSetupStringInPolyFT4Large(glyph, &polys[count], x + k * HP_CELL, y);
    }
    tint = value <= maxHp / 8 ? 2 : value <= maxHp / 4 ? 1 : 0;
    if (tint) tintFT4(polys[0], 0, count, tint);
    for (k = 0; k < count; k++) {
        POLY_FT4* poly = &polys[k][hud->odd];
        if (naturalWidth > width) {
            poly->x0 = x + (poly->x0 - x) * width / naturalWidth;
            poly->x1 = x + (poly->x1 - x) * width / naturalWidth;
            poly->x2 = x + (poly->x2 - x) * width / naturalWidth;
            poly->x3 = x + (poly->x3 - x) * width / naturalWidth;
        }
        pcBattleHudGlyphPrim(poly);
        AddPrim(hud->ot, poly);
        pcWidePrim(poly, hud->wideX, 0);
    }
}

static s32 rosterTimeFill(s32 slot) {
    s32 total = battleSlotStatusVar0.m0_battleSlotStatusVar0[slot];
    s32 remaining = battleSlotStatusVar0.m16_numTicksBeforeReady[slot];

    if (isEntityReadyForBattle[slot] == 0xFF) return 0;
    if (isEntityReadyForBattle[slot] == 1) return ROSTER_TIME_W;
    if (total <= 0 || remaining >= total) return 0;
    if (remaining <= 0) return ROSTER_TIME_W;
    return (total - remaining) * ROSTER_TIME_W / total;
}

/* Use the original status HUD's Time glyph and time-bar texture, including
 * its separate Haste and Slow palettes. */
static void drawRosterTime(const RosterHud* hud, s32 index, s32 slot, s32 x, s32 y) {
    POLY_FT4 (*timer)[2] = rosterTimer[index];
    s32 odd = hud->odd;
    s32 count = battleSetupStringInPolyFT4Large(0x8F, timer, x + 23, y + 5);
    s32 shadeFrom;
    s32 fill = rosterTimeFill(slot);
    s32 i;

    count += battleSetupStringInPolyFT4Small(0x52, &timer[count], x + 27, y + 2);
    shadeFrom = count;
    count += battleSetupStringInPolyFT4Small(0x53, &timer[count], x + 27, y + 2);
    for (i = 0; i < count; i++) {
        POLY_FT4* part = &timer[i][odd];
        if (i >= shadeFrom) battleSetupTextPoly(part);
        pcTextureClass(part, PC_TEX_HUD);
        AddPrim(hud->ot, part);
        pcWidePrim(part, hud->wideX, 0);
    }
    if (fill > 0) {
        const sBattleEntity* actor = &battleEntities.m0_entities[slot];
        POLY_GT4* bar = &rosterTimeBar[index][odd];
        s32 u = (battleVar0->mA234_glyphTextures[0].m10_tpage_X & 0x3F) << 1;
        s32 v = battleVar0->mA234_glyphTextures[0].m14_tpage_Y;

        *bar = battleVar0->m5A0_timeBarFills[0][odd];
        setXY4(bar, x, y, x + fill, y, x, y + 4, x + fill, y + 4);
        setUV4(bar, u, v, u + fill * 2, v, u, v + 4, u + fill * 2, v + 4);
        if ((actor->m0_base.m84_statusFlags2[0] | actor->m0_base.m84_statusFlags2[1]) & 0x8000) {
            bar->clut = battleVar0->mA2B2_hasteTimeBarClut;
        } else if (actor->m0_base.m7C_statusFlags[0] & 0x1000) {
            bar->clut = battleVar0->mA2B0_slowTimeBarClut;
        } else {
            bar->clut = battleVar0->mA2AC_timeBarClut;
        }
        pcTextureClass(bar, PC_TEX_HUD);
        AddPrim(hud->ot, bar);
        pcWidePrim(bar, hud->wideX, 0);
    }
}

static void drawRosterAp(const RosterHud* hud, s32 index, s32 slot, s32 x, s32 y) {
    POLY_FT4 (*polys)[2] = rosterAp[index];
    s32 ap = apConfigArray[slot].m0_storedAP;
    s32 count = battleSetupStringInPolyFT4Large(0x90, polys, x + 11, y);
    s32 i;

    if (ap >= 10) count += battleSetupStringInPolyFT4Large(0x83 + ap / 10, &polys[count], x + 39, y - 2);
    count += battleSetupStringInPolyFT4Large(0x83 + ap % 10, &polys[count], x + 45, y - 2);
    for (i = 0; i < count; i++) {
        POLY_FT4* poly = &polys[i][hud->odd];
        pcTextureClass(poly, PC_TEX_HUD);
        AddPrim(hud->ot, poly);
        pcWidePrim(poly, hud->wideX, 0);
    }
}

void pcBattleRosterHud(void) {
    s32 slots[ENEMIES];
    s32 count = 0;
    s32 side;
    s32 columns;
    s32 i;
    RosterHud hud;

    s32 mixed = pcArenaRosterMixed();
    if ((!mixed && !pcArenaRosterEnemyTeams() && !pcVersusRosterOpponentHud()) ||
        battleVar0 == NULL || battleVar1 == NULL || battleVar2 == NULL ||
        battleFont == NULL || currentBattleSpecificStrings == NULL) {
        return;
    }
    side = pcVersusHudSide();
    for (i = mixed ? 0 : FIRST_ENEMY; i < BATTLE_SLOTS; i++) {
        if (!isBattleSlotFilled.m0_isBattleSlotFilled[i]) continue;
        if (pcArenaRosterSide(i) == side) slots[count++] = i;
    }
    if (count == 0) return;
    captureRosterPortraits(0x7F8, NULL);
    if (!mixed && pcArenaRosterEnemyTeams()) prepareRosterPortraits(slots, count);
    columns = count <= 3 ? count : pcWideView >= 24 ? 4 : 3;
    hud = (RosterHud){D_800CCB04.m0_pCurrentBattleOT + 1, D_800CCB04.m30_battleOddOrEven, 0};
    for (i = 0; i < count; i++) {
        /* Any second row is on the right, clear of the selector. */
        s32 col = i < columns ? i : columns - (count - i);
        s32 y = i < columns ? 0 : 40;
        s32 x;
        s32 hpWidth;

        if (columns == 4) {
            x = col * 76 - 8;
            hpWidth = 44 + pcWideView / 2;
            hud.wideX = col * pcWideView / 2 - pcWideView;
        } else {
            x = partyMemberSpritesOffset[(columns - 1) * 3 + col] + col * 96;
            hpWidth = count == 1 ? 92 : 68;
            hud.wideX = columns > 1 ? (2 * col - columns + 1) * pcWideView / (columns - 1) : 0;
        }
        drawRosterPortrait(&hud, i, slots[i], x + 16, y + 8);
        drawRosterHp(&hud, i, slots[i], x + 44, y + 16, hpWidth);
        drawRosterTime(&hud, i, slots[i], x + 45, y + 26);
        if (mixed && slots[i] < pcArenaRosterFirstEnemy()) drawRosterAp(&hud, i, slots[i], x + 45, y + 39);
    }
}

/* The game's own window frame around the inner rectangle x, y, w, h, built
 * into ours by the battle's routines through the lent slot. */
static void buildFrame(s32 x, s32 y, s32 w, s32 h) {
    sBattleDialogWindow* saved = battleDialogWindows[WIN_SLOT];
    u8 savedReady = battleVar1->mB0_isDialogWindowInitialized[WIN_SLOT];

    battleDialogWindows[WIN_SLOT] = &frame;
    setupBattleDialogWindow(WIN_SLOT);
    drawBattleDialogWindow(WIN_SLOT, x, y, w, h);
    battleDialogWindows[WIN_SLOT] = saved;
    battleVar1->mB0_isDialogWindowInitialized[WIN_SLOT] = savedReady;
}

/* The frame's packets, as battleDrawAPBar links the game's windows (each
 * AddPrim goes in front: the draw mode is drawn first, then the background,
 * the edges, the corners). */
static void linkFrame(OTag* ot) {
    s32 odd = frame.m5A4_oddOrEven;
    s32 i;

    for (i = 0; i < frame.m5A0_cornerCount; i++) {
        pcTextureClass(&frame.m0_corners[0][i * 2 + odd], PC_TEX_HUD);
    }
    battleRenderPolyArray(frame.m0_corners[0], frame.m5A0_cornerCount, odd);
    for (i = 0; i < 2; i++) {
        AddPrim(ot, &frame.m280_leftEdge[i][odd]);
        AddPrim(ot, &frame.m320_rightEdge[i][odd]);
        AddPrim(ot, &frame.m140_topEdge[i][odd]);
        AddPrim(ot, &frame.m1E0_bottomEdge[i][odd]);
    }
    AddPrim(ot, &frame.m3C0_polyG4[odd]);
    pcWidePrim(&frame.m3C0_polyG4[odd], 0, PC_WIDE_NOEXTEND); /* two columns can be wider than the 4:3 picture */
    AddPrim(ot, &frame.m408_drawMode[odd]);
}

/* With all eight names in one column, omit the spare pixel between lines.
 * Eight full glyphs and the padding then fit between the name and message boxes. */
static s32 rowHeight(const RowColumn* column) {
    return column->end - column->first == ENEMIES ? ROWS : ROW_H;
}

/* The room the rows first..end-1 take one below the other: the names at the left, the readouts at the right edge,
 * EP and statuses under their name. */
static RowColumn measureRows(const Row* rows, s32 first, s32 end) {
    RowColumn c = {first, end, 0, 0};
    s32 nameWidth = 0;
    s32 hpWidth = 0;
    s32 i;
    s32 j;

    for (i = first; i < end; i++) {
        const Row* r = &rows[i];

        if (r->text->nameWidth > nameWidth) nameWidth = r->text->nameWidth;
        if (hpWidthOf(r) > hpWidth) hpWidth = hpWidthOf(r);
        if (r->epShown) {
            if (STATUS_INDENT + epWidth > nameWidth) nameWidth = STATUS_INDENT + epWidth;
            if (readoutWidth(&r->ep) > hpWidth) hpWidth = readoutWidth(&r->ep);
        }
        for (j = 0; j < r->statusCount; j++) {
            if (STATUS_INDENT + r->text->statusWidth[j] > c.width) c.width = STATUS_INDENT + r->text->statusWidth[j];
        }
        c.height += (r->epShown ? 2 : 1) * rowHeight(&c) + r->statusCount * STATUS_H;
    }
    if (hpWidth) nameWidth += WIN_GAP + hpWidth;
    if (nameWidth > c.width) c.width = nameWidth;
    return c;
}

/* Whether this screen's team has a second line of boxes at the top (pcBattleRosterHud). */
static s32 secondBoxLine(void) {
    s32 mixed = pcArenaRosterMixed();
    s32 count = 0;
    s32 i;

    if (!mixed && !pcArenaRosterEnemyTeams() && !pcVersusRosterOpponentHud()) {
        return 0;
    }
    for (i = mixed ? 0 : FIRST_ENEMY; i < BATTLE_SLOTS; i++) {
        if (isBattleSlotFilled.m0_isBattleSlotFilled[i] && pcArenaRosterSide(i) == pcVersusHudSide()) count++;
    }
    return count > (pcWideView >= 24 ? 4 : 3);
}

/* The bottom edge that keeps the window above the message line and Billy's ammunition; 0 when a list or a prompt of
 * the game's is in its way. One that is just opening counts as open. */
static s32 aboveGameWindows(const Place* p) {
    s32 bottom = p->y + p->h;
    s32 i;

    for (i = 0; i <= MESSAGE_SLOT; i++) {
        s32 x0, y0, x1, y1;

        if (battleVar1->mB8_isDialogWindowInitialized2[i]) {
            const sBattleDialogWindow2* win = battleDialogWindows2[i];
            x0 = win->m0_x;
            y0 = win->m2_y;
            x1 = x0 + win->m4_width;
            y1 = y0 + win->m6_height;
        } else if (battleVar1->mB0_isDialogWindowInitialized[i]) {
            const POLY_G4* back = &battleDialogWindows[i]->m3C0_polyG4[battleDialogWindows[i]->m5A4_oddOrEven];
            x0 = back->x0;
            y0 = back->y0;
            x1 = back->x3;
            y1 = back->y3;
        } else {
            continue;
        }
        if (p->x >= x1 + WIN_APART || p->x + p->w <= x0 - WIN_APART || p->y >= y1 + WIN_APART ||
            p->y + p->h <= y0 - WIN_APART) {
            continue;
        }
        if (i != MESSAGE_SLOT && !(i == 0 && y0 >= AMMO_TOP)) return 0;
        if (y0 - WIN_APART < bottom) bottom = y0 - WIN_APART;
    }
    return bottom;
}

/* The window for rows 0 to count - 1, those from split on beside the others (split == count: one column), with its
 * right edge at most at right. */
static Place placeRows(const Row* rows, s32 split, s32 count, s32 right) {
    Place p;
    s32 left = GAUGE_RIGHT + WIN_BORDER - pcWideView;
    s32 panel = PANEL_RIGHT + WIN_BORDER - pcWideView;
    s32 top = secondBoxLine() ? WIN_TOP_TEAM : WIN_TOP_MIN;
    s32 bottom = WIN_BOTTOM;
    s32 limit;

    p.columns[0] = measureRows(rows, 0, split);
    p.columns[1] = measureRows(rows, split, count);
    p.w = 2 * WIN_PAD_X + p.columns[0].width + (split < count ? WIN_COLUMN_GAP + p.columns[1].width : 0);
    p.h = 2 * WIN_PAD_Y + (p.columns[0].height > p.columns[1].height ? p.columns[0].height : p.columns[1].height);
    if (p.w < 0x40) p.w = 0x40;
    if (p.h < 0x18) p.h = 0x18;
    p.x = WIN_CENTER - p.w / 2;
    if (split < count && (p.x < left || p.x + p.w > right)) { /* one below the other, then */
        p.h = 0;
        return p;
    }
    if (p.x + p.w > right) p.x = right - p.w;
    if (battleVar1->mA8_drawComboInput && pBattleRenderStruct2->m5D70_count[0x10] > 1) {
        bottom -= (pBattleRenderStruct2->m5D70_count[0x10] - 1) * COMBO_LINE;
    }
    if (battleVar1->mC7_drawGearFuel && p.x < panel) {
        if (split == count && panel + p.w <= right) {
            p.x = panel;
        } else if (bottom > PANEL_TOP - WIN_BORDER) {
            bottom = PANEL_TOP - WIN_BORDER;
        }
    }
    for (;;) {
        p.y = bottom - p.h;
        limit = aboveGameWindows(&p);
        if (limit >= bottom) break;
        bottom = limit;
    }
    /* During a combo the ring is still linked, but black. */
    if (battleVar1->mCB_drawCommandRing && !battleVar2->m2E0_isBattleMenuDisabled &&
        p.x < RING_RIGHT + WIN_BORDER - (pcVersusEnemyRing() ? 0 : pcWideView)) {
        limit = RING_BOTTOM + WIN_BORDER + (pcVersusMirrorPad2() ? RING_LOWER : 0);
        if (top < limit) top = limit;
    }
    if (p.y < top) p.h = 0;
    return p;
}

/* Something less in a window that doesn't fit: statuses go first, one of whoever has the most, then EP lines, then
 * whole rows, always the last ones. 0 when only a name is left. */
static s32 dropLast(Row* rows, s32* count) {
    s32 most = 0;
    s32 i;

    for (i = 1; i < *count; i++) {
        if (rows[i].statusCount >= rows[most].statusCount) most = i;
    }
    if (rows[most].statusCount) {
        rows[most].statusCount--;
        return 1;
    }
    for (i = *count - 1; i >= 0; i--) {
        if (rows[i].epShown) {
            rows[i].epShown = 0;
            return 1;
        }
    }
    if (*count > 1) {
        (*count)--;
        return 1;
    }
    return 0;
}

s32 pcBattleSelectShown(void) {
    return currentBattleMode == 1 && !drawBattleMode1Disabled && *pcTurnSelectVisible();
}

/* Who acts next (XG_TURN_ORDER, off by default; include/pc_turnorder.h) from the battle's values. Not while a list is
 * open or a dialogue window is up. Before it is shown it only gets the enemies' pictures ready, from the first turn on:
 * by then the battle's textures are all there. */
static s32 drawTurnOrder(PcTurnPicture* p) {
    s32 i;

    if (battleVar1->mB7_openMenuType || battleVar1->mC8_dialogPortrait || battleVar1->mC9_dialog) return 0;
    /* drawBattleDialogWindows runs next, so include windows about to open.
     * The name and message boxes (4 and 5) end short of the column. */
    for (i = 0; i < 4; i++) {
        if (battleVar1->mB0_isDialogWindowInitialized[i] ||
            (battleVar1->mB8_isDialogWindowInitialized2[i] && !battleVar1->mBF_isDialogWindowInitialized3[i])) {
            return 0;
        }
    }
    p->hidden = !shown && !pcGameplayTurnOrderAlways();
    if (p->hidden && p->clock.acting < 0) return 0;
    p->highlightMode = &battleVar0->m63F8_portraitHighlightDrMode[D_800CCB04.m30_battleOddOrEven];
    p->highlight = battleVar0->m6415_drawHighlight;
    p->level = battleVar0->m6410_highlightLevel;
    p->fadingOut = battleVar0->m6416_highlightFadingOut;
    p->marked = updateTargetSelectionMarkerSub0_var0;
    p->gearHud = battleVar1->mAD_drawGearHud;
    p->capture = captureRosterPortraits;
    p->fresh = 0;
    for (i = 0; i < FIRST_ENEMY; i++) {
        p->portraits[i] = &battleVar0->m818_portraits[i][battleVar1->m83_portraitsOddOrEven];
    }
    for (; i < PC_TURN_SLOTS; i++) {
        /* The battle overlay is cleared at each load, even with Enemy info off. */
        if (!rosterSpritePortrait[i - FIRST_ENEMY].tried) p->fresh |= 1 << i;
    }
    p->after = &battleVar0->m8908_drMode[D_800CCB04.m30_battleOddOrEven];
    return pcTurnOrderDraw(p, D_800CCB04.m0_pCurrentBattleOT + 1, D_800CCB04.m30_battleOddOrEven);
}

void pcBattleEnemyInfo(void) {
    PcTurnPicture turns;
    s32 order; /* how many turns to show, 0 off */
    s32 info;  /* and this window */
    Row rows[ENEMIES];
    Place place;
    OTag* ot;
    s32 odd;
    s32 held;
    s32 count = 0;
    s32 epLines = 0;
    s32 right;
    s32 used;
    s32 only = -1; /* the one marked target, else every one listed */
    s32 knownOnly;
    s32 versus;
    s32 practice;
    s32 view;
    s32 first = FIRST_ENEMY; /* the side listed: its first slot, how many, their bits */
    s32 slots = ENEMIES;
    u16 side = 0x7F8;
    s32 members = 0; /* the side listed is the party, against a custom team */
    u16 marked;
    s32 i;
    s32 j;
    s32* visible = pcTurnSelectVisible();

    shown &= 1; /* discard the visible bit of states that kept both here */
    *visible = 0;
    practice = pcArenaPractice();
    versus = pcVersusSession() == PC_VERSUS_IN && !pcArenaMatchSolo() && !practice;
    /* Once the result is set, the battle can still draw (an escape fades out) but there is no next turn. */
    order = !versus && battleVar2 != NULL && !performAttackSub3_var0.m2_battleRunningVar1 && xgSandboxCurrent() == NULL
                ? pcGameplayTurnOrder() : 0;
    if (order) {
        turns.limit = order;
        pcTurnClockRead(&turns.clock);
        turns.shown = pcTurnShown(&turns.clock);
        if (practice) turns.shown &= 7; /* the targets pass their turns, but the clock still counts them */
        pcTurnHold(&turns.clock, &turns.shown); /* what this turn does shows when it has ended */
        pcTurnOrderLog(&turns.clock);
    }
    info = versus ? pcVersusOpponentHpSetting() : pcGameplayEnemyInfo();
    if (!(info || order) || battleVar0 == NULL || battleVar1 == NULL || battleFont == NULL ||
        battleAttackNameStrings == NULL || currentBattleSpecificStrings == NULL) {
        return;
    }
    if (versus) {
        /* Select on the pad of the player whose screen this is */
        view = pcVersusPerspective();
        held = view == 2 ? pcPadHeldRemappedPort(1)
               : view == 1 ? pcPadHeldRemappedPort(0)
                           : pcPadHeldRemappedPort(0) | pcPadHeldRemappedPort(1);
        first = pcVersusInfoFirst();
        if (pcVersusRosterOpponentHud()) {
            members = 1;
            first = 0;
        }
        if (pcArenaRosterMixed()) {
            first = 0;
            slots = BATTLE_SLOTS;
            side = 0;
            for (i = 0; i < slots; i++) {
                if (pcArenaRosterSide(i) != pcVersusHudSide()) side |= 1 << i;
            }
        } else if (first == 0) {
            slots = PARTY;
            side = 0x7;
        } else if (pcArenaRosterEnemyTeams()) {
            s32 shownSide = pcVersusHudSide();
            side = 0;
            for (i = first; i < first + slots; i++) {
                if (pcArenaRosterSide(i) != shownSide) side |= 1 << i;
            }
        }
    } else {
        held = pcPadHeldRemapped();
    }
    if (pcGameplaySelectTap(previousHeld, held, &selectChord)) {
        shown ^= 1;
    }
    previousHeld = held;
    if (order && drawTurnOrder(&turns)) {
        *visible = 1;
    }
    if (!info || !shown) {
        return;
    }
    odd = D_800CCB04.m30_battleOddOrEven;
    ot = D_800CCB04.m0_pCurrentBattleOT + 1;
    /* Rendered text is kept from frame to frame only while the window is
     * drawn every frame: after a gap (hidden, another battle: its names are
     * other strings at the same index) everything is rendered again. */
    if ((u32)g_playTimeInVsync - (u32)lastDrawn > 4 || g_playTimeInVsync < lastDrawn) {
        for (i = 0; i < BATTLE_SLOTS; i++) {
            texts[i].nameId = NO_NAME;
            texts[i].statusCount = 0;
        }
        epWidth = -1;
    }
    lastDrawn = g_playTimeInVsync;

    knownOnly = pcGameplayEnemyInfoKnown();
    marked = updateTargetSelectionMarkerSub0_var0;
    if ((marked & ~side & 0x7FF) == 0 && (marked & side) != 0 && (marked & (marked - 1)) == 0) {
        for (only = first; !(marked & (1 << only)); only++) {
        }
    }

    /* The rows: who, with what rendered. */
    for (i = 0; i < slots; i++) {
        s32 slot = first + i;
        sBattleEntity* e = &battleEntities.m0_entities[slot];
        EnemyText* t = &texts[i];
        Row* r;
        u8 ids[STATUSES];
        u8 nameId;
        s32 custom; /* a custom team's fighter: named from its own bank */
        s32 n;

        if (!pcEnemyInfoListed(e, slot, side, isBattleSlotFilled.m0_isBattleSlotFilled[slot],
                               battleVisualEntities[slot].m3_hidden, only)) {
            t->nameId = NO_NAME;
            t->statusCount = 0;
            continue;
        }
        r = &rows[count++];
        r->text = t;
        custom = pcArenaRosterActive() && slot >= pcArenaRosterFirstEnemy();
        nameId = members ? NAME_MEMBER + slot : versus ? (u8)pcVersusInfoName(slot) : battleMonsterMapping[slot];
        if (custom && (e->m15A_flags & 0x80)) nameId |= NAME_GEAR;
        if (t->nameId != nameId || t->nameWidth < 0 || t->nameWidth > STRIDE * 4) {
            u8 member[VERSUS_LABEL];
            u8* name;

            t->nameId = nameId;
            if (members) {
                pcVersusGameText(member, gameState.m0_names[BATTLE_CHARACTER(slot)], sizeof(gameState.m0_names[0]) - 1);
                name = member;
            } else {
                name = custom ? pcVersusEnemyText(slot, -1)
                              : getDialogParamPointer(currentBattleSpecificStrings, nameId);
            }
            t->nameWidth = pcHudTextRender(name, t->nameImage);
        }
        n = collectStatuses(e, ids);
        for (j = 0; j < n; j++) {
            if (j >= t->statusCount || t->statusIds[j] != ids[j] || t->statusWidth[j] < 0 ||
                t->statusWidth[j] > STRIDE * 4) {
                t->statusIds[j] = ids[j];
                t->statusWidth[j] = pcHudTextRender(getDialogParamPointer(battleAttackNameStrings, ids[j]), t->statusImage[j]);
            }
        }
        t->statusCount = (u8)n;
        r->statusCount = (u8)n;
        r->hpShown = versus || !knownOnly ||
                     (pcBestiaryKnown != NULL && battleMonsterMapping[slot] != 0 &&
                      pcBestiaryKnown(currentBattleConfig[0], battleMonsterMapping[slot] - 1));
        entityHp(e, &r->hp);
        r->epShown = versus && !(e->m15A_flags & 0x80) && e->m0_base.m52_MaxMP != 0; /* a Gear, and many an enemy, have none */
        if (r->epShown) {
            hpDigits(e->m0_base.m50_MP, e->m0_base.m52_MaxMP, &r->ep);
            epLines++;
        }
    }
    if (count == 0) {
        return;
    }
    if (epLines != 0 && (epWidth < 0 || epWidth > STRIDE * 4)) {
        u8 word[VERSUS_LABEL];
        pcVersusWord(word, "EP");
        epWidth = pcHudTextRender(word, epImage);
    }
    /* The lowest arrangement, one column where two are no lower. */
    right = WIN_RIGHT + pcWideView - (*visible ? ORDER_ROOM : 0);
    for (;;) {
        place = placeRows(rows, count, count, right);
        for (i = count - 1; i > 0; i--) {
            Place two = placeRows(rows, i, count, right);
            if (two.h != 0 && (place.h == 0 || two.y > place.y)) place = two;
        }
        if (place.h != 0) {
            break;
        }
        if (!dropLast(rows, &count)) {
            return;
        }
    }
    *visible = 1;

    /* Linked in front of everything else: drawn last, on top. The draw mode
     * the HUD's windows end with comes first, so what is drawn after the
     * window sees the mode it expects. */
    restoreMode[odd] = battleVar0->m8908_drMode[odd];
    AddPrim(ot, &restoreMode[odd]);
    used = 0;
    for (i = 0; i < 2; i++) {
        const RowColumn* column = &place.columns[i];
        s32 textX = place.x + WIN_PAD_X + (i ? place.columns[0].width + WIN_COLUMN_GAP : 0);
        s32 endX = column->end == count ? place.x + place.w - WIN_PAD_X : textX + column->width;
        s32 textY = place.y + WIN_PAD_Y;

        for (j = column->first; j < column->end; j++) {
            const Row* r = &rows[j];
            const EnemyText* t = r->text;
            s32 s;

            used = drawText(ot, used, t->nameImage, t->nameWidth, textX, textY);
            if (r->hpShown) {
                used = drawHp(ot, odd, used, &r->hp, &slashPolys[j], endX - hpWidthOf(r), textY);
            }
            textY += rowHeight(column);
            if (r->epShown) { /* "EP", its readout under the HP's */
                used = drawText(ot, used, epImage, epWidth, textX + STATUS_INDENT, textY);
                used = drawHp(ot, odd, used, &r->ep, &epSlashPolys[j], endX - readoutWidth(&r->ep), textY);
                textY += rowHeight(column);
            }
            for (s = 0; s < r->statusCount; s++, textY += STATUS_H) {
                used = drawText(ot, used, t->statusImage[s], t->statusWidth[s], textX + STATUS_INDENT, textY);
            }
        }
    }
    buildFrame(place.x, place.y, place.w, place.h);
    linkFrame(ot);
}
