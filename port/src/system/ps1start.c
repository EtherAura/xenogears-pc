/* Re-enter a room from the game records in a PS1 save state. Only the
 * checked record and clock survive the read. The field boots normally. */
#include "ps1start.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "card/party.h"
#include "card/savecheck.h"
#include "cd/cd.h"
#include "cd/verify.h"
#include "gamedata.h"
#include "gamestack.h"
#include "netplay.h"
#include "ps1addr.h"
#include "ps1unpack.h"
#include "start.h"
#include "stateimage.h"

extern s32 fieldBootedOnce, g_playTimeInVsync;
extern u8 g_playTimeHours, g_playTimeMinutes, g_playTimeSeconds;

typedef struct {
    GameState game;
    u8 hours, minutes, seconds;
    s32 vsync;
} Room;

static struct {
    Room room;
    int pending, active;
} start;

typedef struct {
    const char* image;
    const uint8_t* boot;
    Room room;
} Source;

static uint32_t word(const uint8_t* p) {
    return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

static const uint8_t* at(const uint8_t* ram, uint32_t address, size_t bytes) {
    return ps1Range(address, bytes) ? ram + (address & (PS1_RAM_SIZE - 1)) : NULL;
}

/* Stay within even the movie overlay. Above that, bytes left behind by
 * an earlier field could look like the program still running. */
enum { FIRST = 0x1800, STEP = 0x580, PROBES = 17, WIDTH = 64, SPAN = FIRST + (PROBES - 1) * STEP + WIDTH };

static int matches(const char* image, const char* module, const uint8_t* loaded) {
    uint32_t bytes;
    uint8_t* file = portDataReadModule(image, module, &bytes);
    int votes = 0;
    if (file && bytes >= SPAN) {
        for (int i = 0; i < PROBES; i++) {
            size_t off = FIRST + i * STEP;
            const uint8_t* p = file + off;
            if (memcmp(p, p + 1, WIDTH - 1) && !memcmp(loaded + off, p, WIDTH)) votes++;
        }
    }
    free(file);
    return votes > PROBES / 2;
}

static const char* checkOverlay(const uint8_t* ram, const Source* src) {
    /* ps1StateInspect has checked the boot header and the loaded extent.
     * Take the pointer from that program on disc, never from the state. */
    uint32_t load = word(src->boot + 0x18), bytes = word(src->boot + 0x1C);
    if (!ps1Range(load, bytes) || !ps1Range(PS1_overlayLoadAddress, 4)) return ps1BadProgram;
    uint32_t off = (PS1_overlayLoadAddress & (PS1_RAM_SIZE - 1)) - (load & (PS1_RAM_SIZE - 1));
    if (off > bytes || bytes - off < 4) return ps1BadProgram;
    uint32_t address = word(src->boot + 2048 + off);
    const uint8_t* loaded = at(ram, address, SPAN);
    if (!loaded || (address & 3)) return ps1BadProgram;

    if (matches(src->image, "field", loaded)) return NULL;
    if (matches(src->image, "movie", loaded)) return "This save state was made during a movie.";
    if (matches(src->image, "worldmap", loaded)) return "This save state was made on the world map.";
    if (matches(src->image, "battle", loaded) || matches(src->image, "battling", loaded))
        return "This save state was made during a fight.";
    return "The running code in this save state does not match a room on this disc.";
}

static const char* checkRecords(const char* image, const GameState* game) {
    uint8_t codes[XG_PARTY_CODE_TABLE];
    CardSaveTables tables;
    if (!cardSaveImageTables(image, &tables, codes)) return "Cannot read the game tables from this disc.";
    if (!xgPartyGameNamesOk(game, tables.codes)) return "A character or Gear name in this save state is invalid.";
    CardSaveWhy bad;
    if (cardSaveCheckGame(game, &tables, &bad)) return NULL;
    if (strstr(bad.field, "gear")) return "A Gear in this save state is invalid.";
    if (strstr(bad.field, "inventory")) return "An item in this save state is invalid.";
    if (strstr(bad.field, "fieldVarsBackup")) return "The story progress in this save state is invalid.";
    if (strstr(bad.field, "party") || strstr(bad.field, "abilities"))
        return "A character in this save state is invalid.";
    return "This save state has invalid world map data.";
}

static const char* readRoom(const uint8_t* ram, void* context) {
    Source* src = context;
    const char* reason = checkOverlay(ram, src);
    if (reason) return reason;
    Room* room = &src->room;
    GameState* game = &room->game;
    _Static_assert(sizeof(GameState) == 0x2358, "PS1 game state layout");
    const uint8_t* kernel = at(ram, PS1_gameState, sizeof *game);
    const uint8_t* vars = at(ram, PS1_fieldVars, sizeof game->m1930_fieldVarsBackup);
    const uint8_t* field = at(ram, PS1_fieldMapNumber, 4);
    const uint8_t* movie = at(ram, PS1_fieldMoviePlayerStatus, 4);
    const uint8_t* menu = at(ram, PS1_g_menuIdToOpen, 4);
    const uint8_t* music = at(ram, PS1_currentlyPlayingMusic, 4);
    const uint8_t* party = at(ram, PS1_currentParty, 3 * 4);
    const uint8_t* hours = at(ram, PS1_g_playTimeHours, 1);
    const uint8_t* minutes = at(ram, PS1_g_playTimeMinutes, 1);
    const uint8_t* seconds = at(ram, PS1_g_playTimeSeconds, 1);
    const uint8_t* vsync = at(ram, PS1_g_playTimeInVsync, 4);
    if (!kernel || !vars || !field || !movie || !menu || !music || !party || !hours || !minutes || !seconds || !vsync)
        return ps1Unreadable;

    uint32_t id = word(field);
    if ((id & 0x3FFF) == 490) return "This save state was made at the title screen.";
    if (word(movie) != UINT32_MAX) return "This save state was made during a movie.";
    if (word(menu) != 0xFF) return "This save state was made in a menu.";
    if (id > UINT16_MAX || (id & 0x3FFF) > 729) return "The room number in this save state is invalid.";
    memcpy(game, kernel, sizeof *game);
    /* saveStateToKernel saves 512 halfwords. Use the live disc slot too. */
    memcpy(game->m1930_fieldVarsBackup, vars, sizeof game->m1930_fieldVarsBackup);
    game->m2320_worldmapMode = game->m1930_fieldVarsBackup[1];
    game->m231C_cameraYaw = (u16)(game->m1930_fieldVarsBackup[4] << 9);
    game->m231A_fieldID = (u16)id;
    if (game->m1930_fieldVarsBackup[82] > 1) return "The disc number in this save state is invalid.";
    if (word(music) >= 74 && word(music) != 0xFF) return "The music number in this save state is invalid.";
    game->m2322_previouslyPlayingMusic = (u16)word(music);
    for (int i = 0; i < 3; i++) {
        uint32_t member = word(party + 4 * i);
        if (member == 0xFF && i == 0) return "This save state has no party leader.";
        if (member > 10 && member != 0xFF) return "This save state has an unknown party member.";
        game->m1D34_currentParty[i] = (u8)member;
    }
    if (*hours > 100 || *minutes >= 60 || *seconds >= 60 || (*hours == 100 && (*minutes || *seconds)) ||
        word(vsync) >= 216000000u)
        return "The play time in this save state is invalid.";
    room->hours = *hours;
    room->minutes = *minutes;
    room->seconds = *seconds;
    room->vsync = (s32)word(vsync);
    if (game->m1924_gold < 0 || game->m1924_gold > 9999999) return "The gold in this save state is invalid.";
    return checkRecords(src->image, game);
}

static int refuse(char* why, size_t size, const char* reason) {
    /* Some restart reasons are menu labels without a final period. */
    size_t n = strlen(reason);
    if (why && size) snprintf(why, size, "%s%s", reason, n && reason[n - 1] == '.' ? "" : ".");
    return 0;
}

int ps1StartRequestOnDisc(const Ps1StateBytes* file, const char* image, const char* exe, char* why, size_t size) {
    if (netplayRefuses("a PS1 save state")) return refuse(why, size, "Cannot start a PS1 save state during netplay.");
    const char* reason = NULL;
    if (gameStackActive() && !stateRestartAvailable(&reason))
        return refuse(why, size, reason && *reason ? reason : "The game cannot restart now.");
    if (!file || !file->data || !file->size) return refuse(why, size, ps1Cut);
    if (file->size > PS1_STATE_LIMIT) return refuse(why, size, ps1TooLarge);
    if (!image || !*image || !exe || !*exe) return refuse(why, size, ps1BadProgram);
    uint32_t bytes = 0;
    uint8_t* boot = portDataReadBoot(image, exe, PS1_STATE_LIMIT, &bytes);
    Source src = {.image = image, .boot = boot};
    reason = ps1StateInspectWith(file, boot, bytes, readRoom, &src);
    free(boot);
    if (reason) return refuse(why, size, reason);
    if (portStartWaiting()) return refuse(why, size, PORT_START_WAITING);

    start.room = src.room;
    start.pending = 1;
    if (why && size) *why = '\0';
    return 1;
}

int ps1StartRequest(const char* path, char* why, size_t size) {
    Ps1StateBytes file;
    const char* reason = ps1StateRead(path, &file);
    if (reason) return refuse(why, size, reason);
    const char* image = cdSwapPath(0);
    CdImageInfo info;
    int ok;
    if (!cdVerifyImageQuiet(image, &info) || strcmp(info.region, portDataRegionName()))
        ok = refuse(why, size, "Cannot read a disc for this release from the drive.");
    else
        ok = ps1StartRequestOnDisc(&file, image, info.exe, why, size);
    free(file.data);
    return ok;
}

int ps1StartPending(void) {
    return start.pending;
}

void ps1StartPrepare(void) {
    start.active = 0;
    if (!start.pending) return;
    u16* disc = &start.room.game.m1930_fieldVarsBackup[82];
    if (cdBootDiscNumber() != *disc + 1 && !cdSwapForReset()) {
        fprintf(stderr, "Disc %d is unavailable, so this start uses the disc in the drive.\n", *disc + 1);
        *disc = cdBootDiscNumber() == 2;
    }
    cdBootTablesReload();
}

int ps1StartBootMode(void) {
    /* kernelMain asks again immediately after portStartState. */
    return start.pending || start.active ? 1 : -1;
}

int ps1StartState(void) {
    if (!start.pending) return 0;
    start.pending = 0;
    start.active = 1;
    gameState = start.room.game;
    g_playTimeHours = start.room.hours;
    g_playTimeMinutes = start.room.minutes;
    g_playTimeSeconds = start.room.seconds;
    g_playTimeInVsync = start.room.vsync;
    fieldBootedOnce = 1;
    if (gameState.m2322_previouslyPlayingMusic != 0xFF) portStartKeepMusic(gameState.m2322_previouslyPlayingMusic);
    return 1;
}

void ps1StartCancel(void) {
    start.pending = start.active = 0;
}
