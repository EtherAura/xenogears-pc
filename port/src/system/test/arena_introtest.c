/* The arena intro holds for two shatter draws or until the match returns. */
#include <stdio.h>

#include "common.h"
#include "main/game_state.h"
#include "pc_arena.h"
#include "pc_wide.h"
#include "psyq.h"

#include "../arena.h"
#include "../gauntlet.h"
#include "../hw.h"
#include "../settings.h"
#include "../start.h"
#include "../stateimage.h"

/* The presenter calls this hook through a weak declaration. */
int pcArenaBattleIntroHidden(void);

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

GameState gameState;
int pcWideView;
static int returns;
static int uploads;

/* A local match can start, with no other session or start options. */
int pcArenaSession(void) { return PC_ARENA_IDLE; }
int pcVersusSession(void) { return PC_VERSUS_IDLE; }
int pcGauntletMenuIntroActive(void) { return 0; }
int portStartVersus(int* table, int* config) { (void)table; (void)config; return 0; }
int portGameMode(void) { return 1; }
int netplayActive(void) { return 0; }
uint32_t hwVSyncCount(void) { return 0; }
void settingsDescribe(const char* key, const char* comment) { (void)key; (void)comment; }
int settingsInt(const char* key, int def) { (void)key; return def; }
int settingsBool(const char* key, int def) { (void)key; return def; }

/* Boot and return are deferred by the real save-state dispatcher. */
int stateRestartAvailable(const char** why) { (void)why; return 1; }
void softReboot(void) {}
void stateRequestRestart(int keep, void (*entry)(void)) { (void)keep; (void)entry; }
void stateRequestReturn(void) { returns++; }

void LoadImage(RECT* rect, void* data) { (void)rect; (void)data; uploads++; }
void pcWideCaptureLoad(const void* rect, const void* buf, int m, int shifted) {
    (void)rect;
    (void)buf;
    (void)m;
    (void)shifted;
}
s32 DrawSync(s32 mode) { (void)mode; return 0; }

/* Disc 1 is in the drive (a minigame whose field is that disc's can start). */
int cdBootDiscNumber(void) { return 1; }
int cdSwapOtherNumber(void) { return 2; }
const char* cdSwapPath(int which) { (void)which; return NULL; }

int main(void) {
    const int party[3] = {0, 255, 255};
    CHECK(pcArenaMatchStart(ARENA_MATCH_VERSUS, 0, 0, party, 0));

    CHECK(pcArenaHoldBattleIntro());
    CHECK(pcArenaBattleIntroHidden());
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

    return failures != 0;
}
