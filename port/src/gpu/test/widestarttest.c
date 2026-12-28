/* A match started from a game in progress shows nothing of that game. The field a match boots into makes its first
 * picture from VRAM columns 0-479 read as a movie's last frame, 24 bits a pixel; the restart clears columns 0-383,
 * and the game left its textures in the others. Here VRAM is full of texels as that game leaves it, and then come
 * the restart's own clear, the match's start (system/arena.c), the field's conversion (the game's
 * convert24BitScreenTo15Bit) and its copies of that picture, each the real code but the clear and the copies'
 * calls. None of the texels may reach the frame buffers, the picture shown (gpu/wide.c, its margins and extra rows
 * too) or the capture the field fades out, and the texels the start has no business with stay. A restart without a
 * match is the control: there the same steps do show them, so the checks look at the right place.
 *
 * VRAM and the wide target are arrays, and the transfers do to them what the renderer does on the device. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "common.h"
#include "psyq.h"
#include "main/game_state.h"
#include "main/memory.h"
#include "pc_arena.h"
#include "pc_minigame.h"
#include "pc_wide.h"
#include "gpu/gpu_internal.h"

#include "card/heroes.h"
#include "card/party.h"
#include "card/saves.h"

#include "../../system/arena.h"
#include "../../system/arena_roster.h"
#include "../../system/minigame.h"

static const char* caseName = "";
static int checks;
#define CHECK_CONTEXT fprintf(stderr, "widestarttest: '%s': ", caseName)
#include "test/check.h"

void convert24BitScreenTo15Bit(s32 unused); /* the game's: src/field/f_800A55B8.c */
void pcArenaSoftReset(void);                /* system/arena.c: reset.c's portSoftReset asks it */
int pcArenaStartState(void);                /* ... and options.c's portStartState this */

/* ---- VRAM, the wide target and the transfers ---- */

uint16_t vramShadow[VRAM_H][VRAM_W];
static uint16_t wide[WIDE_H][WIDE_W];
static uint16_t rows[WIDE_H * WIDE_W];
static int outside; /* a copy that left its surface */

int vramIsDrawn(VRect r) { (void)r; return 0; }

static uint16_t* at(int surface, int x, int y) { return surface ? &wide[y][x] : &vramShadow[y][x]; }

static int fits(int surface, int x, int y, int w, int h) {
    int ok = x >= 0 && y >= 0 && w >= 0 && h >= 0 && x + w <= (surface ? WIDE_W : VRAM_W) &&
             y + h <= (surface ? WIDE_H : VRAM_H);
    outside += !ok;
    return ok;
}

void gvkCopy(int from, int sx, int sy, int to, int dx, int dy, int w, int h) {
    if (!fits(from, sx, sy, w, h) || !fits(to, dx, dy, w, h)) return;
    for (int y = 0; y < h; y++) memcpy(&rows[(size_t)y * w], at(from, sx, sy + y), (size_t)w * 2);
    for (int y = 0; y < h; y++) memcpy(at(to, dx, dy + y), &rows[(size_t)y * w], (size_t)w * 2);
}

void gvkUploadWide(VRect r, const uint16_t* src, int pitch) {
    int w = r.x1 - r.x0 + 1, h = r.y1 - r.y0 + 1;
    if (!fits(1, r.x0, r.y0, w, h)) return;
    for (int y = 0; y < h; y++) memcpy(&wide[r.y0 + y][r.x0], src + (size_t)y * pitch, (size_t)w * 2);
}

void gvkReadWide(uint16_t* dst, int x, int y, int w, int h) {
    if (!fits(1, x, y, w, h)) return;
    for (int k = 0; k < h; k++) memcpy(dst + (size_t)k * w, &wide[y + k][x], (size_t)w * 2);
}

static uint16_t rgb15(uint32_t rgb) {
    return (uint16_t)((rgb >> 3 & 31) | (rgb >> 11 & 31) << 5 | (rgb >> 19 & 31) << 10);
}

void gp0WideFill(VRect r, uint32_t rgb) {
    if (r.x0 > r.x1 || r.y0 > r.y1 || !fits(1, r.x0, r.y0, r.x1 - r.x0 + 1, r.y1 - r.y0 + 1)) return;
    for (int y = r.y0; y <= r.y1; y++) {
        for (int x = r.x0; x <= r.x1; x++) wide[y][x] = rgb15(rgb);
    }
}

void gp0Flush(void) {}
void gvkHiEffectReset(void) {}
void gvkHiFrameCleared(VRect r, int dx, int dy) { (void)r; (void)dx; (void)dy; }
void gvkPrepareWideCapture(int columns, int height, int pictureW, int pictureH) {
    (void)columns; (void)height; (void)pictureW; (void)pictureH;
}
void gvkWidePictureReset(void) {}
int gvkWidePictureBegin(int w, int h) { (void)w; (void)h; return 0; }
void gvkWidePictureEnd(int x, int y, int w, int h, int margin) { (void)x; (void)y; (void)w; (void)h; (void)margin; }
void textureDumpMode(int mode) { (void)mode; }
void gpuLog(const char* fmt, ...) { (void)fmt; }

static VRect area(const RECT* r) { return (VRect){r->x, r->y, r->x + r->w - 1, r->y + r->h - 1}; }

void ClearImage(RECT* rect, s32 r, s32 g, s32 b) {
    uint32_t rgb = (uint32_t)(b & 0xFF) << 16 | (uint32_t)(g & 0xFF) << 8 | (uint32_t)(r & 0xFF);
    if (!fits(0, rect->x, rect->y, rect->w, rect->h)) return;
    for (int y = 0; y < rect->h; y++) {
        for (int x = 0; x < rect->w; x++) vramShadow[rect->y + y][rect->x + x] = rgb15(rgb);
    }
    wideFill(area(rect), rgb);
}

void LoadImage(RECT* rect, void* data) {
    if (!fits(0, rect->x, rect->y, rect->w, rect->h)) return;
    for (int y = 0; y < rect->h; y++) {
        memcpy(&vramShadow[rect->y + y][rect->x], (const uint16_t*)data + y * rect->w, (size_t)rect->w * 2);
    }
    wideLoad(area(rect));
}

s32 StoreImage(RECT* rect, u32* data) {
    if (!fits(0, rect->x, rect->y, rect->w, rect->h)) return 0;
    for (int y = 0; y < rect->h; y++) {
        memcpy((uint16_t*)data + y * rect->w, &vramShadow[rect->y + y][rect->x], (size_t)rect->w * 2);
    }
    return 0;
}

s32 MoveImage(RECT* rect, s32 x, s32 y) {
    gvkCopy(0, rect->x, rect->y, 0, x, y, rect->w, rect->h);
    wideMove(area(rect), (VRect){x, y, x + rect->w - 1, y + rect->h - 1});
    return 0;
}

s32 DrawSync(s32 mode) { (void)mode; return 0; }

/* The conversion's place in its strip (field .bss), and its two buffers. */
s32 color24BitComponentIndex;
u32* color24BitSource;
u32 color24BitWord;
u32* color15BitDest;
s32 pcHeapRequestBytes(s32 size) { return size; }
static _Alignas(16) uint8_t heap[2][0x10000];
static int allocated;
void* allocateHeap(s32 size, s32 flags) {
    (void)flags;
    return size > 0 && size <= (s32)sizeof heap[0] && allocated < 2 ? heap[allocated++] : NULL;
}
s32 freeHeap(void* ptr) { (void)ptr; allocated--; return 0; }

/* ---- the display's settings ---- */

static int aspectWide, expanded;
int presentAspect(int* w, int* h) {
    if (w != NULL) *w = aspectWide ? 16 : 4;
    if (h != NULL) *h = aspectWide ? 9 : 3;
    return aspectWide ? PRESENT_ASPECT_WIDE : PRESENT_ASPECT_4_3_TV;
}
int presentFillMode(void) { return 0; }
int presentExpandedVertical(void) { return expanded; }

/* ---- what a match's start asks of the platform ---- */

GameState gameState;
static uint32_t vblank;
static int restarts;
static void (*restartEntry)(void);

u8 battlingEntryParams, battlingEntryMatchType, battlingEntryGear1, battlingEntryGear2;
u8 battlingEntryWinsNeeded, battlingEntryComLevel;
void portStartKeepMusic(int music) { (void)music; }
uint32_t hwVSyncCount(void) { return vblank; }
int pcPhotoDrawing(void) { return 0; }
int netplayActive(void) { return 0; }
int pcArenaSession(void) { return PC_ARENA_IDLE; }
int pcVersusSession(void) { return PC_VERSUS_IDLE; }
int pcGauntletMenuIntroActive(void) { return 0; }
int portStartVersus(int* table, int* config) { (void)table; (void)config; return 0; }
int portGameMode(void) { return 1; }
void settingsDescribe(const char* key, const char* comment) { (void)key; (void)comment; }
int settingsInt(const char* key, int def) { (void)key; return def; }
int settingsBool(const char* key, int def) { (void)key; return def; }
int stateBusy(void) { return 0; }
int stateKept(void) { return 0; }
int stateRestartAvailable(const char** why) { (void)why; return 1; }
void softReboot(void) {}
void stateRequestRestart(int keep, void (*entry)(void)) {
    restarts += keep;
    restartEntry = entry;
}
void stateRequestReturn(void) {}
int cdBootDiscNumber(void) { return 1; }
int cdSwapOtherNumber(void) { return 2; }
const char* cdSwapPath(int which) { (void)which; return NULL; }
int cdSwapForReset(void) { return 0; }
void cdBootTablesReload(void) {}

/* No request in the environment, so no card's save or roster is asked for (arena.c envMatch). */
int cardGameRegion(void) { return 'U'; }
int cardGameSaves(CardGameSave* out, int max, int region) { (void)out; (void)max; (void)region; return 0; }
const uint8_t* cardGameSaveBlock(const CardGameSave* save) { (void)save; return NULL; }
int xgPartyGameCodes(uint8_t codes[XG_PARTY_CODE_TABLE]) { (void)codes; return 0; }
int xgPartyReadItems(const uint8_t* block, uint8_t counts[XG_PARTY_ITEMS]) { (void)block; (void)counts; return 0; }
int xgPartyCheck(const XgPartyRecord* r, const uint8_t* codes, XgPartyWhy* why) {
    (void)r; (void)codes; (void)why;
    return XG_PARTY_NO_CODES;
}
int xgPartyPackGame(XgPartyRecord* out, const GameState* state, const int members[XG_PARTY_MEMBERS], const uint8_t* codes,
                    XgPartyWhy* why) {
    (void)state;
    return xgPartyPack(out, NULL, members, codes, why);
}
int xgPartyPack(XgPartyRecord* out, const uint8_t* block, const int members[XG_PARTY_MEMBERS], const uint8_t* codes,
                XgPartyWhy* why) {
    (void)out; (void)block; (void)members; (void)codes; (void)why;
    return XG_PARTY_NO_CODES;
}
const XgHeroTables* xgHeroGameTables(void) { return NULL; }
const XgHeroTables* xgHeroImageTables(const char* path) { (void)path; return NULL; }
int xgHeroMake(XgPartyRecord* out, const XgHeroTables* t, const XgHeroAsk* ask, const uint8_t* codes, XgPartyWhy* why) {
    (void)out; (void)t; (void)ask; (void)codes; (void)why;
    return XG_PARTY_NO_CODES;
}
int pcArenaLoadoutApprove(ArenaLoadoutReview* r, int player, int approve) { (void)r; (void)player; (void)approve; return 0; }
int pcArenaRosterStart(const ArenaLoadoutReview* r, const char** why) { (void)r; (void)why; return 0; }
void pcArenaRosterClear(void) {}

/* ---- the checks ---- */

#define BUFFER_W 320
#define BUFFER_H 224
#define KERNEL_W 384 /* what kernelMain clears: 384 x 480 */
#define KERNEL_H 480
#define MOVIE_W 480  /* a 24-bit frame's columns */
#define CAPTURE_X 704
#define CAPTURE_Y 256

/* A texture page's texel: each byte is at least 0x40, so 24-bit pixels made of them are lit in every channel. */
static uint16_t texel(int x, int y) { return (uint16_t)((0x40 | (y & 63)) << 8 | (0x40 | (x & 63))); }

static int lit(const uint16_t* p, int pitch, int w, int h, int* x0, int* x1) {
    int n = 0;
    *x0 = w;
    *x1 = -1;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            if ((p[(size_t)y * pitch + x] & 0x7FFF) == 0) continue;
            n++;
            if (x < *x0) *x0 = x;
            if (x > *x1) *x1 = x;
        }
    }
    return n;
}

static GpuDisplay display(int y) {
    return (GpuDisplay){.y = y, .w = BUFFER_W, .h = 216, .enabled = 1, .tvLine = 10, .clocks = 8, .rows = 1,
                        .frameLines = 240};
}

/* Displays the buffer at y. A strip from the old textures, `strip` pixels wide and at the right of the 4:3 picture,
 * or nothing lit at all (0): in the buffer, and in the picture shown with its margins and extra rows. */
static int shown(int y, int strip) {
    static uint16_t picture[WIDE_W * WIDE_SLOT_H];
    GpuDisplay d = display(y);
    int x0, x1;
    vblank++;
    wideVBlank(&d);
    int n = lit(&vramShadow[y][0], VRAM_W, BUFFER_W, BUFFER_H, &x0, &x1);
    CHECK(n == strip * BUFFER_H);
    if (strip) CHECK(x0 == BUFFER_W - strip && x1 == BUFFER_W - 1);
    const WideView* v = wideCurrentView();
    CHECK(v->has || !aspectWide);
    if (!v->has) return 0; /* the 4:3 picture alone: the buffer, checked above */
    CHECK(v->m == (aspectWide ? 56 : 0) && v->w == BUFFER_W + 2 * v->m && v->h >= d.h);
    CHECK((size_t)v->w * v->h <= sizeof picture / sizeof picture[0]);
    gvkReadWide(picture, v->x, v->y, v->w, v->h);
    n = lit(picture, v->w, v->w, v->h, &x0, &x1);
    if (strip == 0) {
        CHECK(n == 0);
    } else {
        CHECK(n >= strip * d.h && x0 == v->m + BUFFER_W - strip && x1 == v->m + BUFFER_W - 1);
    }
    return 0;
}

/* The kernel's clear, the start's state and the field's first pictures (bootField), as the restart runs them. */
static int restart(int match, int strip) {
    int x0, x1;
    GpuDisplay off = display(0);
    off.enabled = 0; /* ResetGraph: until the kernel turns the display on again */
    pcArenaSoftReset();
    vblank++;
    wideVBlank(&off);
    ClearImage(&(RECT){0, 0, KERNEL_W, KERNEL_H}, 0, 0, 0);
    CHECK(pcArenaStartState() == match);
    pcWideSetMode(PC_WIDE_FIELD);
    CHECK(!shown(0, 0));
    convert24BitScreenTo15Bit(0);
    CHECK(allocated == 0);
    MoveImage(&(RECT){0, 256, BUFFER_W, BUFFER_H}, 0, 0);
    CHECK(!shown(0, strip));
    MoveImage(&(RECT){0, 0, BUFFER_W, BUFFER_H}, CAPTURE_X, CAPTURE_Y);
    MoveImage(&(RECT){0, 0, BUFFER_W, BUFFER_H}, 0, 256);
    /* the capture the field draws back and fades: VRAM's, and the wide one with its margins */
    CHECK(lit(&vramShadow[CAPTURE_Y][CAPTURE_X], VRAM_W, BUFFER_W, BUFFER_H, &x0, &x1) == strip * BUFFER_H);
    if (aspectWide) {
        static uint16_t captured[WIDE_W * WIDE_SLOT_H];
        int m, top, bottom;
        CHECK(pcWideCaptureReadFrame(&(RECT){CAPTURE_X, CAPTURE_Y, BUFFER_W, BUFFER_H}, captured,
                                     WIDE_W * WIDE_SLOT_H, &m, &top, &bottom));
        int w = BUFFER_W + 2 * m;
        int n = lit(captured, w, w, BUFFER_H + top + bottom, &x0, &x1);
        CHECK(strip ? n >= strip * BUFFER_H : n == 0);
    }
    CHECK(!shown(256, strip));
    CHECK(outside == 0);
    return 0;
}

/* The texels of the game in progress that no part of the start uses are as they were. */
static int restKept(int cleared) {
    for (int y = 0; y < VRAM_H; y++) {
        for (int x = 0; x < VRAM_W; x++) {
            if ((x < KERNEL_W && y < KERNEL_H) || (x >= CAPTURE_X && y >= CAPTURE_Y && y < CAPTURE_Y + BUFFER_H)) continue;
            int movie = x >= KERNEL_W && x < MOVIE_W && y < BUFFER_H;
            CHECK(vramShadow[y][x] == (movie && cleared ? 0 : texel(x, y)));
        }
    }
    return 0;
}

/* The game in progress: its textures all over VRAM, and a field in both frame buffers, grey to the wide picture's
 * edges. */
static int playing(void) {
    memset(wide, 0, sizeof wide);
    wideReset();
    pcWideSetMode(PC_WIDE_FIELD);
    for (int y = 0; y < VRAM_H; y++) {
        for (int x = 0; x < VRAM_W; x++) vramShadow[y][x] = texel(x, y);
    }
    for (int i = 0; i < 4; i++) {
        GpuDisplay d = display(i & 1 ? 256 : 0);
        vblank++;
        wideVBlank(&d);
        ClearImage(&(RECT){0, i & 1 ? 0 : 256, BUFFER_W, BUFFER_H}, 64, 64, 64);
    }
    const WideView* v = wideCurrentView();
    if (aspectWide) CHECK(v->has && v->m == 56 && (wide[v->y][v->x] & 0x7FFF) != 0);
    return 0;
}

static int match(const char* name, int kind, int table, int config) {
    static const int fei[3] = {0, 255, 255};
    caseName = name;
    CHECK(!playing());
    int before = restarts;
    CHECK(pcArenaMatchStart(kind, table, config, fei, 0) == 1);
    CHECK(restarts == before + 1 && restartEntry == softReboot); /* the game kept, and the soft reset's start */
    CHECK(!restart(1, 0));
    CHECK(!restKept(1));
    /* again, as a soft reset inside the match does */
    CHECK(!playing());
    CHECK(!restart(1, 0));
    pcVersusTaken(); /* the field takes a versus battle's request */
    /* and back to the game, for the next match */
    pcArenaMatchLeave();
    vblank++;
    pcArenaVBlank();
    CHECK(pcArenaMatchOn() == 0);
    return 0;
}

int main(void) {
    static const struct { const char* name; int wide, expanded; } views[] = {
        {"16:9, extra rows", 1, 1}, {"16:9", 1, 0}, {"4:3, extra rows", 0, 1}, {"4:3", 0, 0}};
    static const char* const games[] = {"cards", "rps", "metronome", "pop", "balloons"};
    for (int i = 0; i < 4; i++) {
        aspectWide = views[i].wide;
        expanded = views[i].expanded;
        /* the control: with no match asked nothing clears them, and the last 64 columns show them */
        caseName = views[i].name;
        CHECK(!playing());
        CHECK(!restart(0, 64));
        CHECK(!restKept(0));
        for (int g = MINIGAME_CARDS; g <= MINIGAME_BALLOONS; g++) {
            CHECK(!match(games[g - MINIGAME_CARDS], ARENA_MATCH_MINIGAME, g, pcMinigameTerms(g, 0, 1)));
        }
        CHECK(!match("a versus battle", ARENA_MATCH_VERSUS, 3, 0));
        CHECK(!match("a mirror match", ARENA_MATCH_MIRROR, 0, 0));
    }
    printf("widestarttest: %d checks passed\n", checks);
    return 0;
}
