#include "save_vars.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "common.h"
#include "main/game_state.h"
#include "pc_arena.h"
#include "system/arena.h"
#include "system/gameid.h"
#include "system/gauntlet.h"
#include "system/start.h"
#include "system/stateimage.h"
#include "system/system.h"

int xgSaveVarsGame(void) {
    return pcArenaGameLoaded() && !pcArenaMatchOn() && !pcGauntletLaunchActive() && !portSceneReplayActive();
}

int xgSaveVarsRoom(void) {
    return xgSaveVarsGame() && portGameMode() == 1 ? gameState.m231A_fieldID & 0x3FFF : -1;
}

int xgSaveVars(const CardGameSave* save, uint16_t vars[512]) {
    if (!save) {
        if (!xgSaveVarsGame()) return 0;
        memcpy(vars, gameState.m1930_fieldVarsBackup, sizeof(gameState.m1930_fieldVarsBackup));
    } else {
        const uint8_t* block = cardGameSaveBlock(save);
        if (!block) return 0;
        const uint8_t* p = block + CARD_SAVE_AT(offsetof(GameState, m1930_fieldVarsBackup));
        for (int i = 0; i < 512; ++i) vars[i] = p[2 * i] | p[2 * i + 1] << 8;
    }
    return 1;
}

/* A game has a list of first visits beside its settings, visits-<id>.txt.
 * Each line gives a field and its first play time in vblanks. An earlier
 * visit after loading an old save can move the time back. Keep the clock
 * plus one in memory so that zero means unseen. No save data is changed. */
enum { FIELDS = 730, TITLE = 490 };
typedef struct {
    unsigned id;
    int loaded;
    uint32_t first[FIELDS];
} Visits;

static Visits current;
extern s32 fieldMapNumber, g_playTimeInVsync;

static int validField(int field) {
    return field > 0 && field < FIELDS && field != TITLE;
}

static void readVisits(Visits* v) {
    if (v->loaded || !v->id) return;
    v->loaded = 1;
    char* path = gameRecordPath("visits", v->id);
    FILE* file = path ? fopen(path, "r") : NULL;
    free(path);
    if (!file) return;
    char line[64], end;
    unsigned field, time;
    while (fgets(line, sizeof line, file)) {
        if (sscanf(line, "%3u:%9u%c", &field, &time, &end) != 3 || end != '\n' ||
            !validField(field) || time >= 216000000u) continue;
        if (!v->first[field] || v->first[field] > time + 1) v->first[field] = time + 1;
    }
    fclose(file);
}

/* On the first save all the fields visited so far acquire the game's ID. */
static void writeVisits(int only) {
    if (!current.id) return;
    char* path = gameRecordPath("visits", current.id);
    FILE* file = path ? fopen(path, "a") : NULL;
    free(path);
    if (!file) return;
    const int begin = only ? only : 1, end = only ? only + 1 : FIELDS;
    for (int i = begin; i < end; ++i) {
        if (current.first[i]) fprintf(file, "%d:%u\n", i, (unsigned)current.first[i] - 1);
    }
    fclose(file);
}

void xgVisitGame(unsigned id, int assigned, int restoring) {
    if (stateKept()) return; /* while the player's game is parked */
    if (assigned) {
        current.id = id;
        current.loaded = 1;
        writeVisits(0);
    } else if (current.id != id || (!id && (!restoring || stateLoadingFile()))) {
        /* Two old saves or state files without IDs must not share a list.
         * Rewinding the running game, however, keeps its earlier visits. */
        current = (Visits){.id = id};
    }
}

void xgVisitField(void) {
    const int field = xgSaveVarsRoom();
    /* At a transition the kernel may already name the next room. */
    if (!validField(field) || field != (fieldMapNumber & 0x3fff) || g_playTimeInVsync < 0) return;
    readVisits(&current);
    const uint32_t when = (uint32_t)g_playTimeInVsync + 1;
    if (current.first[field] && current.first[field] <= when) return;
    current.first[field] = when;
    writeVisits(field);
}

void xgSaveVisited(const CardGameSave* save, uint8_t rooms[FIELDS]) {
    memset(rooms, 0, FIELDS);
    int field;
    uint32_t time;
    Visits card;
    Visits* v = &current;
    if (save) {
        const uint8_t* block = cardGameSaveBlock(save);
        if (!block) return;
        const uint8_t* p = block + CARD_SAVE_AT(offsetof(GameState, m231A_fieldID));
        field = (p[0] | p[1] << 8) & 0x3fff; /* world map saves have a field >= 0x400 */
        time = save->playTime;
        if (!save->id || save->id != current.id) {
            card = (Visits){.id = save->id};
            v = &card;
        }
    } else {
        if (!xgSaveVarsGame()) return;
        field = xgSaveVarsRoom();
        time = (uint32_t)g_playTimeInVsync;
    }
    readVisits(v);
    for (int i = 1; i < FIELDS; ++i) rooms[i] = v->first[i] && v->first[i] - 1 <= time;
    if (validField(field)) rooms[field] = 1;
}
