// F1 > Language & text: the game's text (port/src/system/gametext.h, xg-htn.35.22):
// a source per category (dialogue, battle, menus, names and items), as the
// user chose: the disc's, the other release's (Japanese text on the US
// build, English on the JP build) or a text pack, with where it comes from;
// and packs made from the player's discs, to read, edit and use.

#include <algorithm>
#include <string>
#include <vector>
#include <stdio.h>
#include <string.h>

#include "imgui.h"
#include "wrapped.h"
#include "l10n.h"
#include "menu.h"
#include "options.h"
#include "skin.h"

extern "C" {
#include "cd/movievideo.h"
#include "cd/regional.h"
#include "cd/verify.h"
#include "system/gamedata.h"
#include "system/gametext.h"
#include "system/netplay.h"
#include "system/secondtext.h"
#include "system/settings.h"
#include "system/uihooks.h"
}

namespace menu {

namespace {

struct Pack { std::string id, name; };
std::vector<Pack> packs;
bool packsRead;
char exportMessage[600];
bool exportFailed;
char imagePaths[2][1024];
bool imagePathsRead;

void readPacks() {
    packs.clear();
    gtVisitPacks([](void*, const char* id, const char* name) { packs.push_back({id, name}); }, nullptr);
    std::sort(packs.begin(), packs.end(), [](const Pack& a, const Pack& b) { return a.id < b.id; });
    packsRead = true;
}

const char* setting(const char* key) {
    const char* value = settingsGet(key);
    return value ? value : "";
}

struct ImagePair {
    std::string name, paths[2];
    int mask = 0;
};
std::vector<ImagePair> images;
char imageName[128];
char imageMessage[256];
bool imagesRead;

std::string imageKey(int slot, const char* field) {
    return "text_library_" + std::to_string(slot) + "_" + field;
}

int validDiscs(const ImagePair& pair) {
    int mask = 0;
    for (int i = 0; i < 2; ++i) {
        if (pair.paths[i].empty()) continue;
        char why[256];
        GtImage* image = gtImageOpen(pair.paths[i].c_str(), why, sizeof(why));
        if (gtImageDisc(image) == i + 1) mask |= 1 << i;
        gtImageClose(image);
    }
    return mask;
}

bool samePaths(const ImagePair& a, const ImagePair& b) {
    return a.paths[0] == b.paths[0] && a.paths[1] == b.paths[1];
}

ImagePair currentPair() {
    ImagePair pair{tr("Text image"), {setting("text_image1"), setting("text_image2")}};
    const auto& path = pair.paths[0].empty() ? pair.paths[1] : pair.paths[0];
    if (!path.empty()) pair.name += " (" + path.substr(path.find_last_of("/\\") + 1) + ")";
    return pair;
}

void readImages() {
    images.clear();
    auto current = currentPair();
    for (int slot = 0; ; ++slot) {
        std::string name = setting(imageKey(slot, "name").c_str());
        if (name.empty()) break;
        ImagePair pair{name, {setting(imageKey(slot, "disc1").c_str()), setting(imageKey(slot, "disc2").c_str())}};
        pair.mask = validDiscs(pair);
        images.push_back(pair);
    }
    if (std::none_of(images.begin(), images.end(), [&](const ImagePair& p) { return samePaths(p, current); })) {
        current.mask = validDiscs(current);
        if (current.mask) images.push_back(current);
    }
    imagesRead = true;
}

// A name as settings.ini will give it back (settings.c trim): saved with the spaces at its ends it would be another
// name after a restart, and one of spaces only would be empty, which ends the list.
std::string trimmed(const std::string& name) {
    const size_t first = name.find_first_not_of(" \t\r");
    if (first == std::string::npos) return "";
    return name.substr(first, name.find_last_not_of(" \t\r") + 1 - first);
}

// A named pair of text images saved (the same name: updated), each given disc checked first: false, and
// why in `message`, when one does not read as its disc.
bool saveImages(const char* name, const char* disc1, const char* disc2, char* message, size_t size) {
    ImagePair pair{trimmed(name), {disc1, disc2}};
    pair.mask = validDiscs(pair);
    for (int i = 0; i < 2; i++) {
        if (!pair.paths[i].empty() && !(pair.mask & (1 << i))) {
            snprintf(message, size, tr("Check the path for Disc %d."), i + 1);
            return false;
        }
    }
    if (!pair.mask || pair.name.empty()) return false;
    int slot = 0;
    for (;; ++slot) {
        const char* saved = setting(imageKey(slot, "name").c_str());
        if (!*saved || pair.name == saved) break;
    }
    settingsSet(imageKey(slot, "name").c_str(), pair.name.c_str());
    settingsSet(imageKey(slot, "disc1").c_str(), disc1);
    settingsSet(imageKey(slot, "disc2").c_str(), disc2);
    settingsSave();
    imagesRead = false;
    return true;
}

void rememberImages() {
    imageMessage[0] = '\0';
    for (auto& path : imagePaths) makeWhole(path, sizeof path); // (typed, not used yet)
    if (saveImages(imageName, imagePaths[0], imagePaths[1], imageMessage, sizeof(imageMessage)))
        snprintf(imageMessage, sizeof(imageMessage), "%s", tr("Saved to Language."));
}

// The other release's discs (a bit each) the setup wizard can count on: nothing is in the drive yet, so
// those beside the starting image rather than beside the running one (gameTextOtherDiscs), as the game
// will find them when it starts (system/gametext.c otherImage).
int otherDiscsBeside(const char* startingImage) {
    const char* region = gameTextOtherRegion();
    int mask = 0;
    for (int d = 1; d <= 2; d++) {
        char key[32], path[4096], why[256];
        snprintf(key, sizeof key, "text_other_disc%d", d);
        const char* set = settingsGet(key);
        CdImageInfo info;
        bool found = set && *set && cdVerifyImage(set, &info, why, sizeof why) && !strcmp(info.region, region) &&
                     info.disc == d;
        if (!found && !strcmp(region, "JP")) found = regionalSourceFoundBeside(d, startingImage) != 0;
        else if (!found) found = startingImage[0] && cdFindImageBeside(startingImage, region, d, path, sizeof path);
        if (found) mask |= 1 << (d - 1);
    }
    return mask;
}

// A translation's language (its caption track's code) by its own name, as Interface language and Caption language
// list it ("Deutsch"); the translation's name (`mod`) for a language the menu has no catalog in.
std::string translationLanguage(const std::string& code, const std::string& mod) {
    if (code == "en") return tr("English");
    for (int i = 0; i < l10nLanguageCount(); i++)
        if (code == l10nLanguageCode(i)) return l10nLanguageName(i);
    return mod;
}

// The disc's own text, by its language: a translation's when its discs start the game (or are chosen to, in the
// setup wizard: `startingImage`), else the release's (`release`).
std::string discTextName(const char* startingImage, const char* release) {
    if (startingImage != nullptr) {
        static std::string path, code, mod;
        if (path != startingImage) {
            path = startingImage;
            CdImageInfo info;
            char why[256];
            bool known = cdVerifyImage(startingImage, &info, why, sizeof why) && info.mod != nullptr &&
                         info.language != nullptr;
            code = known ? info.language : "";
            mod = known ? info.mod : "";
        }
        return code.empty() ? release : translationLanguage(code, mod);
    }
    const PortDataReport* r = portDataReport();
    return r->language[0] && r->mod[0] ? translationLanguage(r->language, r->mod) : release;
}

std::string labelled(std::string name, int mask) {
    if (mask == 1) name += tr(" (Disc 1 only)");
    if (mask == 2) name += tr(" (Disc 2 only)");
    return name;
}

void useImages(const ImagePair& pair) {
    settingsSet("text_image1", pair.paths[0].c_str());
    settingsSet("text_image2", pair.paths[1].c_str());
    imagePathsRead = false;
    gameTextImageChanged();
}

std::string languageName(int source, const std::string& native, const char* other, const ImagePair& current) {
    if (source == GT_SOURCE_DISC) return native;
    if (source == GT_SOURCE_OTHER) return other;
    if (source == GT_SOURCE_IMAGE) {
        for (const auto& p : images) if (samePaths(p, current)) return p.name;
        return current.name;
    }
    if (source == GT_SOURCE_PACK) {
        const char* id = gameTextPack(GT_DIALOGUE);
        for (const auto& p : packs) if (p.id == id) return p.name;
        return id;
    }
    return tr("Custom");
}

// In the setup wizard (`startingImage`: the image the game will start from) the row has no keys, the other
// release is offered when its discs are beside that image, and so are the translations `found` in the disc
// folder and Another translation... (`*entering`).
void languageSelector(const char* startingImage = nullptr, const std::vector<FoundTranslation>* found = nullptr,
                      bool* entering = nullptr) {
    const bool wizard = startingImage != nullptr;
    if (!opt::row("Game text language", wizard ? nullptr : "text_dialogue text_battle text_menus text_names", opt::SIMPLE))
        return;
    const bool us = !strcmp(gameTextOtherRegion(), "JP");
    const std::string nativeName = discTextName(startingImage, us ? tr("English") : tr("Japanese"));
    const char* native = nativeName.c_str();
    const char* other = us ? tr("Japanese") : tr("English");
    // (The movies' voices and subtitles have rows of their own: they make no Custom of the text here.)
    const int source = gameTextWholeSource();
    auto current = currentPair();
    if (source == GT_SOURCE_IMAGE && !imagesRead && !opt::indexing()) readImages();
    std::string selected = languageName(source, nativeName, other, current);
    if (entering != nullptr && *entering) selected = tr("Another translation...");
    for (const char* name : {native, other}) opt::offers(name);
    for (const auto& p : images) opt::offers(p.name.c_str());
    for (const auto& p : packs) opt::offers(p.name.c_str());
    if (skin::beginCombo("##game-language", selected.c_str())) {
        static int otherMask;
        if (ImGui::IsWindowAppearing() || !imagesRead) {
            readPacks();
            readImages();
            otherMask = wizard ? otherDiscsBeside(startingImage) : gameTextOtherDiscs();
        }
        const bool another = entering != nullptr && *entering;
        auto option = [&](const char* label, bool now) {
            const bool active = now && !another;
            bool picked = skin::comboItem(label, active);
            if (active) ImGui::SetItemDefaultFocus();
            if (picked && entering != nullptr) *entering = false;
            return picked && !(wizard && now); // (there the one in use, chosen again, leaves the movies' row as it is)
        };
        if (option(native, source == GT_SOURCE_DISC)) gameTextSetLanguage(GT_SOURCE_DISC, nullptr);
        if (otherMask && option(labelled(other, otherMask).c_str(), source == GT_SOURCE_OTHER))
            gameTextSetLanguage(GT_SOURCE_OTHER, nullptr);
        ImGui::PushID("images");
        for (size_t i = 0; i < images.size(); ++i) {
            const auto& p = images[i];
            if (!p.mask) continue;
            ImGui::PushID((int)i);
            bool active = samePaths(current, p);
            if (option(labelled(p.name, p.mask).c_str(), source == GT_SOURCE_IMAGE && active)) {
                if (!active) useImages(p);
                else gameTextImageChanged();
                gameTextSetLanguage(GT_SOURCE_IMAGE, nullptr);
            }
            ImGui::PopID();
        }
        ImGui::PopID();
        for (const auto& p : packs) {
            ImGui::PushID(p.id.c_str());
            if (option(p.name.c_str(), source == GT_SOURCE_PACK && p.id == gameTextPack(GT_DIALOGUE)))
                gameTextSetLanguage(GT_SOURCE_PACK, p.id.c_str());
            ImGui::PopID();
        }
        // The setup wizard's: translations found in the disc folder and not saved yet (chosen: saved under their
        // name and used), and Another translation..., whose images the wizard asks for.
        ImGui::PushID("found");
        for (size_t i = 0; found != nullptr && i < found->size(); ++i) {
            const FoundTranslation& f = (*found)[i];
            ImagePair pair{f.name, {f.paths[0], f.paths[1]}};
            if (std::any_of(images.begin(), images.end(), [&](const ImagePair& p) { return samePaths(p, pair); }))
                continue;
            ImGui::PushID((int)i);
            char why[256];
            if (option(f.name.c_str(), false))
                gameTextUseTranslation(f.name.c_str(), f.paths[0].c_str(), f.paths[1].c_str(), why, sizeof why);
            ImGui::PopID();
        }
        ImGui::PopID();
        if (entering != nullptr && skin::comboItem(tr("Another translation..."), another)) *entering = true;
        skin::endCombo();
    }
    if (!wizard)
        hint("Changes dialogue, menus, names, battle labels and movie subtitles together. Reopen the game menu or enter a new battle to refresh its labels.");
    else if (us)
        hint("The language of the game's dialogue, menus, names, battle labels and movie subtitles. Japanese is offered "
             "once your Japanese discs are in the disc folder.");
    else
        hint("The language of the game's dialogue, menus, names, battle labels and movie subtitles. English is offered "
             "once your US discs are in the disc folder.");
    if (wizard)
        hint("A translation whose discs are in the disc folder is listed by name. Another translation... takes its "
             "images from elsewhere.");
    if (source == GT_SOURCE_IMAGE && movieVideoSource(gtCurrentDisc()) != nullptr &&
        (movieVideoProbe(current.paths[0].c_str()) == 1 || movieVideoProbe(current.paths[1].c_str()) == 1))
        hint("The movies play from these images, with the subtitles the patch put in the picture.");
    else if (source > GT_SOURCE_DISC && !regionalSubtitlesEnabled() && gameTextLanguage() == source)
        hint("This source has no separate movie subtitle track.");
    if (source == GT_SOURCE_OTHER && regionalSubtitlesEnabled() == 2)
        hint("Movie subtitles use the translation of the Japanese dialogue, in the caption language.");
}

// Only in F1. The game's dialogue can be set separately from its menus.
// There is just one pair of text images, shared by all the categories.
void secondLanguageSelector() {
    if (!opt::settingRow("text_second")) return;
    const std::string saved = setting("text_second");
    const bool imageFree = secondTextImageFree();
    const bool same = !saved.empty() && gameTextSourceIs(GT_DIALOGUE, saved.c_str());
    const bool inUse = saved == "image" && !imageFree;
    static int otherMask, lastFrame = -2;
    auto refresh = [&] {
        readPacks();
        readImages();
        otherMask = gameTextOtherDiscs();
        secondTextRefresh();
        if (saved == "image" && imageFree) gameTextImageChanged(); // a missing file may be back
    };
    if (!opt::indexing()) {
        int frame = ImGui::GetFrameCount();
        if (!imagesRead || frame > lastFrame + 1) refresh();
        lastFrame = frame;
    }

    const bool us = !strcmp(gameTextOtherRegion(), "JP");
    const std::string disc = discTextName(nullptr, us ? tr("English") : tr("Japanese"));
    const char* other = us ? tr("Japanese") : tr("English");
    const auto current = currentPair();
    std::string name = saved;
    bool here = false;
    if (saved == "disc") {
        name = disc;
        here = true;
    } else if (saved == "other") {
        name = other;
        here = otherMask != 0;
    } else if (saved == "image") {
        name = current.name;
        for (const auto& p : images) if (samePaths(p, current)) {
            name = p.name;
            here = p.mask != 0;
        }
    } else if (saved.compare(0, 5, "pack:") == 0) {
        name = saved.substr(5);
        for (const auto& p : packs) if (p.id == name) {
            name = p.name;
            here = true;
            break;
        }
    }
    const bool on = here && !same && !inUse;

    const bool open = skin::beginCombo("##text_second", on ? name.c_str() : tr("Off"));
    if (open && ImGui::IsWindowAppearing()) refresh();
    int count = 0;
    auto option = [&](const std::string& label, const std::string& value, const ImagePair* pair = nullptr) {
        if (!value.empty() && gameTextSourceIs(GT_DIALOGUE, value.c_str())) return;
        opt::offers(label.c_str());
        int id = count++;
        if (!open) return;
        ImGui::PushID(id);
        bool active = on ? saved == value && (!pair || samePaths(*pair, current)) : value.empty();
        if (skin::comboItem(label.c_str(), active)) {
            if (pair) useImages(*pair);
            settingsSet("text_second", value.c_str());
            settingsSave();
        }
        if (active) ImGui::SetItemDefaultFocus();
        ImGui::PopID();
    };
    option(tr("Off"), "");
    option(disc, "disc");
    if (otherMask) option(labelled(other, otherMask), "other");
    if (imageFree) {
        for (const auto& p : images) if (p.mask) option(labelled(p.name, p.mask), "image", &p);
    }
    for (const auto& p : packs) option(p.name, "pack:" + p.id);
    if (open) skin::endCombo();
    if (same) hint("The game already shows dialogue in this language.");
    else if (inUse) hint("The game already uses the text images.");
    else if (!saved.empty() && !here) hint("%s is missing. Your choice is saved.", name.c_str());
    if (count == 1 && !opt::indexing())
        hint("There is no second language on this device yet: add the other release's disc image or a text pack.");
    const auto secondKeys = controlKeysText("text_second_key", "text_second_button", "T", 0x0002, true);
    const auto swapKeys = controlKeysText("text_swap_key", "text_swap_button", "Ctrl+T", CONTROL_SWAP, true);
    if (!secondKeys.empty())
        hint("While somebody speaks, in a room or in a battle, or a place's name shows on the world map, hold %s: "
             "the window shows the same line in this language. Let go, and the game's own is back. The game waits "
             "meanwhile, and long lines turn their pages by themselves.",
             secondKeys.c_str());
    if (!swapKeys.empty())
        hint("Press %s to swap the two languages. The game saves the change. Press again to swap back.",
             swapKeys.c_str());
    hint("It needs the other release's disc image, a text image or a text pack.");
    if (netplayActive()) hint("Not in an online session's window.");
    overrideNote("text_second");
}

// A saved translation's movies against the release's: 1 subtitled (they
// differ), 0 the same, -1 still being compared (cd/movievideo.h).
int pairMovies(const ImagePair& pair) {
    int a = movieVideoProbe(pair.paths[0].c_str()), b = movieVideoProbe(pair.paths[1].c_str());
    return a == 1 || b == 1 ? 1 : a < 0 || b < 0 ? -1 : 0;
}

// The movies' video comes from `pair`: whose paths the setting names.
bool moviesFrom(const ImagePair& pair) {
    for (int d = 1; d <= 2; d++) {
        const char* p = movieVideoSource(d);
        if (p != nullptr && pair.paths[d - 1] == p) return true;
    }
    return false;
}

} // namespace

// Name the dialogue even on Custom. Leave the release names for
// presentNoticeValue to translate: the bitmap font needs the English label.
extern "C" void uiTextLanguageName(char* out, int size) {
    const int source = gameTextSource(GT_DIALOGUE);
    if (source == GT_SOURCE_IMAGE && !imagesRead) readImages();
    if (source == GT_SOURCE_PACK && !packsRead) readPacks();
    const bool us = !strcmp(gameTextOtherRegion(), "JP");
    const auto native = discTextName(nullptr, us ? N_("English") : N_("Japanese"));
    const auto name = languageName(source, native, us ? N_("Japanese") : N_("English"), currentPair());
    snprintf(out, size, "%s", name.c_str());
}

// What the Subtitles row below shows, for the section list: no translation is opened but the one the movies come from.
std::string subtitlesInUse() {
    const int captions = regionalSubtitlesEnabled();
    if (captions == REGIONAL_PACK_SUBTITLES && gameTextPackHasMovies()) return tr("Text pack");
    if ((captions == 1 || captions == 2) && regionalCaptionsAvailable())
        return tr(captions == 1 ? N_("US dialogue") : N_("Japanese translation"));
    if (captions == 0 && (movieVideoProbe(movieVideoSource(1)) == 1 || movieVideoProbe(movieVideoSource(2)) == 1)) {
        std::string from = moviesFrom(currentPair()) ? currentPair().name : "";
        for (int slot = 0; setting(imageKey(slot, "name").c_str())[0] != '\0'; ++slot) {
            ImagePair pair{setting(imageKey(slot, "name").c_str()),
                           {setting(imageKey(slot, "disc1").c_str()), setting(imageKey(slot, "disc2").c_str())}};
            if (moviesFrom(pair)) from = pair.name;
        }
        if (!from.empty()) return from + tr(" (in the picture)");
    }
    return tr("Off");
}

void subtitleTrackRow() {
    if (!opt::settingRow("cutscene_subtitles", "movie_video movie_image1 movie_image2")) return;
    const bool captionText = regionalCaptionsAvailable() != 0;
    const bool packText = gameTextPackHasMovies() != 0;
    if (!imagesRead && !opt::indexing()) readImages();
    struct Item { std::string label; int track, pair; };
    std::vector<Item> items{{tr("Off"), 0, -1}};
    if (captionText) {
        items.push_back({tr("US dialogue"), 1, -1});
        items.push_back({tr("Japanese translation"), 2, -1});
    }
    if (packText) items.push_back({tr("Text pack"), REGIONAL_PACK_SUBTITLES, -1});
    bool checking = false;
    for (size_t i = 0; i < images.size() && (!opt::indexing() || opt::reading()); ++i) {
        if (!images[i].mask) continue;
        int movies = pairMovies(images[i]);
        if (movies < 0) checking = true;
        if (movies == 1) items.push_back({images[i].name + tr(" (in the picture)"), 0, (int)i});
    }
    const int captions = regionalSubtitlesEnabled();
    size_t shown = 0;
    for (size_t k = 0; k < items.size(); ++k) {
        const Item& it = items[k];
        if (captions ? it.pair < 0 && it.track == captions : it.pair >= 0 && moviesFrom(images[it.pair])) shown = k;
    }
    auto imageMovies = [] { return movieVideoSource(1) != nullptr || movieVideoSource(2) != nullptr; };
    ImGui::BeginDisabled(items.size() < 2 && !captions && !imageMovies());
    if (skin::beginCombo("##subtitles", items[shown].label.c_str())) {
        for (size_t k = 0; k < items.size(); ++k) {
            ImGui::PushID((int)k);
            const Item& it = items[k];
            const bool off = it.pair < 0 && it.track == 0;
            // Off is also shown when no item matches (a pack's track without
            // its pack, movies from an image not listed): picked, it acts then too.
            if (skin::comboItem(it.label.c_str(), k == shown) && (k != shown || off)) {
                if (it.pair < 0) {
                    // A caption track plays over the original video. Off: the
                    // original too, unsubtitled; an image's movies show only
                    // once the captions are off, so they are asked for after.
                    regionalSetSubtitles(it.track);
                    if (off && imageMovies()) movieVideoSetMode(MOVIE_VIDEO_ORIGINAL);
                } else {
                    const ImagePair& p = images[it.pair];
                    regionalSetSubtitles(0);
                    if (gameTextSource(GT_DIALOGUE) == GT_SOURCE_IMAGE && samePaths(p, currentPair()))
                        movieVideoSetMode(MOVIE_VIDEO_LANGUAGE);
                    else
                        movieVideoSetImages(p.paths[0].c_str(), p.paths[1].c_str());
                }
            }
            if (k == shown) ImGui::SetItemDefaultFocus();
            ImGui::PopID();
        }
        skin::endCombo();
    }
    ImGui::EndDisabled();
    if (items[shown].pair >= 0) {
        hint("The movies play from this translation's patched images: its subtitles are in the picture.");
        if (regionalMovieEnabled())
            hint("With Japanese cutscene audio, subtitles timed to the English voices can come a little early or late; "
                 "a patch made for the Japanese audio matches it.");
    } else if (packText) {
        hint("Text pack uses the movie captions supplied by the active dialogue pack.");
    } else if (captionText) {
        hint("Independent of audio language. Uses the in-game dialogue font.");
    } else if (items.size() < 2) {
        hint("Choose a text pack with movie captions to subtitle cutscenes in this build.");
    }
    if (checking) hint("Checking the saved translations' movies for subtitles...");
    overrideNote("cutscene_subtitles");
}

void captionLanguageRow(bool wizard) {
    const int count = regionalCaptionLanguageCount();
    if (count == 0 || !(wizard ? opt::row("Caption language") : opt::settingRow("cutscene_caption_language"))) return;
    // The translated tracks by their names in the interface's catalogs.
    auto name = [](const char* code) -> std::string {
        if (!strcmp(code, "en")) return "English";
        for (int i = 0; i < l10nLanguageCount(); i++)
            if (!strcmp(l10nLanguageCode(i), code)) return l10nLanguageName(i);
        return code;
    };
    const char* now = regionalCaptionLanguage();
    std::string preview = !strcmp(now, "auto") ? tr("Interface language") : name(now);
    for (const char* value : {N_("Interface language"), "English"}) opt::offers(value);
    for (int i = 0; opt::indexing() && i < count; i++) opt::offers(name(regionalCaptionLanguageCode(i)).c_str());
    if (skin::beginCombo("##captionlanguage", preview.c_str())) {
        const char* chosen = nullptr;
        auto option = [&](const char* label, const char* code) {
            const bool selected = !strcmp(now, code);
            if (skin::comboItem(label, selected)) chosen = code;
            if (selected) ImGui::SetItemDefaultFocus();
        };
        option(tr("Interface language"), "auto");
        option("English", "en");
        for (int i = 0; i < count; i++) {
            const char* code = regionalCaptionLanguageCode(i);
            ImGui::PushID(i);
            option(name(code).c_str(), code);
            ImGui::PopID();
        }
        skin::endCombo();
        if (chosen) regionalSetCaptionLanguage(chosen);
    }
    hint("The Japanese translation track's language, its sound captions and song lyrics included. Interface "
         "language follows F1's language, English where there is no translated track.");
    overrideNote("cutscene_caption_language");
}

void gameTextLanguageRow() {
    if (!packsRead && !opt::previewing()) readPacks();
    languageSelector();
    secondLanguageSelector();
}

void gameTextLanguageRow(const char* startingImage, const std::vector<FoundTranslation>& found, bool* entering) {
    if (!packsRead) readPacks();
    languageSelector(startingImage, &found, entering);
}

bool gameTextUseTranslation(const char* name, const char* disc1, const char* disc2, char* message, size_t size) {
    if (!saveImages(name, disc1, disc2, message, size)) return false;
    settingsSet("text_image1", disc1);
    settingsSet("text_image2", disc2);
    imagePathsRead = false;
    gameTextImageChanged();
    gameTextSetLanguage(GT_SOURCE_IMAGE, nullptr);
    return true;
}

void gameTextRows() {
    // Each category's setting (text_<gameTextCategoryKey>), in GT_* order: the options table has them.
    static const char* const sourceKeys[GT_CATEGORIES] = {"text_dialogue", "text_battle", "text_menus", "text_names"};
    if (!packsRead && !opt::previewing()) readPacks();
    opt::group(N_("Individual text settings"), opt::COLLAPSED | opt::NO_MAIN);
    static const char* const sourceHints[GT_CATEGORIES] = {
        N_("Which words the dialogue in fields and on the world map uses: this disc's, the other release's, a text "
           "image's or a pack's."),
        N_("Which words battles use: this disc's, the other release's, a text image's or a pack's."),
        N_("Which words the game's menus use: this disc's, the other release's, a text image's or a pack's."),
        N_("Which words names, items and abilities use: this disc's, the other release's, a text image's or a pack's."),
    };
    // The other release's language, in this menu's.
    const char* other = !strcmp(gameTextOtherRegion(), "JP") ? tr("Japanese") : tr("English");
    for (int c = 0; c < GT_CATEGORIES; c++) {
        // Disc, the other release, the text image, then the packs; -1: a pack not in the list (its folder is gone).
        int source = gameTextSource(c), now = 0;
        if (source == GT_SOURCE_OTHER) now = 1;
        if (source == GT_SOURCE_IMAGE) now = 2;
        if (source == GT_SOURCE_PACK) now = -1;
        for (int p = 0; p < (int)packs.size() && source == GT_SOURCE_PACK; p++) {
            if (!strcmp(packs[p].id.c_str(), gameTextPack(c))) now = 3 + p;
        }
        if (!opt::settingRow(sourceKeys[c])) {
            // Its pictures' row alone: a search finds it, a collapsed group counts it when changed.
            if (now != 0 && gameTextHasPictures(c)) {
                opt::specRow(c == GT_BATTLE ? "text_battle_pictures" : "text_menus_pictures");
            }
            continue;
        }
        ImGui::PushID(c);
        ImGui::PushID("gametext");
        const char* preview = now < 0 ? gameTextPack(c) : now == 0 ? tr("Disc") : now == 1 ? other
                              : now == 2 ? tr("Text image") : packs[now - 3].name.c_str();
        if (skin::beginCombo("##source", preview)) {
            for (int i = 0; i < 3 + (int)packs.size(); i++) {
                const char* name = i == 0 ? tr("Disc") : i == 1 ? other : i == 2 ? tr("Text image") : packs[i - 3].name.c_str();
                ImGui::PushID(i);
                if (skin::comboItem(name, now == i) && i != now) {
                    if (i == 0) gameTextSetSource(c, GT_SOURCE_DISC, nullptr);
                    else if (i == 1) gameTextSetSource(c, GT_SOURCE_OTHER, nullptr);
                    else if (i == 2) gameTextSetSource(c, GT_SOURCE_IMAGE, nullptr);
                    else gameTextSetSource(c, GT_SOURCE_PACK, packs[i - 3].id.c_str());
                    now = i;
                }
                if (now == i) ImGui::SetItemDefaultFocus();
                ImGui::PopID();
            }
            skin::endCombo();
        }
        ImGui::PopID();
        ImGui::PopID();
        hint("%s", tr(sourceHints[c]));
        if (now != 0) {
            hint("%s", gameTextStatus(c));
            int given = 0, kept = 0;
            gameTextCounts(c, &given, &kept);
            if (given + kept > 0) hint("Since chosen: %d texts from it, %d kept the disc's.", given, kept);
            GtLayout layout;
            if (gameTextPackLayout(c, &layout)) {
                /* the pack's opt-ins (its pack.ini): the game's own look without them */
                if (layout.proportional) hint("The pack prints its text with proportional glyphs.");
                if (layout.windows == GT_WINDOWS_PACK) hint("The pack gives the dialogue windows' sizes.");
                if (layout.windows == GT_WINDOWS_GROW) hint("The dialogue windows grow to fit the pack's text.");
            }
        }
        hint("A text that does not fit (a few fields' scripts differ between the releases) keeps the disc's. Applies to "
             "texts shown from now on.");
        hint("The other release's discs: text_other_disc1 and 2 in settings.ini, the Japanese discs of Audio (US "
             "build), or images beside the game's.");
        overrideNote(sourceKeys[c]);
        // The category's pictures with text (the menus' and the battles'): the options table's row.
        if (now != 0 && gameTextHasPictures(c)) {
            opt::specRow(c == GT_BATTLE ? "text_battle_pictures" : "text_menus_pictures");
        }
    }

    // The text images: a translation patch the player applied to their own
    // image, read for its text only (system/gametext.h).
    opt::group(N_("Translation sources"), opt::COLLAPSED | opt::NO_MAIN | opt::COUNT_FILES);
    opt::setPathCols(opt::pathCols(nullptr, {N_("Use")}));
    if (opt::settingRow("text_image1", "text_image2")) {
    if (!imagePathsRead) {
        for (int d = 0; d < 2; d++) {
            char key[32];
            snprintf(key, sizeof key, "text_image%d", d + 1);
            const char* v = settingsGet(key);
            snprintf(imagePaths[d], sizeof imagePaths[d], "%s", v ? v : "");
        }
        imagePathsRead = true;
    }
    opt::stackIfTooWide({tr("Use"), tr("Remember these images")});
    char discLabels[2][32];
    float prefixW = 0.0f;
    for (int d = 0; d < 2; d++) {
        snprintf(discLabels[d], sizeof discLabels[d], tr("Disc %d"), d + 1);
        prefixW = std::max(prefixW, ImGui::CalcTextSize(discLabels[d]).x);
    }
    for (int d = 0; d < 2; d++) {
        ImGui::PushID(100 + d);
        const opt::PathLineResult line = opt::pathLine("##textimage", imagePaths[d], sizeof imagePaths[d],
                                                       ImGuiInputTextFlags_EnterReturnsTrue, nullptr, false, N_("Use"),
                                                       nullptr, false, false, discLabels[d], prefixW);
        if (line.enter || line.use) {
            makeWhole(imagePaths[d], sizeof imagePaths[d]);
            ImagePair typed;
            typed.paths[d] = imagePaths[d];
            if (typed.paths[d].empty() || validDiscs(typed)) { // (empty: the setting is cleared)
                char key[32];
                snprintf(key, sizeof key, "text_image%d", d + 1);
                settingsSet(key, imagePaths[d]);
                settingsSave();
                gameTextImageChanged();
                imagesRead = false;
                imageMessage[0] = '\0';
            } else {
                snprintf(imageMessage, sizeof(imageMessage), tr("Check the path for Disc %d."), d + 1);
            }
        }
        ImGui::PopID();
    }
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##translation-name", tr("Translation name"), imageName, sizeof(imageName));
    if (opt::actionRow({{tr("Remember these images"), !imageName[0] || (!imagePaths[0][0] && !imagePaths[1][0])}}) == 0)
        rememberImages();
    if (imageMessage[0]) wrappedText("%s", imageMessage);
    hint("Use the same name to update a saved pair. You can also save a single disc.");
    hint("A translation patch (PPF, xdelta...) applied to your own image: the game keeps running from your verified "
         "image; the patched one is only read for its text, window sizes and font, chosen as Text image in "
         "Language & text > Individual text settings. A patch's own code (a variable-width font, other window sizes) "
         "does not apply. Texts and fields the patch changed beyond text keep the disc's.");
    hint("The patched image's word pictures are used too while Battle pictures with text and Menu pictures with text "
         "are on.");
    overrideNote("text_image1");
    overrideNote("text_image2");
    } // Text images

    if (!opt::row("Text packs")) return;
    const char* const packButtons[3] = {
        tr("Make a pack of this release's text"),
        tr("Make a pack of the other release's text"),
        tr("Make a pack of the text image's text"),
    };
    opt::stackIfTooWide({packButtons[0], packButtons[1], packButtons[2]});
    for (int kind = 0; kind < 3; ++kind) {
        if (opt::actionRow({{packButtons[kind]}}) == 0) {
            char id[64];
            exportFailed = !gameTextExportPack(kind, id, sizeof id, exportMessage, sizeof exportMessage);
            readPacks();
        }
    }
    if (exportMessage[0] != '\0') {
        ImGui::PushStyleColor(ImGuiCol_Text, exportFailed ? skin::textError : skin::textGood);
        wrappedText("%s", exportMessage);
        ImGui::PopStyleColor();
    }
    hint("A pack is the game's text as UTF-8 files (field.txt, kernel.txt, menu.txt, battle.txt, world.txt) in %s, "
         "made from your own discs for your own use: edit it, then choose it in Language & text > Individual text "
         "settings. Tags such as <wait> and <name 0> stand for the game's codes; <g:N> for a glyph with no known "
         "character.",
         gtPackDir() != nullptr ? gtPackDir() : tr("the save folder's packs folder"));
    hint("A pack of the text image's text keeps the patch's font (font.bin; font.png shows its glyphs, font.map "
         "their characters): glyphs the patch added are <g:N> until font.map gives them a character. The pack is "
         "yours to edit; the image is no longer needed.");
    hint("A pack of this release's text has its word pictures too (pictures/, a PNG for each in its own size and "
         "colours): draw over them in the same places, then turn on Battle pictures with text and Menu pictures with "
         "text.");
}

// Names as the player spells them (system/gametext.h "names"; xg-1p6wc, xg-c8cch): a preset for every name, then
// each one (the options table's name_<key> rows), its drop-down previewing each spelling: the disc's, the original
// English release's, the Japanese release's (in its letters), the player's own (written on the name entry screen,
// name_entry.cpp). Every spelling is read off the discs: a choice shows only with the discs it is read from.
void nameRows() {
    const int disc = gameTextNamesRelease();
    if (!opt::previewing()) opt::nameLabelsRefresh();
    opt::group(N_("Names"), opt::SIMPLE_GROUP);
    if (disc < 0) {
        hint("This disc uses its own names.");
        return;
    }
    static std::string keys; // every name's: the preset row's changed marker and Reset
    if (keys.empty()) {
        for (int i = 0; i < gtNamesCount(); i++) {
            if (i > 0) keys += ' ';
            keys += "name_";
            keys += gtNameKey(i);
        }
    }
    const int all = gtNamesAll();
    // (The section list asks for another release's discs only when every name is that release's.)
    const bool english = (!opt::previewing() || all == GT_NAME_ORIGINAL) && gtNamesOffered(GT_NAME_ORIGINAL) != 0;
    const bool japanese = (!opt::previewing() || all == GT_NAME_JAPANESE) && gtNamesOffered(GT_NAME_JAPANESE) != 0;
    const char* preset = all == -1 ? N_("Custom") : english && all == GT_NAME_ORIGINAL ? N_("English names")
                         : japanese && all == GT_NAME_JAPANESE ? N_("Japanese names") : N_("Disc");
    opt::mainValue(tr(preset), keys.c_str());
    if (opt::row(N_("Names preset"), keys.c_str())) {
        const char* presets[3] = {N_("Disc")};
        int presetChoice[3] = {GT_NAME_DISC}, count = 1;
        if (english) presets[count] = N_("English names"), presetChoice[count++] = GT_NAME_ORIGINAL;
        if (japanese) presets[count] = N_("Japanese names"), presetChoice[count++] = GT_NAME_JAPANESE;
        int now = all == -1 ? -1 : 0; // each its own: Custom; one not offered here: the disc's
        for (int k = 1; k < count; k++) {
            if (presetChoice[k] == all) now = k;
        }
        const int chosen = opt::listChoice("##names_preset", presets, count, now);
        if (chosen != now && chosen >= 0) gtNamesSetAll(presetChoice[chosen]);
        hint("Each name as the disc spells it, as the original English release or the Japanese release does (read "
             "from those discs), or as you spell it yourself. Start from a preset, then change any name on its own row.");
        if (english) hint("English: this disc's script with the original English release's names.");
        else if (disc != GT_RELEASE_US) hint("English names: with the original US discs in the disc folder.");
        hint("Applies to text shown from now on. A dialogue window widens for a longer name.");
        if (japanese)
            hint("Japanese: each name as the Japanese release spells it, in its own letters, read from your Japanese "
                 "discs (Audio > Japanese audio).");
        else if (disc != GT_RELEASE_JP) hint("Japanese names: with your Japanese discs (Audio > Japanese audio).");
        hint("Custom: a spelling of your own, written on the game's name entry screen.");
    }
    static const struct {
        int group;
        const char* heading;
    } groups[] = {{GT_NAMES_PARTY, N_("Party members")}, {GT_NAMES_PEOPLE, N_("People")},
                  {GT_NAMES_PLACES, N_("Places")}, {GT_NAMES_TERMS, N_("Groups and terms")},
                  {GT_NAMES_GEARS, N_("Gears and monsters")}};
    for (const auto& group : groups) {
        const bool party = group.group == GT_NAMES_PARTY;
        if (opt::plain()) textLines(tr(group.heading)); // a line between the rows (hint() would be help text)
        for (int i = 0; i < gtNamesCount(); i++) {
            if (gtNameGroup(i) != group.group) continue;
            if (opt::previewing() && gtNameChoice(i) == GT_NAME_DISC) continue; // (only a changed one counts there)
            const char* discSpelling = gtNameSpelling(i, GT_NAME_DISC);
            if (!discSpelling[0]) continue; // not to be read off this disc: no row
            char key[48];
            snprintf(key, sizeof key, "name_%s", gtNameKey(i));
            if (!opt::settingRow(key)) continue; // the table's row (options.cpp): its label
            // Its values, each with the spelling it gives (the table's names are these in English); the original's
            // only where it differs from the disc's, each only with its discs.
            char disc[96], englishText[96], japaneseText[96], id[64];
            const char* englishSpelling = gtNameSpelling(i, GT_NAME_ORIGINAL);
            const char* japaneseSpelling = gtNameSpelling(i, GT_NAME_JAPANESE);
            const char* values[4];
            int choiceOf[4], count = 0;
            snprintf(disc, sizeof disc, tr("Disc (%s)"), discSpelling);
            values[count] = disc, choiceOf[count++] = GT_NAME_DISC;
            if (english && englishSpelling[0] && (party || strcmp(englishSpelling, discSpelling) != 0)) {
                snprintf(englishText, sizeof englishText, tr("English (%s)"), englishSpelling);
                values[count] = englishText, choiceOf[count++] = GT_NAME_ORIGINAL;
            }
            if (japanese && japaneseSpelling[0]) {
                snprintf(japaneseText, sizeof japaneseText, tr("Japanese (%s)"), japaneseSpelling);
                values[count] = japaneseText, choiceOf[count++] = GT_NAME_JAPANESE;
            }
            values[count] = N_("Custom"), choiceOf[count++] = GT_NAME_CUSTOM;
            const int now = gtNameChoice(i);
            int shown = 0; // a choice not offered here: the disc's (it stays saved for when its discs are there)
            for (int k = 1; k < count; k++) {
                if (choiceOf[k] == now) shown = k;
            }
            snprintf(id, sizeof id, "##%s", key);
            const int chosen = opt::listChoice(id, values, count, shown);
            // Custom opens the name entry; the choice is made once a spelling is written (not when it is left).
            if (chosen != shown && chosen >= 0) {
                if (choiceOf[chosen] == GT_NAME_CUSTOM) nameEntryOpen(i);
                else gtNameSetChoice(i, choiceOf[chosen]);
            }
            if (party) hint("Disc shows the name in your save. Changing the display here leaves your save untouched.");
            else hint("How the game's text spells this name.");
            hint("Custom: a spelling of your own, written on the game's name entry screen.");
            overrideNote(key);
            if (now != GT_NAME_CUSTOM) continue;
            // The spelling written: its row, its button the name entry again.
            snprintf(key, sizeof key, "name_%s_custom", gtNameKey(i));
            if (!opt::settingRow(key)) continue;
            const char* spelling = gtNameCustom(i);
            ImGui::PushID(i);
            if (opt::actionRow({{spelling[0] ? spelling : tr("Custom")}}) == 0) nameEntryOpen(i);
            ImGui::PopID();
            if (spelling[0] && gameTextFontSpells(spelling) == 0) {
                ImGui::PushStyleColor(ImGuiCol_Text, skin::textError);
                textLines(tr("The game's font has no letter for part of this spelling: the disc's spelling stays."));
                ImGui::PopStyleColor();
            }
            hint("Custom: a spelling of your own, written on the game's name entry screen.");
            if (party) hint("Up to 9 narrow or 6 wide characters.");
            overrideNote(key);
        }
    }
}

} // namespace menu
