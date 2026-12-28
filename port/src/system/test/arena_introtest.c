/* The arena intro holds for two shatter draws or until the match returns. */
#include <stdio.h>

#include "common.h"
#include "main/game_state.h"
#include "pc_arena.h"
#include "pc_photo.h"
#include "pc_wide.h"
#include "psyq.h"
#include "card/heroes.h"
#include "card/saves.h"
#include "cd/cd.h"
#include "gpu/gpu.h"

#include "../arena.h"
#include "../arena_roster.h"
#include "../gauntlet.h"
#include "../hw.h"
#include "../settings.h"
#include "../start.h"
#include "../stateimage.h"

/* The reset, kernel and presenter ask these of arena.c. */
void pcArenaSoftReset(void);
int pcArenaBootMode(void);
int pcArenaStartState(void);
int pcArenaBattleIntroHidden(void);

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

GameState gameState;
int pcWideView;
u8 battlingEntryParams, battlingEntryMatchType, battlingEntryGear1, battlingEntryGear2;
u8 battlingEntryWinsNeeded, battlingEntryComLevel;
static int returns;
static int drawing;
int pcPhotoDrawing(void) { return drawing; }
static int uploads, wideUploads;

/* A local match can start, with no other session or start options. */
int pcArenaSession(void) { return PC_ARENA_IDLE; }
int pcVersusSession(void) { return PC_VERSUS_IDLE; }
int pcGauntletMenuIntroActive(void) { return 0; }
int portStartVersus(int* table, int* config) { (void)table; (void)config; return 0; }
int portGameMode(void) { return 1; }
int pcWideGetMode(void) { return PC_WIDE_FIELD; }
void portStartKeepMusic(int music) { (void)music; }
int netplayActive(void) { return 0; }
uint32_t hwVSyncCount(void) { return 0; }
void settingsDescribe(const char* key, const char* comment) { (void)key; (void)comment; }
int settingsInt(const char* key, int def) { (void)key; return def; }
int settingsBool(const char* key, int def) { (void)key; return def; }

/* Boot and return are deferred by the real save-state dispatcher. */
int stateBusy(void) { return 0; }
int stateKept(void) { return 0; } /* the vblank here is after the return */
int stateRestartAvailable(const char** why) { (void)why; return 1; }
void softReboot(void) {}
void stateRequestRestart(int keep, void (*entry)(void)) { (void)keep; (void)entry; }
void stateRequestReturn(void) { returns++; }

/* The other matches pcArenaVBlank can start from the environment. */
void pcArenaRosterClear(void) {}
int pcArenaRosterStart(const ArenaLoadoutReview* review, const char** why) { (void)review; (void)why; return 0; }
int pcArenaLoadoutApprove(ArenaLoadoutReview* review, int player, int approve) {
    (void)review; (void)player; (void)approve;
    return 0;
}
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

/* A different pattern for each menu, varying across both rows and columns. */
static int captureOK, captures, menuW, menuH;
static uint16_t menuPixel(int x, int y) {
    return 0x8000 | ((x + 97 * y + captures) & 0x7FFF);
}

int gpuCaptureMenu15(uint16_t* pixels, int w, int h) {
    captures++;
    if (!captureOK) return 0;
    menuW = w;
    menuH = h;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) pixels[y * w + x] = menuPixel(x, y);
    }
    return 1;
}

/* The menu fills the whole view. VRAM gets just its middle 320 columns. */
static int menuTexture(const RECT* rect, const uint16_t* pixels, int margin) {
    if (rect == NULL || pixels == NULL) return 0;
    if (rect->x != 0x2C0 || rect->y != 0x100 || rect->w != 320 || rect->h != 224) return 0;
    int width = 320 + 2 * margin;
    int left = pcWideView - margin;
    for (int y = 0; y < 224; y++) {
        int sy = y * menuH / 224;
        for (int x = 0; x < width; x++) {
            int sx = (left + x) * menuW / (320 + 2 * pcWideView);
            if (pixels[y * width + x] != menuPixel(sx, sy)) {
                fprintf(stderr, "Shatter pixel %d,%d (margin %d) differs from menu pixel %d,%d\n", x, y, margin, sx, sy);
                return 0;
            }
        }
    }
    return 1;
}

void ClearImage(RECT* rect, s32 r, s32 g, s32 b) { (void)rect; (void)r; (void)g; (void)b; }
void LoadImage(RECT* rect, void* data) {
    uploads++;
    CHECK(menuTexture(rect, data, 0));
}
void pcWideCaptureLoad(const void* rect, const void* buf, int m, int shifted) {
    wideUploads++;
    CHECK(m == pcWideView && !shifted && menuTexture(rect, buf, m));
}
s32 DrawSync(s32 mode) { (void)mode; return 0; }

/* Disc 1 is in the drive (a minigame whose field is that disc's can start). */
int cdBootDiscNumber(void) { return 1; }
int cdSwapOtherNumber(void) { return 2; }
const char* cdSwapPath(int which) { (void)which; return NULL; }
int cdSwapForReset(void) { return 0; }
void cdBootTablesReload(void) {}

enum { NO_CAPTURE, FAILED_CAPTURE, MENU_CAPTURE };

static void askBattling(int capture) {
    CHECK(pcArenaMatchStart(ARENA_MATCH_BATTLING, 0, 1, NULL, 0));
    CHECK(pcArenaMatchPhase(NULL) == ARENA_PHASE_PENDING);
    if (capture != NO_CAPTURE) {
        int before = captures;
        captureOK = capture == MENU_CAPTURE;
        pcArenaCaptureMenuPicture();
        CHECK(captures == before + 1);
    }
}

/* The kernel decides about the logo before it applies the match's start. */
static int bootBattling(void) {
    uploads = wideUploads = 0;
    pcArenaSoftReset();
    int skipLogo = pcArenaHoldBattleIntro();
    CHECK(pcArenaBootMode() == 4);
    CHECK(pcArenaStartState() == 1);
    CHECK(pcArenaMatchOn() == 1);
    return skipLogo;
}

static void menuIntro(int margin) {
    askBattling(MENU_CAPTURE);
    CHECK(bootBattling() == 1);
    CHECK(pcArenaBattleIntroHidden());
    pcWideView = margin;
    CHECK(pcArenaUploadMenuShatter() == margin);
    CHECK(uploads == 1 && wideUploads == 1);
    CHECK(pcArenaBattleIntroHidden());
    pcArenaGlassShatterStarted();
    CHECK(pcArenaBattleIntroHidden());
    pcArenaGlassShatterStarted();
    CHECK(pcArenaBattleIntroHidden() == 0);
    pcWideView = 0;
}

static int noShatter(void) {
    int hidden = pcArenaBattleIntroHidden();
    int margin = pcArenaUploadMenuShatter();
    return !hidden && margin == -1 && uploads == 0 && wideUploads == 0;
}

static void leaveBattling(void) {
    int before = returns;
    uploads = wideUploads = 0;
    pcArenaMatchQuit();
    CHECK(returns == before + 1);
    CHECK(pcArenaMatchPhase(NULL) == ARENA_PHASE_LEAVING);
    CHECK(noShatter());
    pcArenaVBlank();
    CHECK(pcArenaMatchPhase(NULL) == ARENA_PHASE_IDLE);
}

int main(void) {
    const int party[3] = {0, 255, 255};
    CHECK(pcArenaMatchStart(ARENA_MATCH_VERSUS, 0, 0, party, 0));

    CHECK(pcArenaHoldBattleIntro());
    CHECK(pcArenaBattleIntroHidden());
    drawing = 1;
    pcArenaGlassShatterStarted();
    pcArenaMatchLeave();
    drawing = 0;
    CHECK(!returns && pcArenaBattleIntroHidden());
    pcArenaGlassShatterStarted();
    CHECK(pcArenaBattleIntroHidden());
    pcArenaGlassShatterStarted();
    CHECK(pcArenaBattleIntroHidden() == 0);

    /* Hold again and quit before either buffer draws this intro. */
    CHECK(pcArenaHoldBattleIntro());
    CHECK(pcArenaBattleIntroHidden());
    pcArenaMatchQuit();
    CHECK(returns == 1);
    CHECK(pcArenaBattleIntroHidden() == 0);
    CHECK(pcArenaUploadMenuShatter() == -1);
    CHECK(uploads == 0);

    pcArenaVBlank(); /* the kept game is back */
    CHECK(pcArenaMatchPhase(NULL) == ARENA_PHASE_IDLE);

    /* Only the first boot shatters the menu, even though the picture is still there. */
    menuIntro(0);
    pcArenaMatchRematch();
    CHECK(bootBattling() == 1);
    CHECK(noShatter());
    CHECK(bootBattling() == 1); /* the player's own soft reset */
    CHECK(noShatter());
    leaveBattling();

    menuIntro(54);
    leaveBattling();

    /* A start without the menu must not use the previous match's picture. */
    askBattling(NO_CAPTURE);
    CHECK(bootBattling() == 1);
    CHECK(noShatter());
    leaveBattling();

    askBattling(FAILED_CAPTURE);
    CHECK(bootBattling() == 1);
    CHECK(noShatter());
    leaveBattling();

    /* Leave before Battling draws either buffer. */
    askBattling(MENU_CAPTURE);
    CHECK(bootBattling() == 1);
    CHECK(pcArenaBattleIntroHidden());
    leaveBattling();

    CHECK(pcArenaHoldBattleIntro() == 0); /* ordinary boot */
    CHECK(noShatter());

    return failures != 0;
}
