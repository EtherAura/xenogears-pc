#ifdef PLATFORM_PC

#include <stdlib.h>
#include <string.h>

#include "main/game_state.h"
#include "menu/menu.h"
#include "pc_gameplay.h"
#include "pc_state.h"

u8 swapPartyMember(u8 side, s32 row, s32 scroll, u8 prevSide, s32 prevRow, s32 prevScroll);
void runPartyChangeMenu(void);

static MenuContext_33C drawFlags;
static MenuContext menuContext = { .m33C_drawFlags = &drawFlags };
MenuContext* gMenuContext = &menuContext;
GameState gameState;
u16 partyMenu2Bitmask[16];

static int checks, failures;
static const char* testName;
#define CHECK_CONTEXT fprintf(stderr, "%s: ", testName)
#include "test/check.h"

enum { ACTIVE = 0, RESERVE = 1, ROW = 1, RESERVE_SCROLL = 2, EMPTY = 0xFF };
enum { LOCKED_OR_EMPTY, ROOM_REFUSES, ROOM_ALLOWS };
static int queries, allow, freePlay;
static u8 proposed[3];

int pcFieldPartyChangeIsFreePlay(void) { return freePlay; }

int pcFieldPartyChangeCanSwap(const u8 party[3]) {
    queries++;
    memcpy(proposed, party, sizeof proposed);
    if (freePlay) {
        /* Slot 1 cannot take 5 or 10. After trading 2 for 6, slot 0 cannot take 2. */
        return party[1] != 5 && party[1] != 10 && !(party[0] == 2 && party[1] == 6);
    }
    return allow;
}

static int checkSwap(const char* testName, u8 secondSide, u16 lockMask, u8 activeCandidate, u8 reserveCandidate, int outcome) {
    const u8 activeBefore[] = { 0, activeCandidate, 4 };
    const u8 reserveBefore[] = { 1, 3, 5, reserveCandidate, EMPTY, EMPTY, EMPTY, EMPTY, EMPTY, EMPTY, EMPTY };
    const u8 activeAfter[] = { 0, 6, 4 };
    const u8 reserveAfter[] = { 1, 3, 5, 2, EMPTY, EMPTY, EMPTY, EMPTY, EMPTY, EMPTY, EMPTY };
    const u8 expectedResult = outcome == ROOM_ALLOWS;

    queries = 0;
    allow = outcome != ROOM_REFUSES;
    memcpy(drawFlags.m30_partyMemberId, activeBefore, sizeof(activeBefore));
    memcpy(menuContext.m1E14_reserve, reserveBefore, sizeof(reserveBefore));
    memcpy(gameState.m1D34_currentParty, activeBefore, sizeof(activeBefore));
    gameState.m2318_partyFrameLock = lockMask;

    u8 result;
    if (secondSide == RESERVE) {
        result = swapPartyMember(RESERVE, ROW, RESERVE_SCROLL, ACTIVE, ROW, 0);
    } else {
        result = swapPartyMember(ACTIVE, ROW, 0, RESERVE, ROW, RESERVE_SCROLL);
    }
    CHECK(result == expectedResult);
    CHECK(queries == (outcome != LOCKED_OR_EMPTY));
    if (queries) CHECK(!memcmp(proposed, activeAfter, sizeof proposed));
    CHECK(memcmp(drawFlags.m30_partyMemberId, expectedResult ? activeAfter : activeBefore,
                 sizeof(drawFlags.m30_partyMemberId)) == 0);
    CHECK(memcmp(menuContext.m1E14_reserve, expectedResult ? reserveAfter : reserveBefore,
                 sizeof(menuContext.m1E14_reserve)) == 0);
    CHECK(memcmp(gameState.m1D34_currentParty, activeBefore, sizeof(gameState.m1D34_currentParty)) == 0);
    if (expectedResult) {
        /* A second choice must include the first, still only on the cards. */
        const u8 nextParty[] = { 1, 6, 4 };
        CHECK(swapPartyMember(ACTIVE, 0, 0, RESERVE, 0, 0));
        CHECK(queries == 2 && !memcmp(proposed, nextParty, sizeof proposed));
        CHECK(!memcmp(drawFlags.m30_partyMemberId, nextParty, sizeof nextParty));
        CHECK(menuContext.m1E14_reserve[0] == 0);
        CHECK(!memcmp(gameState.m1D34_currentParty, activeBefore, sizeof activeBefore));
    }
    return 0;
}

/* Enter the real loop at a saved frame. Only the card and cursor draws are enabled. */
s32 partyActiveCardLayoutX[17], partyActiveCardLayoutY[17], partyReserveCardLayoutX[17], partyReserveCardLayoutY[17];
s32 partyMenuCardLabelGlyphs[9], partyMenuInfocardNameU[6], partyMenuInfocardNameV[6];
s32 partyChangeCursorX[9], partyChangeCursorY[9], partyMenuCardCursorStartX[4], partyMenuCardCursorStartY[4];
s32 partyMenuSaveCursorToSlot[1], partyMenuMemoryCardTilesPositionX[1], partyMenuMemoryCardTilesPositionY[1];
u16 textSpriteMode0, textSpriteMode1, newPadButtonForField, newPadButtonForDialogs;
s32 g_playTimeInVsync;
static int sound;

s32 pcResumeMenu(void) { return PC_SAFE_SUB_PARTY; }
void pcResumeDone(void) {}
s32 pcMenuSafeId(s32 sub) { return PC_SAFE_FIELD | sub; }
void portTodo(const char* func, const char* why) { abort(); }
s32 pcHeapRequestType(const char* name, s32 size) { return size; }
void* allocateHeap(s32 size, s32 flags) { abort(); }
void* pcAllocTextImage(s32 size) { abort(); }
s32 freeHeap(void* data) { return 0; }
u8* pcGameTextPartyName(s32 member, u8* saved) { return saved; }
s32 renderString(u8* text, u16* image, s16 width, s32 odd) { abort(); }
int pcGameplayOriginalBugFixes(void) { return 0; }
void playSoundEffect(s32 id) { EXPECT(!sound); sound = id; }
s32 isControllerConnected(s32 port) { return 1; }
void pauseMusic(void) {}
void resumeMusic(void) {}
s32 getInputOverflowed(void) { return 0; }
s32 loadInputFromVSyncBuffer(void) { return newPadButtonForField || newPadButtonForDialogs; }
void resetInputs(void) {}
void checkSoftReboot(void) {}
void pcGlyphTile(unsigned tpage, int u, int v, int w, int h) {}
void pcTextureClassDefault(void* prim, int kind) {}
void pcTextureInterface(void* prim) {}
void pcWideNarrowBackdrop(int on) {}
void menuWideLayout(OTag* head) {}
OTag* ClearOTagR(OTag* ot, s32 n) { return ot; }
void DrawOTag(OTag* ot) {}
s32 DrawSync(s32 mode) { return 0; }
s32 VSync(s32 mode) { return 0; }
DISPENV* PutDispEnv(DISPENV* env) { return env; }
DRAWENV* PutDrawEnv(DRAWENV* env) { return env; }
s32 MoveImage(RECT* rect, s32 x, s32 y) { return 0; }
void LoadImage(RECT* rect, void* data) {}
void PushMatrix(void) {}
void PopMatrix(void) {}
void createRotationMatrix(SVECTOR* rot, MATRIX* m) {}
MATRIX* TransMatrix(MATRIX* m, VECTOR* v) { return m; }
void SetRotMatrix(MATRIX* m) {}
void SetTransMatrix(MATRIX* m) {}
s32 RotTransPers4(SVECTOR* a, SVECTOR* b, SVECTOR* c, SVECTOR* d, s32* x, s32* y, s32* z, s32* w, s32* p, s32* f) {
    abort();
}

typedef struct {
    s32 row, scroll;
    u8 side, selected;
    s32 shownScroll, prevRow;
    u8 prevSide;
    s32 prevScroll;
} Selection;

#define LOCALS(s) PC_SAFE_SUB_PARTY, 8, PC_LOCAL(s.row), PC_LOCAL(s.scroll), PC_LOCAL(s.side), PC_LOCAL(s.selected), \
                  PC_LOCAL(s.shownScroll), PC_LOCAL(s.prevRow), PC_LOCAL(s.prevSide), PC_LOCAL(s.prevScroll)

typedef struct {
    MenuContext_1E08 active[3], reserve[6];
    MenuContext_428 cursors;
} Cards;

static Cards cards, previous;
static MenuContext_348 background;
static MenuContext_350 mainMenu;
static SeqFile sequence;
static GameState state;
static u8 active[3], reserve[11];

/* Every synthetic glyph has one polygon. The portrait's U identifies the member. */
static struct {
    s32 count;
    u16 offsets[0x160];
    struct { u16 count, pad, u, rest[13]; } glyphs[11];
} font;

enum { NONE, UP = 0x1000, DOWN = 0x4000, CONFIRM = 0x20, CANCEL = 0x40 };
#define ID(n) (1u << (n))
typedef struct {
    int button, sound, queries;
    unsigned dim;
} Step;

static const Step* step;
static const Step* end;
static unsigned dimmed;

static int color(const POLY_FT4* p, int code, int value) {
    return p->code == code && p->r0 == value && p->g0 == value && p->b0 == value;
}

void pcTextureClass(void* prim, int kind) {
    /* Also check the intermediate draws while the reserve list scrolls. */
    POLY_FT4* portrait = prim;
    int dim = dimmed & ID(portrait->u0);
    EXPECT(kind == PC_TEX_MENU_PORTRAIT);
    EXPECT(color(portrait, dim ? 0x2C : 0x2D, dim ? 0x40 : 0));
}

static void checkCard(const MenuContext_1E08* card, const MenuContext_1E08* old, int dim) {
    int b = card->mBE6_oddOrEven;
    const struct {
        const POLY_FT4 *polys, *before;
        int count;
    } groups[] = {
        { card->m4B0_poly, old->m4B0_poly, 1 }, /* name */
        { card->m460_poly, old->m460_poly, 1 },
        { card->m0_polys, old->m0_polys, card->mBE8_0Length },
        { card->m500_polys, old->m500_polys, card->mBE0_500Length },
        { card->m6E0_polys, old->m6E0_polys, card->mBE2_6E0Length },
        { card->m870_polys, old->m870_polys, card->mBE3_870Length },
        { card->mA00_polys, old->mA00_polys, card->mBE4_A00Length },
        { card->mAF0_polys, old->mAF0_polys, card->mBE5_AF0Length },
    };

    for (size_t i = 0; i < sizeof groups / sizeof groups[0]; i++) {
        int code = i == 0 || dim ? 0x2C : 0x2D;
        int normal = i == 0 ? 0x80 : 0;
        EXPECT(groups[i].count > 0);
        for (int j = 0; j < groups[i].count; j++) {
            const POLY_FT4* p = groups[i].polys + 2 * j;
            const POLY_FT4* other = &groups[i].before[2 * j + !b];
            EXPECT(color(&p[b], code, dim ? 0x40 : normal));
            EXPECT(p[!b].code == other->code && p[!b].r0 == other->r0 &&
                   p[!b].g0 == other->g0 && p[!b].b0 == other->b0);
        }
    }
}

/* Try every second choice against the same lists, including empty rows. */
static void checkSide(const Selection* s, int side) {
    int count = side == ACTIVE ? 3 : 6;
    const MenuContext_1E08* list = side == ACTIVE ? cards.active : cards.reserve;
    const MenuContext_1E08* old = side == ACTIVE ? previous.active : previous.reserve;

    for (int row = 0; row < count; row++) {
        const MenuContext_1E08* card = &list[row];
        if (s->shownScroll == EMPTY) { /* swap complete, before the redraw */
            if (card->mBE7_enabled) checkCard(card, &old[row], 0);
            continue;
        }
        u8 id = side == ACTIVE ? active[row] : reserve[s->shownScroll + row];
        int dim = id != EMPTY && (dimmed & ID(id));
        EXPECT(card->mBE7_enabled == (id != EMPTY));
        if (card->mBE7_enabled) {
            EXPECT(card->m460_poly[card->mBE6_oddOrEven].u0 == id);
            checkCard(card, &old[row], dim);
        }
        if (s->selected && side != s->prevSide) {
            u8 first = s->prevSide == ACTIVE ? active[s->prevRow] : reserve[s->prevRow + s->prevScroll];
            int locked = first == EMPTY || id == EMPTY || (state.m2318_partyFrameLock & (ID(first) | ID(id)));
            int allowed = swapPartyMember(side, row, s->shownScroll, s->prevSide, s->prevRow, s->prevScroll);
            EXPECT(allowed == (!locked && !dim));
            if (freePlay && id != EMPTY) EXPECT(dim == !allowed);
            if (allowed) {
                memcpy(drawFlags.m30_partyMemberId, active, sizeof active);
                memcpy(menuContext.m1E14_reserve, reserve, sizeof reserve);
            }
        }
    }
}

static struct {
    Selection selection;
    MenuContext menu;
    MenuContext_33C flags;
    Cards cards;
} saved;

void pcSafePoint(s32 where) {
    Selection s;
    EXPECT(where == (PC_SAFE_FIELD | PC_SAFE_SUB_PARTY));
    pcMenuTake(LOCALS(s));
    if (!drawFlags.m46_draw1E08 && s.shownScroll == EMPTY) { /* first setup */
        newPadButtonForField = newPadButtonForDialogs = 0;
        return;
    }
    if (step == end) abort();
    EXPECTF(sound == step->sound && queries == step->queries, "sound %d, room queries %d", sound, queries);
    dimmed = step->dim;
    if (s.shownScroll == EMPTY) { /* the one successful trade */
        active[1] = 6;
        reserve[3] = 2;
    }
    EXPECT(!memcmp(drawFlags.m30_partyMemberId, active, sizeof active));
    EXPECT(!memcmp(menuContext.m1E14_reserve, reserve, sizeof reserve));
    EXPECT(!memcmp(&gameState, &state, sizeof state));
    EXPECT(cards.cursors.m140_enabled[1] == s.selected);
    for (int i = 0; i <= s.selected; i++) {
        EXPECT(color(&cards.cursors.m0_polys[i][cards.cursors.m148_oddOrEven[i]], 0x2D, 0));
    }
    checkSide(&s, ACTIVE);
    checkSide(&s, RESERVE);
    EXPECT(!memcmp(&gameState, &state, sizeof state));
    if (s.selected && !saved.selection.selected) {
        saved.selection = s;
        saved.menu = menuContext;
        saved.flags = drawFlags;
        saved.cards = cards;
    }
    previous = cards;
    queries = sound = 0;
    newPadButtonForField = step->button & 0xF000;
    newPadButtonForDialogs = step->button & 0xFF;
    step++;
}

static void play(Selection start, const Step* steps, size_t count) {
    pcMenuKeep(LOCALS(start));
    previous = cards;
    step = steps;
    end = steps + count;
    dimmed = sound = queries = 0;
    runPartyChangeMenu();
    EXPECT(step == end && sound == 3);
    EXPECT(!memcmp(gameState.m1D34_currentParty, active, sizeof active));
}

static void prepare(const char* name, int shortcut, u16 locks) {
    testName = name;
    freePlay = shortcut;
    allow = 1;
    saved.selection.selected = 0;
    drawFlags = (MenuContext_33C){0};
    cards = (Cards){0};
    menuContext = (MenuContext){
        .m2DC_font = &font, .m2E4_musicSequence = &sequence, .m327_drawEnabled = 1,
        .m33C_drawFlags = &drawFlags, .m348_cursor = &background, .m350_mainMenu = &mainMenu,
        .m428_cardCursors = &cards.cursors,
    };
    font.count = 0x160;
    for (int i = 0; i < font.count; i++) {
        int id = i >= 0x14E && i < 0x14E + 11 ? i - 0x14E : 0;
        font.offsets[i] = (u8*)&font.glyphs[id] - (u8*)&font;
        font.glyphs[id].count = 1;
        font.glyphs[id].u = id;
    }
    for (int i = 0; i < 3; i++) menuContext.m1E08_partyCards[i] = &cards.active[i];
    for (int i = 0; i < 6; i++) menuContext.m1DF0_reserveCards[i] = &cards.reserve[i];
    for (int i = 0; i < 11; i++) {
        gameState.m26C_party[i].m62_Level = 42;
        gameState.m26C_party[i].m4C_HP = 123;
        gameState.m26C_party[i].m4E_MaxHP = 456;
        gameState.m26C_party[i].m50_MP = 12;
        gameState.m26C_party[i].m52_MaxMP = 34;
    }
    gameState.m2318_partyFrameLock = locks;
    memcpy(active, (u8[]){0, 2, 4}, sizeof active);
    memcpy(reserve, (u8[]){1, 3, 5, 6, 7, 8, 9, 10, EMPTY, EMPTY, EMPTY}, sizeof reserve);
    memcpy(gameState.m1D34_currentParty, active, sizeof active);
    memcpy(drawFlags.m30_partyMemberId, active, sizeof active);
    memcpy(menuContext.m1E14_reserve, reserve, sizeof reserve);
    state = gameState;
}

static void checkMenu(void) {
    Selection member = { .row = 1, .scroll = 2, .side = ACTIVE, .shownScroll = EMPTY };
    Selection other = { .row = 1, .scroll = 1, .side = RESERVE, .shownScroll = EMPTY };
    /* Each step gives the next button and the sound, room reads and dim members on arrival. */
    const unsigned blocked = ID(5) | ID(8) | ID(10);
    const Step scroll[] = {
        { CONFIRM }, { NONE, 2, 5, blocked }, { CONFIRM, 0, 0, blocked }, { UP, 4, 1, blocked },
        { NONE, 1, 0, blocked }, { CANCEL, 0, 5, ID(5) | ID(8) }, { CANCEL, 3 },
    };
    const Step resume[] = { { CANCEL, 0, 5, blocked }, { CANCEL, 3 } };
    const Step reserveFirst[] = {
        { CONFIRM }, { DOWN, 2, 2, ID(2) | ID(4) }, { CONFIRM, 1, 0, ID(2) | ID(4) },
        { CANCEL, 4, 1, ID(2) | ID(4) }, { CANCEL, 3 },
    };
    const Step swap[] = {
        { CONFIRM }, { DOWN, 2, 6, ID(5) | ID(10) }, { CONFIRM, 1, 0, ID(5) | ID(10) },
        { NONE, 2, 1 }, { CONFIRM }, { CANCEL, 2, 3, ID(0) }, { CANCEL, 3 },
    };
    const unsigned all = ID(5) | ID(6) | ID(7) | ID(8) | ID(9) | ID(10);
    const Step locked[] = { { CONFIRM }, { CONFIRM, 2, 0, all }, { CANCEL, 4, 0, all }, { CANCEL, 3 } };
    const unsigned party = ID(0) | ID(2) | ID(4);
    const Step lockedReserve[] = { { CONFIRM }, { CONFIRM, 2, 0, party }, { CANCEL, 4, 0, party }, { CANCEL, 3 } };
    const Step scripted[] = { { CONFIRM }, { CONFIRM, 2 }, { CANCEL, 4 }, { CANCEL, 3 } };
    const Step empty[] = { { CONFIRM }, { CANCEL, 2, 5, ID(10) }, { CANCEL, 3 } };

#define PLAY(start, steps) play(start, steps, sizeof steps / sizeof steps[0])
    prepare("active first, refused then scrolled", 1, ID(8));
    PLAY(member, scroll);
    testName = "resume selected";
    EXPECT(saved.selection.selected && saved.selection.prevRow == 1 && saved.selection.shownScroll == 2);
    menuContext = saved.menu;
    drawFlags = saved.flags;
    cards = saved.cards;
    PLAY(saved.selection, resume);

    /* Earlier saves still have normal card colours, as after that cancel. */
    testName = "resume unshaded selection";
    menuContext = saved.menu;
    drawFlags = saved.flags;
    cards.cursors = saved.cards.cursors;
    PLAY(saved.selection, resume);

    prepare("reserve first", 1, ID(4));
    PLAY(other, reserveFirst);
    prepare("trade then choose again", 1, 0);
    PLAY(member, swap);
    prepare("locked first card", 1, ID(2));
    PLAY(member, locked);
    prepare("locked first reserve", 1, ID(5));
    PLAY(other, lockedReserve);
    prepare("scripted, locked active", 0, ID(2));
    PLAY(member, scripted);
    prepare("scripted, locked reserve", 0, ID(5));
    PLAY(other, scripted);
    prepare("scripted, locked target", 0, ID(5));
    PLAY(member, scripted);
    prepare("empty reserve row", 1, 0);
    member.scroll = 3;
    PLAY(member, empty);
#undef PLAY
}

int main(void) {
    for (unsigned int bit = 0; bit < sizeof(partyMenu2Bitmask) / sizeof(partyMenu2Bitmask[0]); bit++) {
        partyMenu2Bitmask[bit] = 1u << bit;
    }
    if (checkSwap("room refused reserve second", RESERVE, 0, 2, 6, ROOM_REFUSES) ||
        checkSwap("room refused active second", ACTIVE, 0, 2, 6, ROOM_REFUSES) ||
        checkSwap("active then reserve", RESERVE, 0, 2, 6, ROOM_ALLOWS) ||
        checkSwap("reserve then active", ACTIVE, 0, 2, 6, ROOM_ALLOWS) ||
        checkSwap("locked active ID", RESERVE, 1u << 2, 2, 6, LOCKED_OR_EMPTY) ||
        checkSwap("locked reserve ID", ACTIVE, 1u << 6, 2, 6, LOCKED_OR_EMPTY) ||
        checkSwap("empty reserve entry", RESERVE, 0, 2, EMPTY, LOCKED_OR_EMPTY) ||
        checkSwap("empty active entry", ACTIVE, 0, EMPTY, 6, LOCKED_OR_EMPTY)) {
        return 1;
    }

    checkMenu();
    if (failures) return 1;
    printf("menu party swap: %d checks passed\n", checks);
    return 0;
}

#endif
