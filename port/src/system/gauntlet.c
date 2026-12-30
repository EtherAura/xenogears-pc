/*
 * Gauntlets: the run's plan and state, its settings and its records
 * (gauntlet.h). The game's side (the battles, the checkpoint, the recovery)
 * is port/src/game/main/gauntlet.c; the menu is port/src/ui/gauntlet.cpp.
 */
#include "system/gauntlet.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "common.h"
#include "main/game_state.h"
#include "pc_gameplay.h"
#include "pc_photo.h"
#include "card/card.h"
#include "card/saves.h"
#include "system/arena.h"
#include "system/gameplay.h"
#include "system/gauntlet_clock.h"
#include "system/hw.h"
#include "system/l10n.h"
#include "system/matchwait.h"
#include "system/savestate.h"
#include "system/stateimage.h"
#include "system/settings.h"
#include "system/env.h"

typedef struct {
    unsigned char table[PC_GAUNTLET_TABLE];
    int config, gear, music;
    unsigned char party[3];
    char key[16];
    char name[160];
    unsigned char storyLevel; /* where the bosses follow the party's level: the one that fits this boss, else 0 */
} Fight;
_Static_assert(sizeof(Fight) == 0x2C0, "the level sits in what was padding: a save state keeps its layout");

typedef struct {
    int state;
    int count, current, retries, skipped, quitting, recovery;
    uint32_t started;
    char name[64];
    Fight fights[PC_GAUNTLET_MAX];
    int lastResult;
    int autostarted; /* reserved in the state layout, always zero */
} GauntletRun;

static GauntletRun R = {.lastResult = -1};

/* The launch survives a soft reset and the restoration of the original R. */
enum { LAUNCH_IDLE, LAUNCH_PENDING, LAUNCH_PLAYING, LAUNCH_RETURNING };
enum { SUPPLY_KINDS = 8 }; /* xgHeroSupplyKind */
static struct {
    int phase;
    enum { TIME_NONE, TIME_CLEAR, TIME_BEST } notice;
    uint32_t clearVblanks;
    GauntletRun run;
    unsigned char save[CARD_BLOCK];
    int fromRecord, story;
    XgPartyRecord party;
    XgHeroLoadout heroes; /* what the run's ready-made heroes are made of; all 0 with a save or a record */
    unsigned char level[PC_GAUNTLET_MAX]; /* their level at each fight where it fits the boss; 0: the party stays */
    uint8_t left[SUPPLY_KINDS]; /* UINT8_MAX before a kind first becomes available */
} launch;

static const char* const presetNames[PC_GAUNTLET_PRESETS] = {"story", "character", "gear", "custom"};
static const char* const presetLabels[PC_GAUNTLET_PRESETS] = {"Every boss, story order", "Character bosses",
                                                             "Gear bosses", "Custom"};
static const char* const recoveryNames[PC_GAUNTLET_RECOVERIES] = {"full", "none", "25", "50", "revive"};
static const char* const recoveryLabels[PC_GAUNTLET_RECOVERIES] = {"Full", "None", "25%", "50%", "Revive only"};

void pcGauntletKey(const PcGauntletBoss* b, char* out, int size) {
    snprintf(out, (size_t)size, "%d-%03d-%d", b->disc, b->field, b->config);
}

int pcGauntletPresetOf(const char* name) {
    for (int i = 0; name != NULL && i < PC_GAUNTLET_PRESETS; i++) {
        if (strcmp(name, presetNames[i]) == 0) return i;
    }
    return -1;
}

const char* pcGauntletPresetName(int preset) {
    return preset >= 0 && preset < PC_GAUNTLET_PRESETS ? presetNames[preset] : "";
}

const char* pcGauntletPresetLabel(int preset) {
    return preset >= 0 && preset < PC_GAUNTLET_PRESETS ? presetLabels[preset] : "";
}

const char* pcGauntletRecoveryName(int recovery) {
    return recovery >= 0 && recovery < PC_GAUNTLET_RECOVERIES ? recoveryNames[recovery] : "";
}

const char* pcGauntletRecoveryLabel(int recovery) {
    return recovery >= 0 && recovery < PC_GAUNTLET_RECOVERIES ? recoveryLabels[recovery] : "";
}

int pcGauntletPreset(void) {
    int p = pcGauntletPresetOf(settingsGet("gauntlet_preset"));
    return p < 0 ? PC_GAUNTLET_STORY : p;
}

void pcGauntletSetPreset(int preset) {
    settingsDescribe("gauntlet_preset", "Gauntlet: story (every boss), character, gear or custom");
    settingsSet("gauntlet_preset", pcGauntletPresetName(preset < 0 || preset >= PC_GAUNTLET_PRESETS ? 0 : preset));
}

int pcGauntletRecoverySetting(void) {
    const char* v = settingsGet("gauntlet_recovery");
    for (int i = 0; v != NULL && i < PC_GAUNTLET_RECOVERIES; i++) {
        if (strcmp(v, recoveryNames[i]) == 0) return i;
    }
    return PC_GAUNTLET_FULL;
}

void pcGauntletSetRecovery(int recovery) {
    settingsDescribe("gauntlet_recovery", "Gauntlet recovery between fights: full, none, 25, 50 or revive");
    settingsSet("gauntlet_recovery",
                pcGauntletRecoveryName(recovery < 0 || recovery >= PC_GAUNTLET_RECOVERIES ? 0 : recovery));
}

int pcGauntletBossesFollow(void) {
    const char* v = settingsGet("gauntlet_bosses");
    return v != NULL && strcmp(v, "level") == 0;
}

void pcGauntletSetBossesFollow(int on) {
    settingsDescribe("gauntlet_bosses", "Boss gauntlet: story = the bosses as in the story, level = as hard for the party's "
                                        "level as they were for the story's party");
    settingsSet("gauntlet_bosses", on ? "level" : "story");
    settingsSave();
}

/* The boss whose key is the text at s (up to a separator); -1 none. */
static int bossOfKey(const PcGauntletBoss* bosses, int count, const char* s) {
    int disc, field, config;
    if (sscanf(s, "%d-%d-%d", &disc, &field, &config) != 3) return -1;
    for (int i = 0; i < count; i++) {
        if (bosses[i].disc == disc && bosses[i].field == field && bosses[i].config == config) return i;
    }
    return -1;
}

int pcGauntletSelect(int preset, const PcGauntletBoss* bosses, int count, int* out, int max) {
    int n = 0;
    if (preset == PC_GAUNTLET_CUSTOM) {
        const char* list = settingsGet("gauntlet_custom");
        while (list != NULL && *list && n < max) {
            int b = bossOfKey(bosses, count, list);
            if (b >= 0) out[n++] = b;
            const char* comma = strchr(list, ',');
            list = comma != NULL ? comma + 1 : NULL;
        }
        return n;
    }
    for (int i = 0; i < count && n < max; i++) {
        if (preset == PC_GAUNTLET_CHARACTER && bosses[i].gear) continue;
        if (preset == PC_GAUNTLET_GEAR && !bosses[i].gear) continue;
        out[n++] = i;
    }
    return n;
}

int pcGauntletUpTo(const PcGauntletBoss* bosses, int count, int story, int* picks, int max) {
    int n = 0;
    if (max > PC_GAUNTLET_MAX) max = PC_GAUNTLET_MAX;
    for (int i = 0; i < count && n < max; i++) {
        if (bosses[i].story >= 0 && bosses[i].story <= story) picks[n++] = i;
    }
    return n;
}

void pcGauntletHeroName(const XgHeroLoadout* loadout, char* out, int size) {
    const char* items = loadout->items == XG_HERO_ITEMS_NONE ? "none" :
                        loadout->items == XG_HERO_ITEMS_PLENTY ? "plenty" : "few";
    const char* shops = loadout->shops == XG_HERO_STRONGER ? "-strong" : loadout->shops == XG_HERO_BEST ? "-best" : "";
    int changed = 0;
    for (int k = 0; k < XG_PARTY_MEMBERS; k++) {
        changed |= loadout->levels[k] != 0;
        for (int i = 0; i < XG_HERO_PLACES; i++) changed |= loadout->hand[k].place[i] != XG_HERO_FITTING;
    }
    char level[16] = "boss";
    if (loadout->levelFrom != XG_HERO_LEVEL_BOSS) snprintf(level, sizeof level, "%d", loadout->party.level);
    snprintf(out, (size_t)size, "heroes-%s-%s%s%s", level, items, shops, changed ? "-changed" : "");
}

void pcGauntletSetCustom(const PcGauntletBoss* bosses, const int* list, int count) {
    size_t cap = (size_t)count * 16 + 1, len = 0;
    char* s = calloc(cap, 1);
    if (s == NULL) return;
    for (int i = 0; i < count; i++) {
        char key[16];
        pcGauntletKey(&bosses[list[i]], key, sizeof key);
        len += (size_t)snprintf(s + len, cap - len, "%s%s", i ? "," : "", key);
    }
    settingsDescribe("gauntlet_custom", "Gauntlet: the custom list of bosses (disc-field-config, in order)");
    settingsSet("gauntlet_custom", s);
    free(s);
}

/* The entry for key in gauntlet_parties: its text after '=', or NULL. */
static const char* partyEntry(const char* all, const char* key) {
    size_t k = strlen(key);
    for (const char* p = all; p != NULL && *p;) {
        if (strncmp(p, key, k) == 0 && p[k] == '=') return p + k + 1;
        p = strchr(p, ';');
        if (p != NULL) p++;
    }
    return NULL;
}

int pcGauntletPartyFor(const PcGauntletBoss* b, unsigned char party[3]) {
    char key[16];
    pcGauntletKey(b, key, sizeof key);
    const char* e = partyEntry(settingsGet("gauntlet_parties"), key);
    party[0] = party[1] = party[2] = 0xFF;
    if (e == NULL) return 0;
    for (int i = 0; i < 3 && *e && *e != ';'; i++) {
        if (*e >= '0' && *e <= '9') party[i] = (unsigned char)strtol(e, (char**)&e, 10);
        else e++; /* x: none */
        if (*e == '.') e++;
    }
    return 1;
}

void pcGauntletSetPartyFor(const PcGauntletBoss* b, const unsigned char party[3]) {
    char key[16], entry[40];
    pcGauntletKey(b, key, sizeof key);
    int n = snprintf(entry, sizeof entry, "%s=", key);
    for (int i = 0; i < 3; i++) {
        if (party[i] == 0xFF) n += snprintf(entry + n, sizeof entry - (size_t)n, "%sx", i ? "." : "");
        else n += snprintf(entry + n, sizeof entry - (size_t)n, "%s%d", i ? "." : "", party[i]);
    }
    const char* all = settingsGet("gauntlet_parties");
    size_t cap = (all ? strlen(all) : 0) + sizeof entry + 2, len = 0;
    char* s = calloc(cap, 1);
    if (s == NULL) return;
    size_t k = strlen(key);
    for (const char* p = all; p != NULL && *p;) { /* the others, then this one */
        const char* end = strchr(p, ';');
        size_t l = end ? (size_t)(end - p) : strlen(p);
        if (!(l > k && strncmp(p, key, k) == 0 && p[k] == '=') && l > 0) {
            len += (size_t)snprintf(s + len, cap - len, "%.*s;", (int)l, p);
        }
        p = end ? end + 1 : NULL;
    }
    snprintf(s + len, cap - len, "%s", entry);
    settingsDescribe("gauntlet_parties", "Gauntlet: the party picked for each boss (disc-field-config=a.b.c)");
    settingsSet("gauntlet_parties", s);
    free(s);
}

static int eligibleParty(const PcGauntletBoss* b, const PcGauntletRoster* roster, const unsigned char want[3],
                         unsigned char out[3]) {
    int n = 0;
    out[0] = out[1] = out[2] = 0xFF;
    for (int i = 0; i < 3; i++) {
        int at = -1;
        for (int k = 0; k < roster->count; k++) {
            if (roster->ids[k] == want[i]) at = k;
        }
        if (at < 0 || (b->gear && !roster->hasGear[at])) continue;
        int twice = 0;
        for (int k = 0; k < n; k++) twice |= out[k] == want[i];
        if (!twice) out[n++] = want[i];
    }
    return n;
}

int pcGauntletFightParty(const PcGauntletBoss* b, const PcGauntletRoster* roster, unsigned char out[3]) {
    unsigned char want[3];
    if (!pcGauntletPartyFor(b, want)) memcpy(want, roster->party, sizeof want);
    return eligibleParty(b, roster, want, out);
}

/* system/netplay.c (weak: tests link this file without it). */
int netplayRefuses(const char* what) __attribute__((weak)); /* system/netplay.c: not in an online session */

/* follows: the bosses follow the party's level. One with no known place in the story stays as it is. */
static void copyFight(Fight* f, const PcGauntletBoss* b, const unsigned char party[3], int follows) {
    f->storyLevel = (unsigned char)(follows && b->story >= 0 ? pcGauntletBossFits(b) : 0);
    memcpy(f->party, party, sizeof f->party);
    memcpy(f->table, b->table, sizeof f->table);
    f->config = b->config;
    f->gear = b->gear;
    f->music = b->music;
    pcGauntletKey(b, f->key, sizeof f->key);
    snprintf(f->name, sizeof f->name, "%s", b->name);
}

static const char followsMark[] = "level-"; /* before the name of a run whose bosses follow the party's level */

const char* pcGauntletPlainName(const char* name, int* follows) {
    *follows = strncmp(name, followsMark, sizeof followsMark - 1) == 0;
    return *follows ? name + sizeof followsMark - 1 : name;
}

static int prepareRun(GauntletRun* run, const char* name, int follows) {
    if (run->count == 0) return 0;
    snprintf(run->name, sizeof run->name, "%s%s", follows ? followsMark : "", name);
    run->current = run->retries = run->quitting = 0;
    run->recovery = pcGauntletRecoverySetting();
    run->state = PC_GAUNTLET_WAITING;
    return run->count;
}

/* Only the headless start takes the per-boss parties in the settings. */
static int planRun(GauntletRun* run, const char* name, const PcGauntletBoss* bosses, const int* picks, int count,
                   const PcGauntletRoster* roster, const unsigned char* fixedParty) {
    int follows = pcGauntletBossesFollow();
    run->count = run->skipped = 0;
    for (int i = 0; i < count && run->count < PC_GAUNTLET_MAX; i++) {
        const PcGauntletBoss* b = &bosses[picks[i]];
        unsigned char party[3];
        int members = fixedParty ? eligibleParty(b, roster, fixedParty, party) : pcGauntletFightParty(b, roster, party);
        if (members == 0) {
            run->skipped++;
            continue;
        }
        copyFight(&run->fights[run->count++], b, party, follows);
    }
    return prepareRun(run, name, follows);
}

/* ---- heroes whose level fits the boss ---- */

int pcGauntletBossFits(const PcGauntletBoss* b) {
    return xgHeroStoryLevel(b->match > 0 ? b->match : b->story);
}

/* The heroes at `level`; one with a level of their own keeps it. What was chosen by hand and does not go with a level
 * falls back to what fits there. codes: the character codes, NULL where they could not be read. */
static int heroesAt(const XgHeroLoadout* loadout, int level, const uint8_t* codes, XgPartyRecord* out) {
    const XgHeroTables* tables = xgHeroGameTables();
    XgHeroLoadout ask = *loadout;
    XgPartyWhy why;
    ask.party.level = level;
    for (int k = 0; k < XG_PARTY_MEMBERS; k++) {
        if (ask.party.members[k] == XG_PARTY_NONE) continue;
        xgHeroRefit(tables, ask.party.members[k], xgHeroShopLevel(xgHeroLevelOf(&ask, k), ask.shops), &ask.hand[k]);
    }
    if (xgHeroMakeLoadout(out, tables, &ask, codes, &why) == XG_PARTY_OK) return 1;
    fprintf(stderr, "gauntlet: no heroes at level %d: %s\n", level, why.text);
    return 0;
}

static void recordRoster(const XgPartyRecord* party, PcGauntletRoster* out) {
    memset(out, 0, sizeof *out);
    out->count = party->m3_count;
    for (int k = 0; k < out->count; k++) {
        out->ids[k] = party->m4_members[k];
        out->hasGear[k] = party->m10_characters[k][offsetof(GameStateCharacter, mA0_gearNum)] < 20;
    }
}

/* Makes every fight's party once, so that a party that cannot be refuses the start and not a fight later on. The first
 * one begins the run. */
static int planHeroes(const char* name, const PcGauntletBoss* bosses, const int* picks, int count,
                      const XgHeroLoadout* loadout) {
    uint8_t codes[XG_PARTY_CODE_TABLE];
    int haveCodes = xgPartyGameCodes(codes);
    GauntletRun* run = &launch.run;
    run->count = run->skipped = 0;
    for (int i = 0; i < count && run->count < PC_GAUNTLET_MAX; i++) {
        const PcGauntletBoss* b = &bosses[picks[i]];
        int level = pcGauntletBossFits(b);
        XgPartyRecord party;
        PcGauntletRoster roster;
        unsigned char members[3];
        if (!heroesAt(loadout, level, haveCodes ? codes : NULL, &party)) return 0;
        recordRoster(&party, &roster);
        if (eligibleParty(b, &roster, party.m4_members, members) == 0) {
            run->skipped++;
            continue;
        }
        if (run->count == 0) launch.party = party;
        launch.level[run->count] = (unsigned char)level;
        copyFight(&run->fights[run->count++], b, members, 0);
    }
    return prepareRun(run, name, 0);
}

/* A gun keeps its loaded rounds even when the party's level changes which ammunition fits.
 * The two tables start at item 50 for a pilot and item 2 for a Gear (main/game_state.h). */
static void keepRounds(XgPartyRecord* party, const uint8_t* before, const uint8_t* loaded, int first) {
    for (int gun = 0; gun <= 3; gun += 3) {
        unsigned old = before[gun] - first, next = loaded[gun] - first;
        if (old < XG_PARTY_AMMO_TABLE && next < XG_PARTY_AMMO_TABLE) {
            party->m358_ammoTable[next] = gameState.m22B8_ammoCounts[old];
        }
    }
}

/* A drop in level can put a kind out of reach for several fights. Remember its last count,
 * including zero (carryItems keeps the id). Only a kind new to this run comes in full. */
static void keepUsed(XgPartyRecord* party) {
    enum { BILLY = 4 };
    const GameState* g = &gameState;
    for (size_t j = 0; j < sizeof g->m2026_inventory0Ids; j++) {
        unsigned kind = xgHeroSupplyKind(g->m2026_inventory0Ids[j]);
        if (kind < SUPPLY_KINDS) launch.left[kind] = g->m1F90_inventory0Counts[j];
    }
    for (int i = 0; i < XG_PARTY_ITEMS && party->m298_itemIds[i] != 0; i++) {
        unsigned kind = xgHeroSupplyKind(party->m298_itemIds[i]);
        if (kind < SUPPLY_KINDS && launch.left[kind] != UINT8_MAX) party->m2C8_itemCounts[i] = launch.left[kind];
    }
    for (int k = 0; k < party->m3_count; k++) {
        if (party->m4_members[k] != BILLY) continue;
        const unsigned char* before = g->m26C_party[BILLY].m6F_equipment;
        const unsigned char* loaded = party->m10_characters[k] + offsetof(GameStateCharacter, m6F_equipment);
        keepRounds(party, before, loaded, 50);
        int oldGear = g->m26C_party[BILLY].mA0_gearNum;
        if (oldGear < 20 && party->m10_characters[k][offsetof(GameStateCharacter, mA0_gearNum)] < 20) {
            keepRounds(party, g->m978_gears[oldGear].m4_slotItem,
                       party->m3B8_gearEquip[k] + offsetof(GameStateGear, m4_slotItem), 2);
        }
        /* His spare boxes follow the gun at every level. */
        for (int i = 0; i < XG_PARTY_ITEMS && party->m2F8_ammoIds[i] != 0; i++) {
            int gun = party->m2F8_ammoIds[i] == loaded[0] ? 0 : 3;
            for (size_t j = 0; j < sizeof g->m1D9C_inventory1Ids; j++) {
                if (g->m1D9C_inventory1Ids[j] == 0 || g->m1D9C_inventory1Ids[j] != before[gun]) continue;
                party->m328_ammoCounts[i] = g->m1D38_inventory1Counts[j];
            }
        }
    }
}

int pcGauntletBegin(const char* name, const PcGauntletBoss* bosses, const int* picks, int count,
                    const PcGauntletRoster* roster) {
    if (netplayRefuses != NULL && netplayRefuses("a gauntlet")) return 0;
    if (launch.phase != LAUNCH_IDLE || R.state != PC_GAUNTLET_IDLE) return 0;
    if (!planRun(&R, name, bosses, picks, count, roster, NULL)) return 0;
    fprintf(stderr, "gauntlet: %s, %d fights (%d skipped), recovery %s; waiting for the field or the world map\n",
            R.name, R.count, R.skipped, recoveryNames[R.recovery]);
    return R.count;
}

void pcGauntletCancel(void) {
    if (R.state == PC_GAUNTLET_WAITING) {
        R.state = PC_GAUNTLET_IDLE;
    } else if (R.state == PC_GAUNTLET_RUNNING) {
        R.quitting = 1;
    }
}

int pcGauntletStatus(int* current, int* count, int* retries, int* skipped, int* quitting) {
    if (current) *current = R.current;
    if (count) *count = R.count;
    if (retries) *retries = R.retries;
    if (skipped) *skipped = R.skipped;
    if (quitting) *quitting = R.quitting;
    return R.state;
}

const char* pcGauntletName(void) {
    return R.name;
}

const char* pcGauntletFightName(int index) {
    return index >= 0 && index < R.count ? R.fights[index].name : "";
}

int pcGauntletLastResult(void) {
    return R.lastResult;
}

/* ---- the game's side ---- */

static void logFight(void) {
    int level = pcGauntletFightLevel(R.current), met = R.fights[R.current].storyLevel;
    if (pcPhotoDrawing()) return;
    fprintf(stderr, "gauntlet: fight %d of %d: %s", R.current + 1, R.count, R.fights[R.current].name);
    if (level) fprintf(stderr, ", heroes at level %d", level);
    if (met) fprintf(stderr, ", met at level %d", met);
    fputc('\n', stderr);
}

int pcGauntletState(void) {
    if (launch.phase == LAUNCH_IDLE && R.state == PC_GAUNTLET_IDLE) {
        pcGauntletPoll(); /* XG_GAUNTLET_AUTOSTART */
    }
    return R.state;
}

int pcGauntletTakeStart(void) {
    if (R.state != PC_GAUNTLET_WAITING) return 0;
    R.state = PC_GAUNTLET_RUNNING;
    R.started = hwVSyncCount();
    logFight();
    return 1;
}

int pcGauntletFight(int index, unsigned char* table, unsigned char* party, int* gear) {
    if (R.state == PC_GAUNTLET_IDLE || index < 0 || index >= R.count) return -1;
    if (table) memcpy(table, R.fights[index].table, PC_GAUNTLET_TABLE);
    if (party) memcpy(party, R.fights[index].party, 3);
    if (gear) *gear = R.fights[index].gear;
    return R.fights[index].config;
}

int pcGauntletFightMusic(int index) {
    return R.state != PC_GAUNTLET_IDLE && index >= 0 && index < R.count ? R.fights[index].music : -1;
}

void pcGauntletAlone(unsigned char config[0x20]) {
    /* The story's Rankar has 99999 HP and three scene actors, including
     * Elly. Use the same set's 800-HP combat record for the standalone fight. */
    if (config[0] == 11 && (config[1] & 0x20) && config[3] == 4 && config[8] == 0x80) {
        config[8] = 0x84;
        memset(config + 9, 0xFF, 3);
    }
    /* Use the selected party's own Gear flags and omit the story event. */
    config[1] &= ~(0x10 | 0x20);
}

int pcGauntletCurrent(void) {
    return R.current;
}

void pcGauntletNext(void) {
    R.current++;
    if (R.current < R.count) logFight();
}

int pcGauntletFightLevel(int index) {
    return launch.phase == LAUNCH_PLAYING && index >= 0 && index < R.count ? launch.level[index] : 0;
}

int pcGauntletBossLevel(unsigned char party[3], int* gear, const XgHeroLoadout** heroes) {
    if (R.state != PC_GAUNTLET_RUNNING || pcGauntletFight(R.current, NULL, party, gear) < 0) return 0;
    *heroes = launch.phase == LAUNCH_PLAYING && launch.heroes.party.level > 0 ? &launch.heroes : NULL;
    return R.fights[R.current].storyLevel;
}

int pcGauntletFitParty(int fight) {
    uint8_t codes[XG_PARTY_CODE_TABLE];
    XgPartyRecord party;
    int level = pcGauntletFightLevel(fight);
    if (level == 0 || !heroesAt(&launch.heroes, level, xgPartyGameCodes(codes) ? codes : NULL, &party)) return 0;
    keepUsed(&party);
    pcArenaPartyFromRecord(&party, 1);
    return 1;
}

void pcGauntletRetried(void) {
    R.retries++;
    if (!pcPhotoDrawing()) fprintf(stderr, "gauntlet: retry %d (fight %d)\n", R.retries, R.current + 1);
}

int pcGauntletRecovery(void) {
    return R.recovery;
}

int pcGauntletQuitting(void) {
    return R.quitting;
}

/* ---- records ---- */

/* Run names and boss keys go straight into JSON strings. */
static int recordTextByte(unsigned char c) {
    return c >= 0x20 && c < 0x7F && c != '"' && c != '\\';
}

const char* pcGauntletRecordsPath(void) {
    static char path[4096];
    const char* env = envText("XG_GAUNTLET_RECORDS");
    if (env != NULL) return env;
    const char* settings = settingsPath();
    if (settings == NULL) return NULL;
    snprintf(path, sizeof path, "%s", settings);
    char* slash = strrchr(path, '/');
#ifdef _WIN32
    char* back = strrchr(path, '\\');
    if (back != NULL && (slash == NULL || back > slash)) slash = back;
#endif
    if (slash == NULL) return "gauntlets.json";
    snprintf(slash + 1, sizeof path - (size_t)(slash + 1 - path), "gauntlets.json");
    return path;
}

static char* readAll(const char* path) {
    FILE* f = fopen(path, "rb");
    if (f == NULL) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char* s = n >= 0 ? malloc((size_t)n + 1) : NULL;
    if (s != NULL) {
        size_t got = fread(s, 1, (size_t)n, f);
        s[got] = '\0';
    }
    fclose(f);
    return s;
}

static const char* difficulty(void) {
    if (pcGameplayHardMode()) return "hard";
    for (int i = 0; i < GAMEPLAY_ENEMY_STAT_COUNT; i++) {
        if (pcGameplayEnemyMultiplier(i) != 100) return "custom";
    }
    return "normal";
}

/* Auto (xg-9rjj.3): the COM fights with the party (include/pc_arena.h pcComSide). */
int pcGauntletAutoSetting(void) {
    settingsDescribe("gauntlet_auto", "Boss gauntlet: the COM fights with the party (0/1)");
    return settingsBool("gauntlet_auto", 0);
}

void pcGauntletSetAuto(int on) {
    settingsSetInt("gauntlet_auto", on != 0);
    settingsSave();
}

int pcGauntletTimerSetting(void) {
    settingsDescribe("gauntlet_timer", "Boss gauntlet: show the elapsed time and best time (0/1)");
    return settingsBool("gauntlet_timer", 0);
}

void pcGauntletSetTimer(int on) {
    settingsSetInt("gauntlet_timer", on != 0);
    settingsSave();
}

/* Only the player's own clears, made without cheats. A clear with skips still
 * goes in the history, but never counts towards a best time. */
static int canRecord(void) {
    if (pcGauntletAutoSetting()) return 0;
    for (int i = 0; i < PC_CHEAT_COUNT; i++) {
        if (pcGameplayCheatSetting(i)) return 0;
    }
    return 1;
}

/* The clock keeps one group, even when it has no time yet. Like the file,
 * this stays with the host across a rewind or a state load. */
static PcGauntletRecord clockBest;

static void writeRecord(uint32_t vblanks) {
    const char* path = pcGauntletRecordsPath();
    if (path == NULL || !canRecord()) return;
    char when[24];
    time_t t = time(NULL);
    struct tm* tm = localtime(&t);
    if (tm == NULL || strftime(when, sizeof when, "%Y-%m-%d %H:%M", tm) == 0) snprintf(when, sizeof when, "?");
    size_t cap = 512 + (size_t)R.count * 32, len = 0;
    char* rec = malloc(cap);
    if (rec == NULL) return;
    int wrote = snprintf(rec + len, cap - len,
                         "{\"gauntlet\":\"%s\",\"fights\":%d,\"skipped\":%d,\"retries\":%d,\"vblanks\":%u,"
                         "\"seconds\":%.1f,\"recovery\":\"%s\",\"difficulty\":\"%s\",\"when\":\"%s\",\"bosses\":[",
                         R.name, R.count, R.skipped, R.retries, vblanks, vblanks / 59.94, recoveryNames[R.recovery],
                         difficulty(), when);
    len += wrote > 0 && (size_t)wrote < cap - len ? (size_t)wrote : cap - len - 1;
    for (int i = 0; i < R.count && len + 1 < cap; i++) {
        wrote = snprintf(rec + len, cap - len, "%s\"%s\"", i ? "," : "", R.fights[i].key);
        len += wrote > 0 && (size_t)wrote < cap - len ? (size_t)wrote : cap - len - 1;
    }
    if (len + 1 < cap) {
        wrote = snprintf(rec + len, cap - len, "],\"parties\":[");
        len += wrote > 0 && (size_t)wrote < cap - len ? (size_t)wrote : cap - len - 1;
    }
    for (int i = 0; i < R.count && len + 1 < cap; i++) {
        const unsigned char* p = R.fights[i].party;
        wrote = snprintf(rec + len, cap - len, "%s[", i ? "," : "");
        len += wrote > 0 && (size_t)wrote < cap - len ? (size_t)wrote : cap - len - 1;
        for (int k = 0; k < 3 && p[k] != 0xFF && len + 1 < cap; k++) {
            wrote = snprintf(rec + len, cap - len, "%s%d", k ? "," : "", p[k]);
            len += wrote > 0 && (size_t)wrote < cap - len ? (size_t)wrote : cap - len - 1;
        }
        if (len + 1 < cap) {
            wrote = snprintf(rec + len, cap - len, "]");
            len += wrote > 0 && (size_t)wrote < cap - len ? (size_t)wrote : cap - len - 1;
        }
    }
    if (len + 1 < cap) snprintf(rec + len, cap - len, "]}");
    char* old = readAll(path);
    char* end = old != NULL ? strrchr(old, ']') : NULL;
    char temp[4200];
    snprintf(temp, sizeof temp, "%s.tmp", path);
    FILE* f = fopen(temp, "wb");
    if (f != NULL) {
        int first = old == NULL || end == NULL || strchr(old, '{') == NULL;
        if (first) {
            fprintf(f, "[\n%s\n]\n", rec);
        } else {
            while (end > old && (end[-1] == '\n' || end[-1] == ' ')) end--;
            fprintf(f, "%.*s,\n%s\n]\n", (int)(end - old), old, rec);
        }
        int ok = fclose(f) == 0;
        if (ok) {
            remove(path); /* Windows' rename does not replace */
            ok = rename(temp, path) == 0;
            if (ok) clockBest.fights = 0; /* every run has at least one fight */
        }
        fprintf(stderr, "gauntlet: record %s %s\n", ok ? "written to" : "not written to", path);
    }
    free(old);
    free(rec);
}

static void field(const char* rec, const char* key, char* out, size_t size) {
    char pat[32];
    snprintf(pat, sizeof pat, "\"%s\":", key);
    const char* p = strstr(rec, pat);
    out[0] = '\0';
    if (p == NULL) return;
    p += strlen(pat);
    if (*p == '"') {
        p++;
        size_t n = 0;
        while (*p && *p != '"' && n + 1 < size) out[n++] = *p++;
        out[n] = '\0';
    } else {
        size_t n = 0;
        while (*p && (*p == '-' || (*p >= '0' && *p <= '9')) && n + 1 < size) out[n++] = *p++;
        out[n] = '\0';
    }
}

/* One line of the records file: 0 when it holds no record (no '{'). */
static int parseRecord(const char* line, PcGauntletRecord* r) {
    char num[24];
    if (strchr(line, '{') == NULL) return 0;
    memset(r, 0, sizeof *r);
    field(line, "gauntlet", r->gauntlet, sizeof r->gauntlet);
    field(line, "fights", num, sizeof num), r->fights = atoi(num);
    field(line, "skipped", num, sizeof num), r->skipped = atoi(num);
    field(line, "retries", num, sizeof num), r->retries = atoi(num);
    field(line, "vblanks", num, sizeof num), r->vblanks = (unsigned)strtoul(num, NULL, 10);
    field(line, "recovery", r->recovery, sizeof r->recovery);
    field(line, "difficulty", r->difficulty, sizeof r->difficulty);
    field(line, "when", r->when, sizeof r->when);
    return 1;
}

int pcGauntletRecords(PcGauntletRecord* out, int max) {
    const char* path = pcGauntletRecordsPath();
    char* s = path ? readAll(path) : NULL;
    int n = 0;
    for (char* line = s; line != NULL && *line;) {
        char* next = strchr(line, '\n');
        if (next) *next++ = '\0';
        PcGauntletRecord r;
        if (parseRecord(line, &r)) {
            if (n < max) {
                memmove(out + 1, out, sizeof *out * (size_t)n); /* the newest first */
                out[0] = r;
                n++;
            } else if (max > 0) {
                memmove(out + 1, out, sizeof *out * (size_t)(max - 1));
                out[0] = r;
            }
        }
        line = next;
    }
    free(s);
    return n;
}

static int sameGroup(const PcGauntletRecord* a, const PcGauntletRecord* b) {
    return strcmp(a->gauntlet, b->gauntlet) == 0 && strcmp(a->recovery, b->recovery) == 0 &&
           strcmp(a->difficulty, b->difficulty) == 0 && a->fights == b->fights;
}

/* The first name found in the menu wins. Two unknown names compare by their bytes. */
static int nameOrder(const char* a, const char* b, const char* const* names, int count) {
    int bytes = strcmp(a, b);
    if (bytes == 0) return 0;
    for (int i = 0; i < count; i++) {
        if (strcmp(a, names[i]) == 0) return -1;
        if (strcmp(b, names[i]) == 0) return 1;
    }
    return bytes;
}

/* Menu order by gauntlet ("saved-story" before the presets; a run whose bosses follow the party's level after the same
 * run without), recovery and difficulty, then fewest fights. All four group keys must agree for a tie, even when a name
 * is unknown. */
static int bestOrder(const void* pa, const void* pb) {
    static const char* const difficultyNames[] = {"normal", "hard", "custom"};
    const PcGauntletRecord *a = pa, *b = pb;
    int followsA, followsB;
    const char* nameA = pcGauntletPlainName(a->gauntlet, &followsA);
    const char* nameB = pcGauntletPlainName(b->gauntlet, &followsB);
    int savedA = strcmp(nameA, "saved-story") == 0;
    int savedB = strcmp(nameB, "saved-story") == 0;
    if (savedA != savedB) return savedA ? -1 : 1;
    int c = nameOrder(nameA, nameB, presetNames, PC_GAUNTLET_PRESETS);
    if (c == 0) c = followsA - followsB;
    if (c == 0) c = nameOrder(a->recovery, b->recovery, recoveryNames, PC_GAUNTLET_RECOVERIES);
    if (c == 0) {
        c = nameOrder(a->difficulty, b->difficulty, difficultyNames, sizeof difficultyNames / sizeof *difficultyNames);
    }
    if (c == 0) c = (a->fights > b->fights) - (a->fights < b->fights);
    return c;
}

/* All groups for the records list, or just the clock's group. */
static int readBestTimes(PcGauntletRecord* out, int max, const PcGauntletRecord* group) {
    const char* path = pcGauntletRecordsPath();
    char* s = path ? readAll(path) : NULL;
    PcGauntletRecord* best = NULL;
    int n = 0, cap = 0;
    for (char* line = s; line != NULL && *line;) {
        char* next = strchr(line, '\n');
        if (next) *next++ = '\0';
        PcGauntletRecord r;
        /* a time counts with every fight fought; a line without a gauntlet, fights or time is no time */
        if (parseRecord(line, &r) && r.skipped == 0 && r.gauntlet[0] != '\0' && r.fights > 0 && r.vblanks > 0 &&
            (group == NULL || sameGroup(group, &r))) {
            int i = 0;
            while (i < n && !sameGroup(&best[i], &r)) i++;
            if (i < n) {
                if (r.vblanks < best[i].vblanks) best[i] = r; /* a tie keeps the earlier run */
            } else {
                if (n == cap) {
                    int grown = cap ? cap * 2 : 16;
                    PcGauntletRecord* more = realloc(best, sizeof *best * (size_t)grown);
                    if (more == NULL) break;
                    best = more, cap = grown;
                }
                best[n++] = r;
            }
        }
        line = next;
    }
    free(s);
    if (n > 0) qsort(best, (size_t)n, sizeof *best, bestOrder);
    int count = out != NULL && max > 0 ? (n < max ? n : max) : 0;
    if (count > 0) memcpy(out, best, sizeof *out * (size_t)count);
    free(best);
    return count;
}

int pcGauntletBestTimes(PcGauntletRecord* out, int max) {
    return readBestTimes(out, max, NULL);
}

static unsigned bestForRun(void) {
    PcGauntletRecord group = {.fights = R.count};
    snprintf(group.gauntlet, sizeof group.gauntlet, "%s", R.name);
    snprintf(group.recovery, sizeof group.recovery, "%s", recoveryNames[R.recovery]);
    snprintf(group.difficulty, sizeof group.difficulty, "%s", difficulty());
    if (!sameGroup(&clockBest, &group) && !readBestTimes(&clockBest, 1, &group)) clockBest = group;
    return clockBest.vblanks;
}

int pcGauntletClock(unsigned* vblanks, unsigned* best) {
    /* Presentation only observes the run. pcGauntletState can start one. */
    if (pcGauntletStatus(NULL, NULL, NULL, NULL, NULL) != PC_GAUNTLET_RUNNING || !pcGauntletTimerSetting()) return 0;
    if (vblanks) *vblanks = hwVSyncCount() - R.started;
    if (best) *best = R.skipped == 0 && canRecord() ? bestForRun() : 0;
    return 1;
}

/* gpu/present.c (weak for tests without a window). */
void presentNotice(const char* fmt, ...) __attribute__((weak, format(printf, 1, 2)));

static void postClearTime(void) {
    if (launch.notice != TIME_NONE && presentNotice) {
        char time[32];
        presentNotice(launch.notice == TIME_BEST ? N_("New best time: %s") : N_("Cleared in %s"),
                      gauntletTimeText(launch.clearVblanks, time, sizeof time));
    }
    launch.notice = TIME_NONE;
}

#pragma weak matchWaitBegin /* (this file's test has no clock to run) */
#pragma weak matchWaitEnd

/* Back to the game parked for a launched gauntlet. */
static void launchReturn(void) {
    launch.phase = LAUNCH_RETURNING;
    if (matchWaitEnd) matchWaitEnd();
    stateRequestReturn();
}

void pcGauntletFinish(int completed) {
    if (pcPhotoDrawing()) return;
    if (R.state == PC_GAUNTLET_IDLE) return;
    uint32_t vblanks = hwVSyncCount() - R.started;
    fprintf(stderr, "gauntlet: %s after %d of %d fights, %d retries, %u vblanks\n", completed ? "cleared" : "ended",
            completed ? R.count : R.current, R.count, R.retries, vblanks);
    /* Ask for the previous best while the clock still runs, before the
     * record changes it. The return to the waiting game replaces R. */
    unsigned best;
    if (completed && !R.quitting && pcGauntletClock(NULL, &best)) {
        launch.notice = best != 0 && vblanks < best ? TIME_BEST : TIME_CLEAR;
        launch.clearVblanks = vblanks;
    }
    if (completed) writeRecord(vblanks);
    R.lastResult = completed != 0;
    R.state = PC_GAUNTLET_IDLE;
    if (launch.phase == LAUNCH_PLAYING) {
        launch.run.lastResult = R.lastResult;
        launchReturn();
    } else {
        postClearTime();
    }
}

/* ---- launch from the menu, with the original game parked in memory ---- */

int netplayActive(void) __attribute__((weak));
void softReboot(void); /* the game's own shutdown and boot */
extern u8 battleTransitionEffect;

int pcGauntletLaunchAvailable(const char** why) {
    if (netplayActive != NULL && netplayActive()) {
        if (why) *why = "Not in an online session's window.";
        return 0;
    }
    return stateRestartAvailable(why);
}

static int readSavedParty(const unsigned char* block, CardGameSave* save, PcGauntletRoster* out) {
    memset(out, 0, sizeof *out);
    memset(out->party, 0xFF, sizeof out->party);
    if (block == NULL || !cardGameSaveRead(block, save)) return 0;
    unsigned mask = save->joined;
    for (int i = 0; i < 3; i++) {
        int c = save->party[i];
        if (c == 0xFF) continue;
        if (c >= CARD_SAVE_MEMBERS) return 0;
        if (!(mask & (1 << c))) continue;
        const unsigned char* record = block + CARD_SAVE_PARTY + c * sizeof(GameStateCharacter);
        unsigned gear = record[offsetof(GameStateCharacter, mA0_gearNum)];
        if (gear >= 20 && gear != 0xFF) return 0;
        int n = out->count++;
        out->ids[n] = out->party[n] = c;
        out->hasGear[n] = gear < 20;
        mask &= ~(1 << c);
    }
    return out->count != 0;
}

/* The scan already sorts by story. A save supplies the cutoff and the
 * active party, with non-pilots omitted for a Gear encounter. */
static int planSavedRun(GauntletRun* run, const PcGauntletBoss* bosses, int count, const unsigned char* block) {
    CardGameSave save;
    PcGauntletRoster roster;
    if (!readSavedParty(block, &save, &roster)) return -1;
    int n = 0, skipped = 0, follows = pcGauntletBossesFollow();
    for (int i = 0; i < count && n < PC_GAUNTLET_MAX; i++) {
        const PcGauntletBoss* b = &bosses[i];
        if (b->story < 0 || b->story > save.progress || b->disc > save.disc) continue;
        unsigned char party[3];
        if (eligibleParty(b, &roster, roster.party, party) == 0) {
            skipped++;
            continue;
        }
        if (run != NULL) copyFight(&run->fights[n], b, party, follows);
        n++;
    }
    if (run != NULL) {
        run->count = n;
        run->skipped = skipped;
        prepareRun(run, "saved-story", follows);
    }
    return n;
}

int pcGauntletSavedFights(const PcGauntletBoss* bosses, int count, const unsigned char* block) {
    return planSavedRun(NULL, bosses, count, block);
}

static int canLaunch(void) {
    return launch.phase == LAUNCH_IDLE && R.state == PC_GAUNTLET_IDLE && pcGauntletLaunchAvailable(NULL);
}

static int requestLaunch(void) {
    launch.phase = LAUNCH_PENDING;
    stateRequestRestart(1, softReboot);
    if (matchWaitBegin) matchWaitBegin();
    fprintf(stderr, "gauntlet: %s, %d fights (%d skipped) requested at vblank %u\n",
            launch.run.name, launch.run.count, launch.run.skipped, hwVSyncCount());
    return launch.run.count;
}

int pcGauntletLaunch(const PcGauntletBoss* bosses, int count, const unsigned char* block) {
    if (!canLaunch() || planSavedRun(&launch.run, bosses, count, block) <= 0) return 0;
    launch.fromRecord = 0;
    memset(launch.level, 0, sizeof launch.level);
    memset(&launch.heroes, 0, sizeof launch.heroes);
    memcpy(launch.save, block, sizeof launch.save);
    return requestLaunch();
}

/* What a run of a party record needs besides the party. */
static int canLaunchFights(const PcGauntletBoss* bosses, const int* picks, int count, int story, const char* name) {
    if (!canLaunch() || bosses == NULL || picks == NULL || count <= 0 || story < 0 || story > UINT16_MAX) return 0;
    if (name == NULL || !*name) return 0;
    for (size_t i = 0; name[i]; i++) {
        if (i >= sizeof launch.run.name - 1 || !recordTextByte(name[i])) return 0;
    }
    return 1;
}

int pcGauntletLaunchRecord(const PcGauntletBoss* bosses, const int* picks, int count, const XgPartyRecord* party,
                           int story, const char* name) {
    uint8_t codes[XG_PARTY_CODE_TABLE];
    PcGauntletRoster roster;
    if (!canLaunchFights(bosses, picks, count, story, name)) return 0;
    if (party == NULL || !xgPartyGameCodes(codes) || xgPartyCheck(party, codes, NULL) != XG_PARTY_OK) return 0;
    recordRoster(party, &roster);
    if (!planRun(&launch.run, name, bosses, picks, count, &roster, party->m4_members)) return 0;
    launch.fromRecord = 1;
    memset(launch.level, 0, sizeof launch.level);
    memset(&launch.heroes, 0, sizeof launch.heroes);
    launch.party = *party;
    launch.story = story;
    return requestLaunch();
}

int pcGauntletLaunchHeroes(const PcGauntletBoss* bosses, const int* picks, int count, const XgHeroLoadout* loadout,
                           int story, const char* name) {
    if (loadout == NULL || !canLaunchFights(bosses, picks, count, story, name)) return 0;
    if (loadout->levelFrom != XG_HERO_LEVEL_BOSS) {
        uint8_t codes[XG_PARTY_CODE_TABLE];
        XgPartyRecord party;
        if (!heroesAt(loadout, loadout->party.level, xgPartyGameCodes(codes) ? codes : NULL, &party)) return 0;
        int fights = pcGauntletLaunchRecord(bosses, picks, count, &party, story, name);
        if (fights > 0) launch.heroes = *loadout;
        return fights;
    }
    if (!planHeroes(name, bosses, picks, count, loadout)) return 0;
    launch.fromRecord = 1;
    launch.heroes = *loadout;
    launch.story = story;
    return requestLaunch();
}

int pcGauntletLaunchActive(void) {
    return launch.phase != LAUNCH_IDLE;
}

int pcGauntletMenuIntroActive(void) {
    return (launch.phase == LAUNCH_PENDING || launch.phase == LAUNCH_PLAYING) && stateKept();
}

int pcGauntletBootMode(void) {
    return launch.phase != LAUNCH_IDLE && stateKept() ? 2 : -1;
}

int pcGauntletStartState(void) {
    if (pcGauntletBootMode() < 0 || launch.phase == LAUNCH_RETURNING) return 0;
    R = launch.run;
    memset(launch.left, UINT8_MAX, sizeof launch.left);
    launch.phase = LAUNCH_PLAYING;
    if (launch.fromRecord) {
        pcArenaPartyFromRecord(&launch.party, 1);
        gameState.m1930_fieldVarsBackup[0] = launch.story;
    } else if (!pcGauntletRestoreSave(launch.save)) {
        fprintf(stderr, "gauntlet: the selected save's Gear parts could not be loaded\n");
        pcGauntletLeave();
        return 1;
    }
    if (pcGauntletStartBattle()) {
        memcpy(gameState.m1D34_currentParty, R.fights[0].party, sizeof gameState.m1D34_currentParty);
        battleTransitionEffect = 4;
        pcGauntletStartMusic(pcGauntletFightMusic(0));
    }
    return 1;
}

void pcGauntletLeave(void) {
    if (launch.phase != LAUNCH_PLAYING) return;
    if (R.state == PC_GAUNTLET_RUNNING) {
        pcGauntletFinish(0);
    } else {
        launch.run.lastResult = 0;
        launchReturn();
    }
}

void pcGauntletVBlank(void) {
    if (launch.phase == LAUNCH_RETURNING && !stateKept()) {
        R.lastResult = launch.run.lastResult;
        launch.phase = LAUNCH_IDLE;
        postClearTime();
    } else if (launch.phase == LAUNCH_PENDING && !stateBusy() && !stateKept()) {
        launch.phase = LAUNCH_IDLE;
        if (matchWaitEnd) matchWaitEnd();
    }
}

/* ---- the current roster and the legacy headless field/world-map start ---- */

void pcGauntletRoster(PcGauntletRoster* out) {
    memset(out, 0, sizeof *out);
    out->party[0] = out->party[1] = out->party[2] = 0xFF;
    out->count = pcGauntletGameRoster(out->ids, out->hasGear, &out->rawNames[0][0], out->party);
}

void pcGauntletPoll(void) {
    /* A capture can copy R after gauntletStateIo returns. Keep the process's
     * one-shot trigger outside R, including between listing and copying. */
    static enum { AUTO_UNCHECKED, AUTO_WAITING, AUTO_DONE } checked;
    static uint32_t when;
    if (checked == AUTO_DONE || pcPhotoDrawing()) return;
    if (checked == AUTO_UNCHECKED) {
        long at = envInt("XG_GAUNTLET_AUTOSTART", -1);
        if (at < 0) {
            checked = AUTO_DONE;
            return;
        }
        checked = AUTO_WAITING;
        when = (uint32_t)at;
    }
    if (R.state != PC_GAUNTLET_IDLE || hwVSyncCount() < when) {
        return;
    }
    checked = AUTO_DONE;
    XgGauntletScan* scan = xgGauntletScanBegin();
    PcGauntletBoss* bosses = NULL;
    int count = 0;
    if (scan != NULL) {
        while (!xgGauntletScanStep(scan, 64)) {
        }
        count = xgGauntletScanResult(scan, &bosses);
        xgGauntletScanFree(scan);
    }
    static int picks[PC_GAUNTLET_MAX];
    int preset = pcGauntletPreset();
    int n = pcGauntletSelect(preset, bosses, count, picks, PC_GAUNTLET_MAX);
    int max = envIntClamp(envInt("XG_GAUNTLET_MAX", 0), 0, PC_GAUNTLET_MAX); /* 0: no cap */
    if (max > 0 && n > max) n = max;
    PcGauntletRoster roster;
    pcGauntletRoster(&roster);
    fprintf(stderr, "gauntlet: autostart: %d bosses, preset %s: %d picked\n", count, presetNames[preset], n);
    for (int i = 0; i < n; i++) {
        char key[16];
        pcGauntletKey(&bosses[picks[i]], key, sizeof key);
        const unsigned char* cfg = bosses[picks[i]].table + 0x20 * bosses[picks[i]].config;
        fprintf(stderr, "gauntlet:   %s %s story %d%s music %d (set %d flags %02x event %d): %s\n", key,
                bosses[picks[i]].gear ? "gear" : "char", bosses[picks[i]].story, bosses[picks[i]].dated ? "" : "?",
                bosses[picks[i]].music, cfg[0], cfg[1], cfg[3], bosses[picks[i]].name);
    }
    pcGauntletBegin(presetNames[preset], bosses, picks, n, &roster);
    free(bosses);
}

/* ---- save states (savestate.h) ---- */

static void gauntletBoundText(const XgState* s, char* text, size_t size, const char* name) {
    if (!XG_STATE_LEFT(s) && memchr(text, '\0', size) == NULL) {
        text[size - 1] = '\0';
        xgStateStrange(name);
    }
}

/* Text written verbatim into gauntlets.json string literals (R.name, R.fights.key):
 * must be NUL-terminated printable ASCII with no quotes or backslashes. */
static void gauntletBoundJsonText(const XgState* s, char* text, size_t size, const char* name) {
    if (XG_STATE_LEFT(s)) return;
    int bad = 0;
    if (memchr(text, '\0', size) == NULL) {
        text[size - 1] = '\0';
        bad = 1;
    }
    for (size_t i = 0; i < size && text[i] != '\0'; i++) {
        if (!recordTextByte(text[i])) {
            text[i] = '_';
            bad = 1;
        }
    }
    if (bad) xgStateStrange(name);
}

/* The run in progress (no pointers); whether XG_GAUNTLET_AUTOSTART already
 * started one stays this process's. The records file is never rolled back. */
void gauntletStateIo(XgState* s) {
    XG_STATE_VAR(s, R);
    if (!XG_STATE_LEFT(s)) {
        R.autostarted = 0; /* older captures could include the process's flag */
        XG_STATE_RANGE(s, R.state, PC_GAUNTLET_IDLE, PC_GAUNTLET_RUNNING);
        XG_STATE_RANGE(s, R.count, 0, PC_GAUNTLET_MAX);
        if (R.count == 0 && R.state != PC_GAUNTLET_IDLE) {
            R.state = PC_GAUNTLET_IDLE;
            xgStateStrange("R.state");
        }
        XG_STATE_RANGE(s, R.current, 0, R.count);
        XG_STATE_RANGE(s, R.retries, 0, 0x3FFFFFFF);
        XG_STATE_RANGE(s, R.recovery, 0, PC_GAUNTLET_RECOVERIES - 1);
        gauntletBoundJsonText(s, R.name, sizeof R.name, "R.name");
        for (int i = 0; i < R.count; i++) {
            XG_STATE_RANGE(s, R.fights[i].config, 0, PC_GAUNTLET_TABLE / 0x20 - 1);
            XG_STATE_RANGE(s, R.fights[i].storyLevel, 0, 99);
            for (int k = 0; k < 3; k++) {
                unsigned char id = R.fights[i].party[k];
                if (id != 0xFF && id >= CARD_SAVE_MEMBERS) {
                    R.fights[i].party[k] = k == 0 ? 0 : 0xFF;
                    xgStateStrange("R.fights.party");
                }
            }
            gauntletBoundJsonText(s, R.fights[i].key, sizeof R.fights[i].key, "R.fights.key");
            gauntletBoundText(s, R.fights[i].name, sizeof R.fights[i].name, "R.fights.name");
        }
    }
}
