// F1 > Packs: the packs, each named by its settings key (texture_pack, sprite_packs, ...): the folder one is looked
// for in, its Off and On, and whether the game draws from it. For the rows of Pack folders (sections.cpp) and the
// libraries of For pack makers (diagnostics.cpp).

#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

#include "hotkey.h"
#include "l10n.h"
#include "menu.h"

extern "C" {
#include "gpu/gpu.h"
#include "gpu/moviepack.h"
#include "gpu/portrait_pack.h"
#include "pc_wide.h"
#include "system/engine.h"
#include "system/settings.h"
#include "system/uihooks.h"
void textureCelShutdown(void); // gpu/texture.h, the GPU layer's internal header
}

namespace menu {

namespace {

enum { TEXTURES, BEETLE, HUD, PORTRAITS, SPRITES, GLYPHS, PACKS_KNOWN };
const struct {
    const char* key;
    const char* folder; // beside the executable, used while its key is not in settings.ini (a Beetle pack has none)
} packs[PACKS_KNOWN] = {{"texture_pack", "texture-packs"}, {"beetle_pack", nullptr},
                        {"ui_packs", "ui-packs"},          {"portrait_packs", "portrait-packs"},
                        {"sprite_packs", "sprite-packs"},  {"glyph_packs", "glyph-packs"}};
std::string defaults[PACKS_KNOWN]; // those folders, each looked for once: the rows ask every frame
int reloads;

// The kinds of picture, as Display > Textures and art lists them, and the setting that says what each shows.
const struct {
    int kind;
    const char* name;
    const char* key;
} pictures[] = {{PC_TEX_3D, N_("3D textures"), "texture_style_3d"},
                {PC_TEX_SPRITE, N_("Sprites"), "texture_style_sprite"},
                {PC_TEX_HUD, N_("HUD"), "texture_style_hud"},
                {PC_TEX_BATTLE_HUD, N_("Battle HUD"), "texture_style_battle_hud"},
                {PC_TEX_TEXT, N_("Text"), "texture_style_text"},
                {PC_TEX_ICON, N_("Battle icons"), "texture_style_icon"},
                {PC_TEX_PORTRAIT, N_("Dialogue portraits"), "portrait_set"},
                {PC_TEX_MENU_PORTRAIT, N_("Menu portraits"), "menu_portrait_set"},
                {PC_TEX_BATTLE_PORTRAIT, N_("Battle portraits"), "battle_portrait_set"}};

int packOf(const char* key) {
    int pack = 0;
    while (pack < PACKS_KNOWN - 1 && strcmp(packs[pack].key, key) != 0) pack++;
    return pack;
}

// A pack that is off has none for its folder, as every version reads it; the folder waits under this key.
std::string keptKey(const char* key) {
    return std::string(key) + "_kept";
}

// The folder a key names in settings.ini ("": none, or no such key).
std::string folderSet(const std::string& key) {
    const char* set = settingsGet(key.c_str());
    return set != nullptr && SDL_strcasecmp(set, "none") != 0 ? set : "";
}

// Portrait sets in the library that hold a version folder for this disc (first: the first one, if wanted).
int availablePortraitSets(const PortraitSet** first = nullptr) {
    int n = 0;
    for (int i = 1; i < portraitPackCount(); ++i) {
        const PortraitSet* set = portraitPackSet(i);
        if (set != nullptr && set->hasVersionDir) {
            if (n == 0 && first != nullptr) *first = set;
            ++n;
        }
    }
    return n;
}

bool found(int pack) {
    TexturePackStats textures;
    BeetlePackStats beetle;
    switch (pack) {
    case TEXTURES: texturePackStats(&textures); return textures.enabled != 0;
    case BEETLE: texturePackBeetleStats(&beetle); return beetle.enabled != 0;
    case HUD: return textureCelCount(0) > 0;
    case PORTRAITS: return availablePortraitSets() > 0;
    case SPRITES: return textureSpritePackRoot()[0] != '\0';
    default: return textureGlyphPackDir()[0] != '\0';
    }
}

// Display > Textures and art gives the pack this kind of picture.
bool uses(int pack, int kind) {
    TexturePackStats textures;
    const int cel = pack == HUD ? textureCelScale(kind) : 0;
    switch (pack) {
    case TEXTURES:
        texturePackStats(&textures);
        return textureUsePack(kind) || (textures.glyphs && textureUseGlyphs(kind));
    case BEETLE: // (Cel 8x for 3D textures is the texture pack's library)
        return textureUsePack(kind) && !(kind == PC_TEX_3D && textureAppearance(kind) == 9);
    case HUD: return cel != 0 && textureCelCount(cel) > 0;
    case PORTRAITS: return PC_TEX_IS_PORTRAIT(kind) && portraitPackClassEnabled(kind);
    case SPRITES: return textureUseSpriteCel(kind) != 0;
    default: return textureUseGlyphs(kind) != 0;
    }
}

// The kinds of picture that are given the pack, or (not) the others ("": none).
std::string usedFor(int pack, bool given = true) {
    std::string names;
    for (const auto& picture : pictures) {
        if (uses(pack, picture.kind) == given) names += (names.empty() ? "" : ", ") + std::string(tr(picture.name));
    }
    return names;
}

// The kind shows the game's own pictures, as they are or (filtered) through a filter: nobody chose other art for it.
bool original(int kind, bool filtered) {
    const char* set = kind == PC_TEX_PORTRAIT          ? portraitPackSelected()
                      : kind == PC_TEX_MENU_PORTRAIT   ? portraitMenuPackSelected()
                      : kind == PC_TEX_BATTLE_PORTRAIT ? portraitBattlePackSelected()
                                                       : "original";
    return strcmp(set, "original") == 0 && textureAppearance(kind) <= (filtered ? 2 : 0) && !textureUsePack(kind);
}

// settings.ini's word that the kinds on Original were given the Beetle PSX pack: by itself that happens once.
const char* const GIVEN_KEY = "beetle_pack_given";

void setGiven(bool given) {
    settingsDescribe(GIVEN_KEY, "beetle_pack_given: 1 once the kinds of picture still on Original took the Beetle PSX "
                                "pack (as its folder was chosen, or at the first start with one from an older version)");
    settingsSet(GIVEN_KEY, given ? "1" : "0");
}

enum Takers { ALL, ORIGINALS, UNFILTERED }; // every kind; those that show the game's own pictures; and have no filter
std::string giveTo(int pack, Takers takers);

// At 1x a pack that pictures use shows nowhere: it is drawn into the finer copy alone (hiresHasCopy). Resolution then
// goes to 4x, on a phone to 2x, or as far as the card has room: the new one, or 0 where it stays.
int raiseResolution(int pack) {
#ifdef __ANDROID__
    const int wanted = 2;
#else
    const int wanted = 4;
#endif
    if (hiresUpscale() != 1 || settingsOverride("upscale") != nullptr || !found(pack) || usedFor(pack).empty()) return 0;
    const int n = hiresFits(wanted);
    if (n < 2) return 0;
    hiresSetUpscale(n);
    return n;
}

// The player chose the pack, or gave it to the pictures: it is to be seen. (1x chosen after that stays.)
void show(int pack) {
    if (const int n = raiseResolution(pack))
        presentNoticeWhy(N_("To change this: F1 > Display > Quality"),
                         N_("Resolution is now %dx, so the pack shows"), n);
}

// A Beetle PSX pack is chosen: while no kind of picture uses a pack, all that show the game's own take it.
void beetleChosen() {
    if (!found(BEETLE)) return;
    if (usedFor(BEETLE).empty()) giveTo(BEETLE, ORIGINALS);
    setGiven(true);
    settingsSave();
    show(BEETLE);
}

} // namespace

std::string packDefaultFolder(const char* key) {
    const int pack = packOf(key);
    char path[4096];
    if (defaults[pack].empty() && packs[pack].folder != nullptr)
        defaults[pack] = enginePackDir(packs[pack].folder, path, sizeof path);
    return defaults[pack];
}

std::string packFolder(const char* key) {
    return settingsGet(key) != nullptr ? folderSet(key) : packDefaultFolder(key);
}

std::string packFieldFolder(const char* key) {
    std::string folder = packFolder(key);
    if (folder.empty()) folder = folderSet(keptKey(key));
    return folder.empty() ? packDefaultFolder(key) : folder;
}

bool packFor(int kind, int appearance) {
    TexturePackStats textures;
    switch (appearance) {
    case 5: return texturePackActive() != 0;
    case 6:
        texturePackStats(&textures);
        return textureGlyphPackDir()[0] != '\0' || textures.glyphs != 0;
    case 7:
    case 8:
    case 9:
        if (kind == PC_TEX_3D) return texturePackActive() != 0;
        if (kind == PC_TEX_SPRITE) return textureSpritePackRoot()[0] != '\0';
        return textureCelCount(2 << (appearance - 7)) > 0;
    default: return true;
    }
}

int packReloads() {
    return reloads;
}

void packReload(const char* key) {
    const int pack = packOf(key);
    defaults[pack].clear();
    reloads++;
    if (pack == HUD) {
        textureCelShutdown(); // (this module and the portraits' read their folder's setting once)
        textureCelReload();
    } else if (pack == PORTRAITS) {
        portraitPackShutdown();
        portraitPackReload();
    } else {
        texturePackReload();
    }
}

const char* packTaker(const char* key, const char* folder) {
    char at[4096];
    const bool beetle = packOf(key) == TEXTURES && folder[0] != '\0' && !texturePackVersionDir(folder, at, sizeof at) &&
                        texturePackBeetleIn(folder, at, sizeof at);
    return beetle ? packs[BEETLE].key : key;
}

bool packUse(const char* key, const char* folder) {
    const int pack = packOf(key);
    char inner[4096];
    if (pack == BEETLE && texturePackBeetleIn(folder, inner, sizeof inner)) folder = inner;
    // Check first. Freezing appearances saves settings and needs the old folder.
    if (!settingsSetPath(nullptr, folder) || settingsPinned(key)) return false;
    // A kind of picture nobody chose for follows a chosen pack: first each keeps the look it has now.
    if (pack == TEXTURES || pack == BEETLE) textureFreezeAppearances();
    if (folder[0] != '\0' && packDefaultFolder(key) != folder) settingsSet(key, folder);
    else settingsUnset(key);
    settingsUnset(keptKey(key).c_str());
    settingsSave();
    packReload(key);
    if (pack == BEETLE) beetleChosen();
    return true;
}

void packSwitch(const char* key, bool on) {
    // (An XG_ override's folder is for this run: it is not kept.)
    const std::string kept = keptKey(key),
                      folder = !on && settingsOverride(key) != nullptr ? "" : folderSet(on ? kept : key);
    settingsDescribe(kept.c_str(), (std::string(key) + "'s folder while it is none: On in the menu brings it back").c_str());
    if (on && folder.empty()) settingsUnset(key); // none was chosen: the one beside the executable
    else settingsSet(key, on ? folder.c_str() : "none");
    if (on || folder.empty()) settingsUnset(kept.c_str());
    else settingsSet(kept.c_str(), folder.c_str());
    settingsSave();
    packReload(key);
    if (on && packOf(key) == BEETLE) beetleChosen();
}

bool packUnused(const char* key) {
    const int pack = packOf(key);
    if (packFolder(key).empty() || !found(pack)) return false;
    if (pack == BEETLE) return !usedFor(pack, false).empty();
    if (!usedFor(pack).empty()) return false;
    return pack != PORTRAITS || availablePortraitSets() == 1; // (which of several sets is the player's to say)
}

namespace {

std::string giveTo(int pack, Takers takers) { // the kinds that took it ("": none)
    const PortraitSet* only = nullptr;
    if (pack == PORTRAITS) availablePortraitSets(&only);
    if (pack == PORTRAITS && only == nullptr) return "";
    // (A copy: choosing a set reads the folder again.)
    const std::string set = pack == PORTRAITS ? only->id : PORTRAIT_TEXTURE_PACK;
    std::string names;
    for (const auto& picture : pictures) {
        const int kind = picture.kind;
        // (What an XG_ override shows in this run says nothing of the player's choice.)
        if (takers != ALL && (!original(kind, takers == ORIGINALS) || settingsOverride(picture.key) != nullptr))
            continue;
        if (PC_TEX_IS_PORTRAIT(kind)) {
            if (pack != TEXTURES && pack != BEETLE && pack != PORTRAITS) continue;
            if (kind == PC_TEX_PORTRAIT) portraitPackSelect(set.c_str());
            else if (kind == PC_TEX_MENU_PORTRAIT) portraitMenuPackSelect(set.c_str());
            else portraitBattlePackSelect(set.c_str());
            textureSetFilter(kind, TEXTURE_FILTER_NEAREST);
        } else if (pack == TEXTURES || pack == BEETLE) {
            textureSetAppearance(kind, 5);
        } else if (pack == HUD && (kind == PC_TEX_HUD || kind == PC_TEX_BATTLE_HUD || kind == PC_TEX_ICON)) {
            textureSetAppearance(kind, textureCelCount(8) > 0 ? 9 : textureCelCount(4) > 0 ? 8 : 7); // its finest
        } else if ((pack == SPRITES && kind == PC_TEX_SPRITE) || (pack == GLYPHS && kind == PC_TEX_TEXT)) {
            textureSetAppearance(kind, pack == SPRITES ? 9 : 6);
        } else {
            continue;
        }
        names += (names.empty() ? "" : ", ") + std::string(picture.name);
    }
    // Beside a texture pack it goes first; by itself (UNFILTERED) that changes no order the player chose.
    if (pack == BEETLE && !names.empty() && found(TEXTURES) &&
        (takers != UNFILTERED || settingsGet("beetle_pack_order") == nullptr))
        texturePackBeetleSetFirst(1);
    return names;
}

} // namespace

void packUseForAll(const char* key) {
    giveTo(packOf(key), ALL);
    show(packOf(key));
}

bool packKeeps(const char* key) {
    for (const auto& picture : pictures) {
        if (strcmp(picture.key, key) != 0) continue;
        for (int pack = 0; pack < PACKS_KNOWN; pack++)
            if (uses(pack, picture.kind) && found(pack)) return true;
    }
    return false;
}

void packStatus(const char* key) {
    const int pack = packOf(key);
    const std::string folder = packFolder(key);
    TexturePackStats textures;
    texturePackStats(&textures);
    if (folder.empty()) {
        const std::string back = packFieldFolder(key);
        hint("Now: none, the game's own.");
        if (!back.empty()) hint("On: looks for packs in %s.", back.c_str());
        return;
    }
    const bool chosen = settingsGet(key) != nullptr;
    if (!found(pack)) {
#if !SDL_VERSION_ATLEAST(3, 4, 0)
        if (pack == TEXTURES || pack == BEETLE) { // this build reads no pack of these, there or not
            BeetlePackStats beetle;
            texturePackBeetleStats(&beetle);
            hint("%s", pack == TEXTURES ? textures.message : beetle.message);
            return;
        }
#endif
        if (chosen && (pack == TEXTURES || pack == SPRITES || pack == GLYPHS))
            hint("Not found: no %s folder in %s.", texturePackVersion(), folder.c_str());
        else hint("No packs there: %s.", folder.c_str());
        return;
    }
    const bool movies = pack == TEXTURES && textures.movies && moviePackEnabled();
    std::string names = usedFor(pack);
    if (names.empty() && movies) {
        hint("Found, used for: %s.", tr("Pack movies")); // (shown at 1x too)
    } else {
        if (!textureReplacementsShown())
            hint("Found, not shown: Compare replacements hides it (hotkey: %s).",
                 hotkeyLabel(parseHotkey(settingsGet("replacements_ab_key"), "F12")).text);
        else if (!hiresHasCopy()) hint("Found, not shown: Resolution is 1x. Set it higher in Display > Quality.");
        else if (!names.empty()) hint("Found, used for: %s.", (movies ? names + ", " + tr("Pack movies") : names).c_str());
        if (names.empty()) hint("Found, not shown: no picture uses it yet.");
        else if (pack == BEETLE && packUnused(key)) hint("Not used for: %s.", usedFor(pack, false).c_str());
    }
    hint(chosen ? "Now: %s" : "Now: %s (the default).", folder.c_str());
}

} // namespace menu

extern "C" int uiPackGiveOnce(int* resolution) {
    using namespace menu;
    *resolution = 0;
    const char *const own = packs[BEETLE].key, *const other = packs[TEXTURES].key;
    if (settingsBool(GIVEN_KEY, 0) || settingsOverride(own) != nullptr || settingsOverride(other) != nullptr) return 0;
    // Older versions showed nothing of one chosen in the Texture pack row, or one folder too high.
    char inner[4096] = "";
    bool wrongRow = false;
    if (!found(BEETLE)) {
        wrongRow = folderSet(own).empty();
        const std::string folder = folderSet(wrongRow ? other : own);
        if (folder.empty() || (wrongRow && packTaker(other, folder.c_str()) != own) ||
            !texturePackBeetleIn(folder.c_str(), inner, sizeof inner) || !settingsSetPath(nullptr, inner))
            return 0;
    }
    setGiven(false);
    if (!settingsSave()) { // where no setting is kept, every start would do it: nothing changes
        settingsUnset(GIVEN_KEY);
        return 0;
    }
    if (inner[0] != '\0') {
        textureFreezeAppearances(); // a kind nobody chose for follows a chosen pack: its filter would go
        settingsSet(own, inner);
        settingsUnset(keptKey(own).c_str());
        if (wrongRow) settingsUnset(other);
        packReload(own);
    }
    const std::string names = giveTo(BEETLE, UNFILTERED);
    *resolution = raiseResolution(BEETLE);
    setGiven(true); // last: a start cut short goes on with the rest at the next
    settingsSave();
    if (!names.empty())
        fprintf(stderr, "ui: the chosen Beetle PSX pack, once, for the pictures still on Original: %s\n",
                names.c_str());
    if (*resolution != 0) fprintf(stderr, "ui: Resolution from 1x to %dx, so the pack shows\n", *resolution);
    return !names.empty();
}
