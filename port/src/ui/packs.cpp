// F1 > Packs: the packs, each named by its settings key (texture_pack, sprite_packs, ...): the folder one is looked
// for in, its Off and On, and whether the game draws from it. For the rows of Pack folders (sections.cpp) and the
// libraries of For pack makers (diagnostics.cpp).

#include <SDL3/SDL.h>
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

// The kinds of picture, as Display > Textures and art lists them.
const struct {
    int kind;
    const char* name;
} pictures[] = {{PC_TEX_3D, N_("3D textures")},
                {PC_TEX_SPRITE, N_("Sprites")},
                {PC_TEX_HUD, N_("HUD")},
                {PC_TEX_BATTLE_HUD, N_("Battle HUD")},
                {PC_TEX_TEXT, N_("Text")},
                {PC_TEX_ICON, N_("Battle icons")},
                {PC_TEX_PORTRAIT, N_("Dialogue portraits")},
                {PC_TEX_MENU_PORTRAIT, N_("Menu portraits")},
                {PC_TEX_BATTLE_PORTRAIT, N_("Battle portraits")}};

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

// The kinds of picture Display > Textures and art gives the pack ("": none).
std::string usedFor(int pack) {
    TexturePackStats textures;
    texturePackStats(&textures);
    std::string names;
    for (const auto& picture : pictures) {
        const int kind = picture.kind, cel = textureCelScale(kind);
        const bool used = pack == TEXTURES    ? textureUsePack(kind) || (textures.glyphs && textureUseGlyphs(kind))
                          : pack == BEETLE    ? textureUsePack(kind) != 0
                          : pack == HUD       ? cel != 0 && textureCelCount(cel) > 0
                          : pack == PORTRAITS ? PC_TEX_IS_PORTRAIT(kind) && portraitPackClassEnabled(kind)
                          : pack == SPRITES   ? textureUseSpriteCel(kind) != 0
                                              : textureUseGlyphs(kind) != 0;
        if (used) names += (names.empty() ? "" : ", ") + std::string(tr(picture.name));
    }
    return names;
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

bool packUse(const char* key, const char* folder) {
    // Check first. Freezing appearances saves settings and needs the old folder.
    if (!settingsSetPath(nullptr, folder) || settingsPinned(key)) return false;
    const int pack = packOf(key);
    // A kind of picture nobody chose for follows a chosen pack: first each keeps the look it has now.
    if (pack == TEXTURES || pack == BEETLE) textureFreezeAppearances();
    if (folder[0] != '\0' && packDefaultFolder(key) != folder) settingsSet(key, folder);
    else settingsUnset(key);
    settingsUnset(keptKey(key).c_str());
    settingsSave();
    packReload(key);
    return true;
}

void packSwitch(const char* key, bool on) {
    const std::string kept = keptKey(key), folder = folderSet(on ? kept : key);
    settingsDescribe(kept.c_str(), (std::string(key) + "'s folder while it is none: On in the menu brings it back").c_str());
    if (on && folder.empty()) settingsUnset(key); // none was chosen: the one beside the executable
    else settingsSet(key, on ? folder.c_str() : "none");
    if (on || folder.empty()) settingsUnset(kept.c_str());
    else settingsSet(kept.c_str(), folder.c_str());
    settingsSave();
    packReload(key);
}

bool packUnused(const char* key) {
    const int pack = packOf(key);
    if (packFolder(key).empty() || !found(pack)) return false;
    if (pack == BEETLE) {
        for (const auto& picture : pictures)
            if (!textureUsePack(picture.kind)) return true;
        return false;
    }
    if (!usedFor(pack).empty()) return false;
    return pack != PORTRAITS || availablePortraitSets() == 1; // (which of several sets is the player's to say)
}

void packUseForAll(const char* key) {
    const int pack = packOf(key);
    const PortraitSet* only = nullptr;
    if (pack == PORTRAITS) availablePortraitSets(&only);
    if (pack == PORTRAITS && only == nullptr) return;
    // (A copy: choosing a set reads the folder again.)
    const std::string set = pack == PORTRAITS ? only->id : PORTRAIT_TEXTURE_PACK;
    for (const auto& picture : pictures) {
        const int kind = picture.kind;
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
        }
    }
    if (pack == BEETLE && found(TEXTURES)) texturePackBeetleSetFirst(1);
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
    }
    hint(chosen ? "Now: %s" : "Now: %s (the default).", folder.c_str());
}

} // namespace menu
