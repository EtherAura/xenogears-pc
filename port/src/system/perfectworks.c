/*
 * Perfect Works Build on the player's disc (perfectworks.h, include/pc_perfectworks.h; xg-mrj.4).
 *
 * Which of PW's parts the disc carries: each part's marker (pwsig.c, tools/pwsig.py) is the hash of 8 bytes
 * at a place in one of PW's modules where PW differs from the release; the disc carries the part when its
 * module holds those bytes. A feature is on when its part is on the disc and the perfect_works setting is on.
 */

#include "perfectworks.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "l10n.h"
#include "pc_perfectworks.h"
#include "perfectworks_internal.h"
#include "settings.h"

/* Each feature's part. */
static const unsigned char featurePart[PW_FEATURES] = {
    [PW_DEF_UP_FIX] = PWP_BATTLE_FIXES,
    [PW_BILLY_AMMO] = PWP_BATTLE_FIXES,
    [PW_CHARGE_REFUEL] = PWP_BATTLE_FIXES,
    [PW_DEUS_FIX] = PWP_BATTLE_FIXES,
    [PW_DEFENCE_STATUS] = PWP_BATTLE_REBALANCE,
    [PW_STATUS_TIMERS] = PWP_BATTLE_REBALANCE,
    [PW_EFFECT_SEPARATION] = PWP_BATTLE_REBALANCE,
    [PW_STATUS_MESSAGES] = PWP_BATTLE_REBALANCE,
    [PW_ELLY_ETHER] = PWP_BATTLE_REBALANCE,
    [PW_WITHER_WEAKEN] = PWP_BATTLE_REBALANCE,
    [PW_PIERCE] = PWP_BATTLE_REBALANCE,
    [PW_RESIST_WEAK] = PWP_BATTLE_REBALANCE,
    [PW_DIVVY_UP] = PWP_BATTLE_REBALANCE,
    [PW_DEFEND_AP] = PWP_BATTLE_REBALANCE,
    [PW_GEAR_EFFECT_ORDER] = PWP_BATTLE_REBALANCE,
    [PW_ATK_DEF_MODS] = PWP_BATTLE_REBALANCE,
    [PW_DAMAGE_FORMULA] = PWP_BATTLE_REBALANCE,
    [PW_NO_DAMAGE_CAP] = PWP_BATTLE_REBALANCE,
    [PW_CHUCHU_CRIT] = PWP_BATTLE_REBALANCE,
    [PW_DRIVE_BONUS] = PWP_BATTLE_REBALANCE,
    [PW_WELTALL_ATTACK] = PWP_BATTLE_REBALANCE,
    [PW_HYPER_POINTS] = PWP_BATTLE_REBALANCE,
    [PW_GEAR_ETHER_AMP] = PWP_BATTLE_REBALANCE,
    [PW_BOOSTER] = PWP_BATTLE_REBALANCE,
    [PW_DRIVES] = PWP_DRIVES,
    [PW_GEAR_PARTS] = PWP_GEAR_PARTS,
    [PW_GEAR_SHOP_ETHER_AMP] = PWP_GEAR_SHOP_ETHER_AMP,
    [PW_NAME_TRAILING_S] = PWP_NAME_TRAILING_S,
    [PW_NO_BATTLE_FLASHES] = PWP_NO_BATTLE_FLASHES,
    [PW_JP_CONTROLS] = PWP_JP_CONTROLS,
    [PW_FAST_TEXT] = PWP_FAST_TEXT,
    [PW_FMV_SUBTITLES] = PWP_FMV_SUBTITLES,
    [PW_BATTLE_DIALOGUE] = PWP_BATTLE_DIALOGUE,
    [PW_ARENA_BASIC] = PWP_ARENA_BASIC,
    [PW_NAMES] = PWP_ARENA_NAMES,
    [PW_HALF_ENCOUNTERS] = PWP_HALF_ENCOUNTERS,
    [PW_STORY_MODE] = PWP_STORY_MODE,
};

/* Parts that change how the game plays (netplay needs the same disc for them; gamedata.h modPlays). */
static const unsigned char partPlays[PWP_PARTS] = {
    [PWP_BATTLE_FIXES] = 1,    [PWP_BATTLE_REBALANCE] = 1, [PWP_ARENA_BASIC] = 1,
    [PWP_HALF_ENCOUNTERS] = 1, [PWP_STORY_MODE] = 1,       [PWP_DRIVES] = 1,
    [PWP_GEAR_PARTS] = 1,      [PWP_GEAR_SHOP_ETHER_AMP] = 1,
};

/* The disc's parts (perfectWorksDetect): host state, from the disc the game's data came from. */
static unsigned partsOnDisc;

/* PW's data the game C copies in whole (pcPerfectWorksData), kept from the disc's modules when its parts are
 * found: host state, from the disc as gamedata.c reads it. gamedata.c copies each of battlingGearNames' strings
 * only as far as the release's terminator, and PW's longer names (EGIL BLADE, DEATHSCYTHE, TWINSHAVER...) run
 * into the alignment padding and three times into the next string: the whole object is the disc's bytes at the
 * release's offsets (the Gears' entries point at unchanged ones; docs/pwb/battling.md section 3). */
static const struct {
    int feature;
    const char* module;
    unsigned offset, size; /* in the module's file as loaded */
} pwData[] = {
    {PW_NAMES, "battling", 0x794, 1064}, /* battlingGearNames (0x80070284) */
};
#define PW_DATA_COUNT ((int)(sizeof pwData / sizeof pwData[0]))
static unsigned char* pwDataBytes[PW_DATA_COUNT];

static uint32_t fnv32(const unsigned char* p, size_t n) {
    uint64_t h = 0xCBF29CE484222325ull;
    for (size_t i = 0; i < n; i++) {
        h = (h ^ p[i]) * 0x100000001B3ull;
    }
    return (uint32_t)h;
}

void perfectWorksDetect(PwModuleBytes get, void* ctx) {
    unsigned found = 0;
    for (int i = 0; i < pwMarkerCount; i++) {
        const PwMarker* m = &pwMarkers[i];
        unsigned size = 0;
        const unsigned char* bytes = get(m->module, m->dir, m->file, &size, ctx);
        if (bytes != NULL && (uint64_t)m->offset + 8 <= size && fnv32(bytes + m->offset, 8) == m->hash) {
            found |= 1u << m->part;
        }
    }
    partsOnDisc = found;
    for (int i = 0; i < PW_DATA_COUNT; i++) {
        free(pwDataBytes[i]);
        pwDataBytes[i] = NULL;
        unsigned size = 0;
        const unsigned char* bytes =
            (found >> featurePart[pwData[i].feature] & 1u) ? get(pwData[i].module, -1, -1, &size, ctx) : NULL;
        if (bytes != NULL && (uint64_t)pwData[i].offset + pwData[i].size <= size &&
            (pwDataBytes[i] = malloc(pwData[i].size)) != NULL) {
            memcpy(pwDataBytes[i], bytes + pwData[i].offset, pwData[i].size);
        }
    }
    if (found != 0) {
        fprintf(stderr, "perfect works: the disc's parts 0x%04x; the setting %s, its fixes %s\n", found,
                perfectWorksSetting() ? "on" : "off", perfectWorksFixesSetting() ? "on" : "off");
    }
}

int perfectWorksPartOnDisc(int part) {
    return part >= 0 && part < PWP_PARTS && (partsOnDisc >> part & 1u) != 0;
}

int perfectWorksParts(void) {
    return PWP_PARTS;
}

int perfectWorksPartNames(int perfectWorks, const char* names[PWP_PARTS]) {
    static const char* const partNames[] = {
        N_("bug fixes"),           N_("battle rules"),   N_("no battle flashes"), N_("Basic arena"),
        N_("arena names"),         N_("fast text"),      N_("Japanese controls"), N_("movie subtitles"),
        N_("half encounters"),     N_("story mode"),     N_("Drives"),            N_("Gear parts"),
        N_("Gear shop Ether amp"), N_("names' final s"), N_("battle dialogue"),
    };
    _Static_assert(sizeof partNames / sizeof partNames[0] == PWP_PARTS, "one name per part");
    int count = 0;
    for (int p = 0; p < perfectWorksParts(); p++) {
        if (!perfectWorksPartOnDisc(p)) continue;
        names[count++] = p == PWP_BATTLE_FIXES && !perfectWorks ? N_("battle fixes") : partNames[p];
    }
    return count;
}

int gameplayModOnDisc(void) {
    return partsOnDisc != 0;
}

int perfectWorksJapaneseControlsData(void) {
    return perfectWorksPartOnDisc(PWP_JP_CONTROLS);
}

int perfectWorksPlaysDifferently(void) {
    for (int p = 0; p < PWP_PARTS; p++) {
        if (partPlays[p] && perfectWorksPartOnDisc(p)) return 1;
    }
    return 0;
}

/* The two settings, read again only when settings.ini changed (pcPerfectWorks runs in the battle's hot code). */
static unsigned seenRevision = ~0u;
static int settingOn, fixesOn;

static void refresh(void) {
    unsigned revision = settingsRevision();
    if (revision != seenRevision) {
        seenRevision = revision;
        settingOn = settingsBool("perfect_works", 1);
        fixesOn = settingsBool("perfect_works_fixes", 0);
    }
}

int perfectWorksSetting(void) {
    refresh();
    return settingOn;
}

void perfectWorksSetSetting(int on) {
    settingsDescribe("perfect_works", "A Perfect Works Build disc plays as Perfect Works (its rules, arena, menus)");
    settingsSetInt("perfect_works", on != 0);
    settingsSave();
}

int perfectWorksFixesSetting(void) {
    refresh();
    return fixesOn;
}

int perfectWorksOriginalWords(void) {
    return settingsBool("perfect_works_original_words", 0);
}

void perfectWorksSetOriginalWords(int on) {
    settingsDescribe("perfect_works_original_words", "perfect_works_original_words: a Perfect Works Build disc's word "
                                                     "pictures as the original release has them, from your unpatched "
                                                     "US disc (1), or as PW redrew them (0, default)");
    settingsSetInt("perfect_works_original_words", on != 0);
    settingsSave();
}

void perfectWorksSetFixes(int on) {
    settingsDescribe("perfect_works_fixes", "Perfect Works' defects as its documents describe them (0: as it ships)");
    settingsSetInt("perfect_works_fixes", on != 0);
    settingsSave();
}

int pcPerfectWorks(int feature) {
    if (partsOnDisc == 0 || feature < 0 || feature >= PW_FEATURES) return 0;
    refresh();
    return settingOn && perfectWorksPartOnDisc(featurePart[feature]);
}

int pcPerfectWorksFixes(void) {
    refresh();
    return partsOnDisc != 0 && fixesOn;
}

int pcPerfectWorksData(int feature, void* out, int size) {
    if (!pcPerfectWorks(feature)) return 0;
    for (int i = 0; i < PW_DATA_COUNT; i++) {
        if (pwData[i].feature == feature && pwDataBytes[i] != NULL && size >= 0 && (unsigned)size == pwData[i].size) {
            memcpy(out, pwDataBytes[i], pwData[i].size);
            return size;
        }
    }
    return 0;
}
