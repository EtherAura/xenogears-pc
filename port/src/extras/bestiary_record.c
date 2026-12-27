/* The bestiary's progress per game (bestiary_record.h): the battle code's
 * reports (pcBestiaryNote, include/pc_bestiary.h) into the running game's
 * record, a chosen record for the bestiary to show, and the carry-over. */

#define PC_BESTIARY_DEFINE /* this file defines them: not weak here (include/pc_bestiary.h, system/gameid.h) */
#include "bestiary_record.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "card/card.h"
#include "card/saves.h"
#include "cd/cd.h"
#include "common.h"
#include "main/game_state.h"
#include "pc_bestiary.h"
#include "pc_photo.h"
#include "system/gameid.h"
#include "system/photo.h"
#include "system/settings.h"
#include "system/stateimage.h"

int getCurrentDiscNumber(void); /* src/main/filesystem.c: the loaded directory table's disc (1, 2) */

typedef struct {
    char region;
    unsigned char disc, set, type;
    int flags;
} Key;

typedef struct {
    int loaded;
    Key* keys;
    int count, capacity;
    unsigned id;
    int fresh;  /* a fresh game before its first save: in memory only */
    char* path; /* the record's own (setPath); NULL: nothing on disk */
} Record;

static Record game = {0, NULL, 0, 0, 0, 1, NULL}; /* the battles report into it */
static Record aside; /* the player's, while a match runs with the player's game kept (stateKept) */
static Record view;
static Record* player = &game; /* the player's game's record: &aside during a match */
static Record* active = &game; /* the one shown: player's or &view */

/* The first n bytes of a with b after them, in memory of exactly that size; NULL when there is none. */
static char* join(const char* a, size_t n, const char* b) {
    size_t m = strlen(b) + 1;
    char* out = malloc(n + m);
    if (out == NULL) return NULL;
    memcpy(out, a, n);
    memcpy(out + n, b, m);
    return out;
}

/* bestiary-<id>.txt, or bestiary.txt for id 0, beside settings.ini. The
 * caller frees it. NULL without a settings file or memory: nothing on disk. */
static char* pathOf(unsigned id) {
    const char* settings = settingsPath();
    if (settings == NULL || settings[0] == '\0') return NULL;
    const char* slash = strrchr(settings, '/');
#ifdef _WIN32
    const char* back = strrchr(settings, '\\');
    if (back != NULL && (slash == NULL || back > slash)) slash = back;
#endif
    char name[32] = "bestiary.txt";
    if (id != 0) snprintf(name, sizeof(name), "bestiary-%08x.txt", id);
    return join(settings, slash != NULL ? (size_t)(slash - settings + 1) : 0, name);
}

/* r takes over path and frees the one it had. */
static void setPath(Record* r, char* path) {
    free(r->path);
    r->path = path;
}

static Key* find(Record* r, int region, int disc, int set, int type, int add) {
    for (int i = 0; i < r->count; i++) {
        Key* k = &r->keys[i];
        if (k->region == region && k->disc == disc && k->set == set && k->type == type) return k;
    }
    if (!add) return NULL;
    if (r->count == r->capacity) {
        int capacity = r->capacity ? r->capacity * 2 : 256;
        Key* grown = realloc(r->keys, sizeof(Key) * (size_t)capacity);
        if (grown == NULL) return NULL;
        r->keys = grown;
        r->capacity = capacity;
    }
    Key* k = &r->keys[r->count++];
    k->region = (char)region;
    k->disc = (unsigned char)disc;
    k->set = (unsigned char)set;
    k->type = (unsigned char)type;
    k->flags = 0;
    return k;
}

/* The keys of a record file merged into r. */
static void readInto(Record* r, const char* path) {
    FILE* f = path != NULL ? fopen(path, "r") : NULL;
    if (f == NULL) return;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        char region;
        int disc, set, type, flags;
        if (line[0] == '#' || sscanf(line, " %c %d %d %d %d", &region, &disc, &set, &type, &flags) != 5) continue;
        if ((region != 'U' && region != 'J') || disc < 1 || disc > 2 || set < 0 || set > 255 || type < 0 || type > 127) continue;
        Key* k = find(r, region, disc, set, type, 1);
        if (k) k->flags |= flags & 7;
    }
    fclose(f);
}

unsigned xgBestiaryCarryPending(void) {
    const char* v = settingsGet("bestiary_carry");
    if (v == NULL || v[0] == '\0' || strcmp(v, "none") == 0) return XG_BESTIARY_CARRY_NONE;
    return (unsigned)strtoul(v, NULL, 16);
}

static void load(Record* r) {
    if (r->loaded) return;
    r->loaded = 1;
    r->count = 0;
    if (r->fresh && r->id == 0) {
        /* A fresh game: nothing on disk yet; the carry-over seeds it. */
        unsigned carry = xgBestiaryCarryPending();
        setPath(r, NULL);
        if (carry != XG_BESTIARY_CARRY_NONE) {
            char* path = pathOf(carry);
            readInto(r, path);
            free(path);
        }
        return;
    }
    setPath(r, pathOf(r->id));
    readInto(r, r->path);
}

static void save(Record* r) {
    load(r);
    if (r->path == NULL) return;
    char* temp = join(r->path, strlen(r->path), ".new");
    FILE* f = temp != NULL ? fopen(temp, "w") : NULL;
    if (f == NULL) {
        free(temp);
        return;
    }
    fprintf(f, "# Xenogears bestiary (the extras): enemy types met in battle (1), defeated (2), caught up from a save (4)\n");
    if (r->id != 0) fprintf(f, "# game %08x\n", r->id);
    fprintf(f, "# region disc set type flags\n");
    for (int i = 0; i < r->count; i++) {
        const Key* k = &r->keys[i];
        fprintf(f, "%c %d %d %d %d\n", k->region, k->disc, k->set, k->type, k->flags);
    }
    if (fclose(f) != 0) {
        remove(temp);
        free(temp);
        return;
    }
#ifdef _WIN32
    remove(r->path);
#endif
    rename(temp, r->path);
    free(temp);
}

/* A match's record: empty, without a file, and loaded, so that load() never seeds it from the carry-over. */
static const Record matchStart = {.loaded = 1, .fresh = 1};

/* The match's record dropped with its memory. */
static void emptyMatch(void) {
    free(game.keys);
    free(game.path);
    game = matchStart;
}

/* The player's record moved, with its memory, to a place that owns none. */
static void movePlayer(Record* to) {
    Record* from = player;
    *to = *from;
    *from = matchStart;
    if (active == from) active = to;
    player = to;
}

/* ---- the viewed record ------------------------------------------------- */

int xgBestiaryState(int region, int disc, int set, int type) {
    load(active);
    const Key* k = find(active, region, disc, set, type, 0);
    return k ? k->flags : 0;
}

int xgBestiaryCatchUp(int region, int disc, int set, int type) {
    load(active);
    Key* k = find(active, region, disc, set, type, 1);
    if (k == NULL || k->flags & (XG_BESTIARY_SEEN | XG_BESTIARY_CAUGHT_UP)) return 0;
    k->flags |= XG_BESTIARY_CAUGHT_UP;
    return 1;
}

void xgBestiarySave(void) { save(active); }

int xgBestiaryCount(void) {
    load(active);
    return active->count;
}

void xgBestiaryReset(void) {
    load(active);
    active->count = 0;
    if (active->path != NULL) remove(active->path);
}

/* ---- which record ------------------------------------------------------ */

void xgBestiaryView(unsigned id) {
    load(player);
    if (!player->fresh && id == player->id) {
        active = player;
        return;
    }
    if (active == &view && view.id == id) return;
    view.loaded = 0;
    view.id = id;
    view.fresh = 0;
    active = &view;
}

void xgBestiaryViewGame(void) { active = player; }
int xgBestiaryViewingGame(void) { return active == player; }
unsigned xgBestiaryGameId(void) { return player->id; }
int xgBestiaryGameFresh(void) { return player->fresh; }

/* gameid.c: the running game changed, or was just given its id. */
void pcBestiaryGameChanged(unsigned id, int fresh, int assigned) {
    /* Putting back a photo also reports the id. Keep a fresh game's unsaved record. */
    if (photoActive()) return;
    if (stateKept()) {
        /* A match or its rematch starts: a record of its own, which never gets a file. */
        if (assigned) return;
        if (player == &game) movePlayer(&aside);
        else emptyMatch();
        return;
    }
    if (player == &aside) {
        /* Back from the match. Another game than the one set aside goes on below as any change. */
        emptyMatch();
        movePlayer(&game);
        if (game.id == id && game.fresh == fresh) return;
    }
    if (assigned) {
        /* The record kept so far (in memory for a fresh game; the shared
         * file's keys for a game saved before ids) goes on under the id. */
        load(&game);
        game.id = id;
        game.fresh = 0;
        setPath(&game, pathOf(id));
        save(&game);
        if (fresh && xgBestiaryCarryPending() != XG_BESTIARY_CARRY_NONE) {
            settingsSet("bestiary_carry", "none"); /* consumed */
            settingsSave();
        }
        return;
    }
    if (game.loaded && game.id == id && game.fresh == fresh && !(fresh && id == 0)) return;
    game.loaded = 0;
    game.id = id;
    game.fresh = fresh;
    if (active == &view && !fresh && view.id == id) active = &game;
}

/* ---- carry-over --------------------------------------------------------- */

void xgBestiaryCarry(unsigned id) {
    char text[16];
    settingsDescribe("bestiary_carry", "bestiary_carry: the bestiary record (a game id in hex, 0 the shared one) the next new game starts with; none");
    if (id == XG_BESTIARY_CARRY_NONE) {
        settingsSet("bestiary_carry", "none");
    } else {
        snprintf(text, sizeof(text), "%08x", id);
        settingsSet("bestiary_carry", text);
    }
    settingsSave();
    if (player->fresh && player->id == 0) player->loaded = 0; /* the fresh game's seed changed */
}

/* ---- the battle's reports ---------------------------------------------- */

void pcBestiaryNote(int set, int type, int defeated) {
    if (pcPhotoDrawing()) return;
    int bit = defeated ? XG_BESTIARY_DEFEATED : XG_BESTIARY_SEEN;
    load(&game);
    int disc = getCurrentDiscNumber();
    if (disc < 1 || disc > 2 || set < 0 || set > 255 || type < 0 || type > 127) return;
    Key* k = find(&game, cdDiscIsJapanese() ? 'J' : 'U', disc, set, type, 1);
    if (k == NULL || (k->flags & bit)) return;
    k->flags |= bit | (defeated ? XG_BESTIARY_SEEN : 0);
    save(&game);
}

static int defeatedIn(Record* r, int disc, int set, int type) {
    load(r);
    const Key* k = find(r, cdDiscIsJapanese() ? 'J' : 'U', disc, set, type, 0);
    return k != NULL && (k->flags & XG_BESTIARY_DEFEATED) != 0;
}

int pcBestiaryKnown(int set, int type) {
    int disc = getCurrentDiscNumber();
    if (disc < 1 || disc > 2) return 0;
    /* In a match also what the player knew before it. */
    return defeatedIn(&game, disc, set, type) || (player != &game && defeatedIn(player, disc, set, type));
}

/* ---- the game and its saves -------------------------------------------- */

int xgBestiaryGameProgress(void) {
    /* The bestiary offers it only when the extras opened over the paused
     * game (viewer.h fromGame); on their own there is no game. */
    return gameState.m1930_fieldVarsBackup[0];
}

/* Both regions' saves (the card module's reader, card/saves.h). */
int xgBestiarySaves(XgBestiarySave* out, int max) {
    CardGameSave saves[2 * CARD_BLOCKS];
    int n = cardGameSaves(saves, max < 2 * CARD_BLOCKS ? max : 2 * CARD_BLOCKS, 0);
    for (int i = 0; i < n; i++) {
        XgBestiarySave* s = &out[i];
        s->slot = saves[i].card;
        s->block = saves[i].block;
        s->region = saves[i].region;
        s->progress = saves[i].progress;
        s->disc = saves[i].disc;
        s->id = saves[i].id;
        snprintf(s->title, sizeof(s->title), "%s", saves[i].title);
    }
    return n;
}
