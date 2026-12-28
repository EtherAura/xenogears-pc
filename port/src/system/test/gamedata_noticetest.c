/* Startup and menu notices through portDataLoad. The verifier supplies the disc's identity, independently
 * of the parts perfectworks.c finds in two synthetic files in directory 0 (as in gamedatatest.c). */
#include <SDL3/SDL.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "cd/cd_internal.h"
#include "pc_perfectworks.h"
#include "system/gamedata.h"
#include "system/l10n.h"
#include "system/modsig.h"
#include "system/perfectworks.h"
#include "system/perfectworks_internal.h"
#include "ui/sections.cpp" /* the disc text only */

static int checks, failures;
static char path[1024], text[700]; /* main.c's notice buffer */
#define CHECK_DETAIL text
#include "test/check.h"

static CdImageInfo verified;
int cdVerifyImage(const char* image, CdImageInfo* info, char* why, size_t size) {
    (void)image;
    (void)why;
    (void)size;
    *info = verified;
    return 1;
}

/* What portDataReadModule asks, which no check here calls. */
int cdReadImageIndex(CdDisc* d, int textSource, CdImageInfo* info, uint8_t table[CD_FILE_TABLE_BYTES],
                     uint8_t dirs[CD_DIRECTORY_BYTES], char* why, size_t size) {
    (void)d;
    (void)textSource;
    (void)info;
    (void)table;
    (void)dirs;
    (void)why;
    (void)size;
    return 0;
}

/* The fixture has just the tables in the sectors, no embedded copy. */
int cdReadExeTables(CdDisc* d, uint8_t table[CD_FILE_TABLE_BYTES], uint8_t dirs[CD_EXE_DIRECTORY_BYTES]) {
    (void)d;
    (void)table;
    (void)dirs;
    return 0;
}

/* FNV-1a of eight copies of a fixture byte, constant so the marker table stays const. */
#define BASIS 0xCBF29CE484222325ull
#define FNV1(h, b) (((h) ^ (b)) * 0x100000001B3ull)
#define FNV2(h, b) FNV1(FNV1(h, b), b)
#define FNV4(h, b) FNV2(FNV2(h, b), b)
#define FNV8(h, b) FNV4(FNV4(h, b), b)

enum { FIXES_BYTE = 1, CONTROLS_BYTE = 2, REBALANCE_BYTE = 3, OTHER_BYTE = 4 };
/* For the longest list, the remaining parts all match the same spare block in main. */
#define OTHER(part) {part, "main", -1, -1, 8, (uint32_t)FNV8(BASIS, OTHER_BYTE)}
const PwMarker pwMarkers[] = {
    {PWP_BATTLE_FIXES, "battle", -1, -1, 0, (uint32_t)FNV8(BASIS, FIXES_BYTE)},
    {PWP_JP_CONTROLS, "main", -1, -1, 0, (uint32_t)FNV8(BASIS, CONTROLS_BYTE)},
    {PWP_BATTLE_REBALANCE, "battle", -1, -1, 8, (uint32_t)FNV8(BASIS, REBALANCE_BYTE)},
    OTHER(PWP_NO_BATTLE_FLASHES), OTHER(PWP_ARENA_BASIC), OTHER(PWP_ARENA_NAMES), OTHER(PWP_FAST_TEXT),
    OTHER(PWP_FMV_SUBTITLES), OTHER(PWP_HALF_ENCOUNTERS), OTHER(PWP_STORY_MODE), OTHER(PWP_DRIVES),
    OTHER(PWP_GEAR_PARTS), OTHER(PWP_GEAR_SHOP_ETHER_AMP), OTHER(PWP_NAME_TRAILING_S), OTHER(PWP_BATTLE_DIALOGUE),
};
#undef OTHER
const int pwMarkerCount = SDL_arraysize(pwMarkers);

/* gamedata.c's generated tables. Each unmodified module has 16 zero bytes of code and 8 of data. */
typedef struct {
    void* dst;
    unsigned int src, size;
} XgDataCopy;
typedef struct {
    const char* name;
    int dir, file, lzss;
    unsigned int size;
    unsigned long long hash;
    const XgDataCopy* copies;
    int count;
} PortModuleData;
typedef struct {
    const XgDataCopy* copies;
    const int* count;
    const unsigned long long* hash;
} PortSrcData;

enum { MAIN_LBA = 41, BATTLE_LBA = 42, MODULE_SIZE = 24 };
static uint8_t copied[2][8];
static const XgDataCopy copies[] = {{copied[0], 16, 8}, {copied[1], 16, 8}};
const PortModuleData portModuleData[] = {
    {"main", 0, 1, 0, MODULE_SIZE, FNV8(BASIS, 0), &copies[0], 1},
    {"battle", 0, 2, 0, MODULE_SIZE, FNV8(BASIS, 0), &copies[1], 1},
};
const int portModuleCount = SDL_arraysize(portModuleData);
static const int noSrc = 0;
static const unsigned long long emptyHash = BASIS;
const PortSrcData portSrcData[] = {{NULL, &noSrc, &emptyHash}, {NULL, &noSrc, &emptyHash}};
const char portDataRegion[] = "US";
static const ModSigRange code[] = {{0, 16}};
static const unsigned int blocks[] = {(uint32_t)FNV8(FNV8(BASIS, 0), 0)};
const ModSig modSig[] = {
    {"main", MODULE_SIZE, code, 1, blocks, 1},
    {"battle", MODULE_SIZE, code, 1, blocks, 1},
};
const int modSigCount = SDL_arraysize(modSig);

enum {
    FIXES = 1 << PWP_BATTLE_FIXES,
    CONTROLS = 1 << PWP_JP_CONTROLS,
    REBALANCE = 1 << PWP_BATTLE_REBALANCE,
    SHARED = FIXES | CONTROLS,
    ALL_PARTS = (1 << PWP_PARTS) - 1,
    DATA = 1 << PWP_PARTS,
};

static int loadDisc(CdImageInfo info, unsigned parts) {
    static uint8_t image[BATTLE_LBA + 1][CD_RAW_SECTOR];
    memset(image, 0, sizeof image);
    for (int i = 0; i <= BATTLE_LBA; i++) image[i][15] = 2;
    uint8_t* table = image[0x18] + 24;
    table[0] = MAIN_LBA;
    table[3] = MODULE_SIZE;
    table[7] = BATTLE_LBA;
    table[10] = MODULE_SIZE;
    image[0x28][24] = 1; /* directory 0 starts at file 1 */
    uint8_t* battle = image[BATTLE_LBA] + 24;
    if (parts & FIXES) memset(battle, FIXES_BYTE, 8);
    if (parts & CONTROLS) memset(image[MAIN_LBA] + 24, CONTROLS_BYTE, 8);
    if (parts & REBALANCE) memset(battle + 8, REBALANCE_BYTE, 8);
    if (parts == ALL_PARTS) memset(image[MAIN_LBA] + 24 + 8, OTHER_BYTE, 8);
    if (parts & DATA) battle[16] = 1;

    verified = info;
    strcpy(verified.region, portDataRegion);
    verified.disc = 1;
    if (!SDL_SaveFile(path, image, sizeof image)) {
        snprintf(text, sizeof text, "%s", SDL_GetError());
        return 0;
    }
    if (!portDataLoad(path, text, sizeof text)) return 0;
    char full[1024];
    if (portDataNotice(text, sizeof text) != !info.release) return 0;
    portDataNotice(full, sizeof full);
    return !strcmp(text, full);
}

/* Both settings on the same loaded disc. The hint lists parts even while they are off. */
static void checkMenu(int pw, const char* parts, int sameImage) {
    const char* name = portDataReport()->mod;
    if (verified.mod) EXPECT(!strcmp(name, verified.mod));
    int saved = perfectWorksSetting();
    for (int on = 0; on <= 1; on++) {
        perfectWorksSetSetting(on);
        DiscMenuText menu = discMenuText();
        if (!parts) {
            EXPECT(!menu.title && !menu.current && !menu.online && !menu.hint && !menu.count);
            continue;
        }
        EXPECT(menu.title && menu.current && menu.online);
        if (!menu.title || !menu.current || !menu.online) continue;
        EXPECT(!strcmp(menu.title, name[0] ? "Modified disc: %s." : "Modified disc."));
        char line[512];
        snprintf(line, sizeof line, menu.online, name);
        if (!sameImage) {
            EXPECT(!strcmp(line, "Your disc is modified: if its mod changes the game, the other player needs the "
                                 "same disc image."));
        } else if (name[0]) {
            EXPECT(!strcmp(menu.online, "Your disc is %s: the other player needs the same disc image."));
            EXPECT(strstr(line, name));
        } else {
            EXPECTF(!strcmp(line, "Your disc is modified. The other player needs the same disc image."), "%s", line);
        }
        if (!parts[0]) {
            EXPECT(!menu.hint && !menu.count);
            EXPECT(!strcmp(menu.current, "Its changes are data and play as the mod made them."));
            continue;
        }
        char list[256] = "";
        for (int i = 0; i < menu.count; i++) {
            size_t n = strlen(list);
            snprintf(list + n, sizeof list - n, "%s%s", i ? ", " : "", menu.parts[i]);
        }
        EXPECTF(!strcmp(list, parts), "%s", list);
        EXPECT(menu.hint && strstr(menu.hint, "%s") && strstr(menu.hint, "own code"));
        if (menu.hint) {
            EXPECTF((strstr(menu.hint, "Perfect Works") != NULL) == pw, "%s", menu.hint);
            EXPECT(strstr(menu.hint, "Off") && strstr(menu.hint, "disc's data") &&
                   strstr(menu.hint, "original game's rules"));
        }
        if (!on) {
            EXPECT(!strcmp(menu.current, "Its data plays as the mod made it; its changes to the game's program code "
                                         "do not apply here."));
        } else if (pw) {
            EXPECT(strstr(menu.current, "plays as Perfect Works"));
        } else {
            EXPECTF(!strstr(menu.current, "Perfect Works") && !strstr(menu.current, "do not apply") &&
                        strstr(menu.current, "disc's data") &&
                        strstr(menu.current, "%s") && strstr(menu.current, "own code") &&
                        strstr(menu.current, "does not run the disc's modified program code"),
                    "%s", menu.current);
        }
    }
    perfectWorksSetSetting(saved);
}

int main(int argc, char** argv) {
    CHECK(SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_SETTINGS", "none", true));
    CHECK(SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "XG_PERFECT_WORKS"));
    CHECK(SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "XG_PERFECT_WORKS_FIXES"));
    const char* dir = argc > 1 ? argv[1] : "build/pc/gamedata-notice-fixtures";
    CHECK(SDL_CreateDirectory(dir));
    snprintf(path, sizeof path, "%s/disc.bin", dir);

    const CdImageInfo retail = {.release = 1}, unnamed = {0};
    const CdImageInfo translation = {.mod = "Italian translation", .language = "it"};
    CHECK(perfectWorksSetting());
    CHECK(loadDisc(retail, 0));
    CHECK(!text[0] && !gameplayModOnDisc() && !portDataReport()->changes && !portDataReport()->modPlays);
    CHECK(!strcmp(portDataDiscName(), "the release"));
    checkMenu(0, NULL, 0);
    CHECK(loadDisc(unnamed, DATA));
    checkMenu(0, "", 0);

    CHECK(loadDisc(translation, SHARED));
    CHECK(!strcmp(portDataDiscName(), translation.mod) && !strcmp(portDataReport()->language, "it"));
    CHECK(gameplayModOnDisc() && perfectWorksPartOnDisc(PWP_BATTLE_FIXES) && perfectWorksPartOnDisc(PWP_JP_CONTROLS));
    CHECK(!perfectWorksPartOnDisc(PWP_BATTLE_REBALANCE) && portDataReport()->modPlays);
    CHECK(pcPerfectWorks(PW_DEUS_FIX) && pcPerfectWorks(PW_JP_CONTROLS) && !pcPerfectWorks(PW_DEFENCE_STATUS));
    CHECK(pcPerfectWorks(PW_DEF_UP_FIX) && pcPerfectWorks(PW_BILLY_AMMO) && pcPerfectWorks(PW_CHARGE_REFUEL));
    CHECK(!strstr(text, "plays as Perfect Works"));
    CHECK(strstr(text, "Italian translation is modified") && strstr(text, "data") && strstr(text, "own code"));
    CHECK(strstr(text, "battle fixes") && strstr(text, "Japanese controls") && strstr(text, "control settings"));
    CHECK(strstr(text, "does not run") && strstr(text, "the main program and battles"));
    EXPECT(!strcmp(text, "Italian translation is modified. The port uses the disc's data and provides battle fixes "
                         "and Japanese controls in its own code. It does not run the disc's modified code for the "
                         "main program and battles. Your control settings still apply."));
    checkMenu(0, "battle fixes, Japanese controls", 1);

    perfectWorksSetSetting(0);
    CHECK(loadDisc(translation, SHARED));
    CHECK(!perfectWorksSetting() && gameplayModOnDisc() && portDataReport()->modPlays);
    CHECK(perfectWorksPartOnDisc(PWP_BATTLE_FIXES) && perfectWorksPartOnDisc(PWP_JP_CONTROLS));
    CHECK(!pcPerfectWorks(PW_DEUS_FIX) && !pcPerfectWorks(PW_JP_CONTROLS));
    CHECK(!pcPerfectWorks(PW_DEF_UP_FIX) && !pcPerfectWorks(PW_BILLY_AMMO) && !pcPerfectWorks(PW_CHARGE_REFUEL));
    CHECK(strstr(text, "Italian translation is modified") && strstr(text, "do not apply"));
    CHECK(!strstr(text, "Perfect Works") && !strstr(text, "battle fixes") && !strstr(text, "Japanese controls"));

    perfectWorksSetSetting(1);
    CHECK(loadDisc(unnamed, SHARED));
    CHECK(!portDataReport()->mod[0] && !strcmp(portDataDiscName(), "a modified disc") && portDataReport()->modPlays);
    CHECK(strstr(text, "This disc is modified") && !strstr(text, "Perfect Works"));
    CHECK(strstr(text, "battle fixes") && strstr(text, "Japanese controls"));
    checkMenu(0, "battle fixes, Japanese controls", 1);
    CHECK(loadDisc(unnamed, FIXES));
    CHECK(!portDataReport()->mod[0] && strstr(text, "battle fixes") && !strstr(text, "Japanese controls"));
    checkMenu(0, "battle fixes", 1);
    CHECK(loadDisc(unnamed, CONTROLS));
    CHECK(!portDataReport()->mod[0] && !strstr(text, "battle fixes") && strstr(text, "Japanese controls"));
    CHECK(!portDataReport()->modPlays && pcPerfectWorks(PW_JP_CONTROLS));
    checkMenu(0, "Japanese controls", 0);

    CHECK(loadDisc(unnamed, SHARED | REBALANCE));
    CHECK(!strcmp(portDataDiscName(), "Perfect Works Build") && pcPerfectWorks(PW_DEFENCE_STATUS));
    CHECK(strstr(text, "Perfect Works Build plays as Perfect Works") && strstr(text, "features it detects"));
    checkMenu(1, "bug fixes, battle rules, Japanese controls", 1);
    perfectWorksSetSetting(0);
    CHECK(portDataNotice(text, sizeof text) && strstr(text, "Perfect Works Build is modified"));
    CHECK(!strstr(text, "plays as Perfect Works") && !pcPerfectWorks(PW_DEFENCE_STATUS));
    perfectWorksSetSetting(1);
    CHECK(loadDisc(translation, SHARED | REBALANCE));
    CHECK(strstr(text, "Italian translation is modified") && !strstr(text, "Perfect Works"));
    CHECK(pcPerfectWorks(PW_DEFENCE_STATUS));
    EXPECT(!strcmp(text, "Italian translation is modified. The port uses the disc's data and provides battle fixes, "
                         "battle rules and Japanese controls in its own code. It does not run the disc's modified "
                         "code for the main program and battles. Your control settings still apply."));
    checkMenu(0, "battle fixes, battle rules, Japanese controls", 1);
    CHECK(loadDisc(translation, REBALANCE));
    CHECK(pcPerfectWorks(PW_DEFENCE_STATUS));
    EXPECT(!strcmp(text, "Italian translation is modified. The port uses the disc's data and provides battle rules "
                         "in its own code. It does not run the disc's modified code for battles."));
    checkMenu(0, "battle rules", 1);

    char longest[sizeof portDataReport()->mod];
    memset(longest, 'X', sizeof longest - 1);
    longest[sizeof longest - 1] = '\0';
    CHECK(loadDisc((CdImageInfo){.mod = longest}, ALL_PARTS));
    CHECK(!strncmp(text, longest, strlen(longest)));
    EXPECT(!strcmp(text + strlen(longest),
                   " is modified. The port uses the disc's data and provides battle fixes, battle rules, no battle "
                   "flashes, Basic arena, arena names, fast text, Japanese controls, movie subtitles, half encounters, "
                   "story mode, Drives, Gear parts, Gear shop Ether amp, names' final s and battle dialogue in its "
                   "own code. It does not run the disc's modified code for the main program and battles. "
                   "Your control settings still apply."));

    perfectWorksSetSetting(0);
    CHECK(loadDisc(translation, SHARED | REBALANCE));
    EXPECT(!strcmp(text, "Italian translation is modified. The port plays its data (text, places, enemies, items) "
                         "as the mod made it. The mod's changes to the program code of the main program and battles "
                         "do not apply: the port runs its own code."));
    CHECK(loadDisc(translation, REBALANCE));
    EXPECT(!strcmp(text, "Italian translation is modified. The port plays its data (text, places, enemies, items) "
                         "as the mod made it. The mod's changes to the program code of battles do not apply: "
                         "the port runs its own code."));

    const char* presets[] = {"Perfect Works Build 0.11.4", "Perfect Works Build 0.12.1"};
    for (size_t i = 0; i < SDL_arraysize(presets); i++) {
        CdImageInfo preset = {.mod = presets[i], .perfectWorks = 1, .modPlays = 1};
        perfectWorksSetSetting(1);
        /* The verifier's name and netplay requirement stand even without a distinctive marker. */
        CHECK(loadDisc(preset, CONTROLS));
        CHECK(strstr(text, "plays as Perfect Works") && portDataReport()->modPlays);
        checkMenu(1, "Japanese controls", 1);
        CHECK(loadDisc(preset, SHARED | REBALANCE));
        CHECK(!strcmp(portDataDiscName(), preset.mod) && strstr(text, preset.mod));
        CHECK(strstr(text, "plays as Perfect Works"));
        checkMenu(1, "bug fixes, battle rules, Japanese controls", 1);
        perfectWorksSetSetting(0);
        CHECK(loadDisc(preset, SHARED | REBALANCE));
        CHECK(!perfectWorksSetting() && !pcPerfectWorks(PW_DEUS_FIX) && portDataReport()->modPlays);
        CHECK(strstr(text, preset.mod) && strstr(text, "is modified") && !strstr(text, "plays as Perfect Works"));
    }
    CHECK(loadDisc(retail, 0) && !text[0] && !gameplayModOnDisc());
    CHECK(!failures);
    printf("Game data startup and menu notices: %d checks passed\n", checks);
    return 0;
}
