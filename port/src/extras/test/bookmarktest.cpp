#include "bookmarks.h"
#include "bookmark_path.h"
#include "bookmark_words.h"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <cstdlib>
#include <chrono>
#include <cstring>
using namespace extras;
static int checks;
static void check(bool ok, const char* name) { ++checks; if (!ok) { fprintf(stderr, "FAIL: %s\n", name); exit(1); } }
static Bookmark asset(int field = 120) {
    Bookmark b; b.label = "Bledavik"; b.image = "/user/disc.cue"; b.region = "US"; b.boot = "SLUS_006.64";
    b.disc = 1; b.fingerprint = UINT64_C(0xabcdef9876543210);
    b.target = {"maps", {{"image", b.image}, {"field", std::to_string(field)}, {"camera", "free"}, {"orbit", "35 -15 1500"}}};
    return b;
}
static void checkRename(const std::string& path) {
    Bookmarks store(path);
    std::string why;
    size_t index;
    const auto first = asset();
    auto second = asset(121);
    second.label = "Second field";
    check(store.put(first, index, why) && store.put(second, index, why) && index == 1, "two bookmarks for rename");

    BookmarkEdit edit;
    edit.open(store.items()[0]);
    check(edit.name == first.label, "open with saved name");
    strcpy(edit.name, "Draft");
    edit.open(store.items()[0]);
    check(!strcmp(edit.name, "Draft"), "redraw preserves draft");
    edit.close();
    edit.open(store.items()[0]);
    check(edit.name == first.label, "Back without Apply reloads saved name on reopening");

    edit.name[0] = '\0';
    check(!store.rename(0, edit.name, why), "refuse empty draft");
    edit.open(store.items()[0]);
    check(!edit.name[0] && store.items()[0].label == first.label, "refused draft stays editable");
    const char* label = "Caf\xc3\xa9";
    strcpy(edit.name, label);
    check(store.rename(0, edit.name, why), "apply corrected UTF-8 draft");
    edit.close();
    Bookmarks reloaded(path);
    check(reloaded.load(why) && reloaded.items().size() == 2 && reloaded.items()[0].label == label &&
          reloaded.items()[0].key() == first.key(), "UTF-8 rename persists under the same key");
    edit.open(reloaded.items()[0]);
    check(!strcmp(edit.name, label), "reopen with applied UTF-8 name");

    check(reloaded.erase(0, why) && reloaded.items().size() == 1, "delete first bookmark");
    edit.close();
    edit.open(reloaded.items()[0]);
    check(edit.name == second.label, "remaining bookmark opens with its own name at row zero");
}
int main() {
    auto root = std::filesystem::temp_directory_path() / ("xg-bookmarktest-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    auto file = root / "settings.ini.bookmarks";
    Bookmarks store(file.string()); std::string why; size_t index = 999;
    check(store.load(why) && store.items().empty(), "missing file");
    Bookmark b = asset(); check(store.put(b, index, why) && index == 0, "first save creates parent");
    Bookmarks again(file.string()); check(again.load(why) && again.items().size() == 1, "restart persistence");
    check(again.items()[0].fingerprint == b.fingerprint && again.items()[0].target.commands[3].argument == "35 -15 1500", "owned metadata");
    auto alias = b; alias.image = "/user/disc.bin"; alias.target.commands[0].argument = alias.image;
    check(alias.key() == b.key(), "cue/bin locator independent key");
    alias.label = "Renamed"; check(store.put(alias, index, why) && index == 0 && store.items().size() == 1, "deduplicate location");
    auto jp = b; jp.region = "JP"; jp.boot = "SLPS_011.60";
    check(jp.key() != b.key() && store.put(jp, index, why) && index == 1, "regional source identity");
    auto other = b; other.fingerprint++; check(other.key() != b.key(), "table fingerprint identity");
    std::vector<uint32_t> pixels(bookmarkWidth * bookmarkHeight, 0xff123456);
    check(store.picture(0, pixels, why), "write bounded cache");
    std::vector<uint32_t> loaded; const Bookmarks& reader = store;
    check(reader.picture(0, loaded) && loaded == pixels, "RGBA channels round trip");
    check(store.rename(0, "A label with UTF-8: \xc3\xa9", why), "rename");
    check(store.relocate(0, "/new location/disc.cue", why), "relocate");
    check(reader.picture(0, loaded) && loaded == pixels, "relocate retains preview");
    check(!store.rename(0, "", why) && !store.rename(0, std::string(161, 'x'), why), "label bounds");
    for (const auto& cmd : std::vector<ViewerCommand>{{"export", "png"}, {"follow", "archive"}, {"field", "-1"},
            {"field", "730"}, {"worldcam", "nan 0 1"}, {"orbit", "1 2 inf"}, {"target", "1 2 3 extra"}}) {
        auto bad = b; bad.target.commands.push_back(cmd); check(!validBookmark(bad), "reject unsafe command / range");
    }
    auto bad = b; bad.target.commands[0].argument = "other.cue"; check(!validBookmark(bad), "source mismatch");
    bad = b; bad.label = "bad\nlabel"; check(!validBookmark(bad), "reject controls");
    bad = b; bad.target.viewer = "unknown"; check(!validBookmark(bad), "unsupported selector family");
    auto fx = b; fx.target.viewer = "battlefx";
    fx.target.commands = {{"image", b.image}, {"source", "abilities"}, {"item", "10"}, {"anim", "0"}, {"seek", "60"}, {"followbounds", "on"}, {"pause", ""}};
    check(validBookmark(fx), "battle effects bookmark");
    fx.target.commands.back() = {"seek", "1200"}; check(validBookmark(fx), "long model spell bookmark");
    fx.target.commands.back() = {"seek", "10001"}; check(!validBookmark(fx), "battle effects timeline bound");
    fx.target.commands.back() = {"export", "png"}; check(!validBookmark(fx), "battle effects export is not a selector");
    auto battle = b; battle.target = {"battle", {{"image", b.image}, {"setup", "0 0 0 0 0"},
        {"move", "0 3 2 110 2 1"}, {"seek", "1200"}, {"pause", ""}}};
    check(validBookmark(battle), "native battle actor, arena and subprogram bookmark");
    battle.target.commands.back() = {"presentation", "3 0 1"};
    check(validBookmark(battle), "native scene-only bookmark retains presentation and acting enemy");
    for (const auto& c : std::vector<ViewerCommand>{{"setup", "11 0 0 0 0"}, {"setup", "0 75 0 0 0"},
            {"setup", "0 0 0 3 0"}, {"setup", "0 0 0 0 8"}, {"move", "11 3 2 110 0 1"},
            {"move", "0 3 7 110 0 1"}, {"move", "0 3 2 256 0 1"}, {"move", "0 3 2 110 64 1"},
            {"move", "0 3 2 110 0 2"}, {"presentation", "11 0 1"}, {"presentation", "3 11 1"},
            {"presentation", "3 0 2"}, {"presentation", "3 0 1 extra"},
            {"seek", std::to_string(battleFrames + 1)}, {"export", "png"}}) {
        battle.target.commands.back() = c; check(!validBookmark(battle), "reject invalid native battle selector");
    }
    // What the battle preview bookmarks (battle.cpp): a party command (kind 5), an enemy's turn
    // (kind 6, its index up to 255), a move played to the preview's last frame.
    for (const auto& c : std::vector<ViewerCommand>{{"move", "0 3 5 7 0 1"}, {"move", "3 0 6 255 0 1"},
            {"move", "10 10 2 255 63 1"}, {"seek", std::to_string(battleFrames)}}) {
        battle.target.commands.back() = c; check(validBookmark(battle), "native battle command, turn and frame bookmark");
    }
    auto sprite = b;
    sprite.target = {"sprites", {{"image", b.image}, {"source", "effects 6 14"}, {"anim", "0"},
                                 {"pause", ""}, {"loop", "0"}, {"step", "90"}}};
    Bookmarks spriteStore((root / "sprites").string());
    check(spriteStore.put(sprite, index, why), "save non-looping ability at a later effect tick");
    Bookmarks spriteReload((root / "sprites").string());
    check(spriteReload.load(why) && spriteReload.items()[0].target.commands[4].argument == "0" &&
          spriteReload.items()[0].target.commands[5].argument == "90", "restore ability loop setting before replay ticks");
    sprite.target.commands[4].argument = "1";
    check(validBookmark(sprite), "looping ability bookmark");
    sprite.target.commands[4].argument = "2";
    check(!validBookmark(sprite), "reject invalid loop setting");
    // Every source kind the sprite viewer bookmarks (sprites.cpp: its kinds' words).
    sprite.target.commands[4].argument = "0";
    for (const char* kind : spriteKindIds) {
        sprite.target.commands[1].argument = std::string(kind) + " 3 1";
        check(validBookmark(sprite), "sprite source kind bookmark");
    }
    for (const char* source : {"enemy 3 1", "world 15 0", "field2d 60 0"}) {
        sprite.target.commands[1].argument = source;
        check(spriteStore.put(sprite, index, why), "save enemy, world map and field scene sprite sources");
    }
    for (const char* source : {"ability 3 14", "enemies 3 1", "enemy 3", "enemy -1 0", "enemy 3 1 2"}) {
        sprite.target.commands[1].argument = source;
        check(!validBookmark(sprite), "reject unknown sprite source");
    }
    sprite.target.commands[1].argument = "effects 6 14";
    sprite.target.commands.push_back({"zoom", std::to_string(spriteZoomLeast)});
    check(validBookmark(sprite), "least sprite zoom");
    sprite.target.commands.back().argument = std::to_string(spriteZoomMost);
    check(validBookmark(sprite), "most sprite zoom");
    sprite.target.commands.back().argument = "0.005";
    check(!validBookmark(sprite), "reject sprite zoom below the least");
    sprite.target.commands.pop_back();
    bad = b; bad.target.commands.resize(33, {"field", "0"}); check(!validBookmark(bad), "command count bound");
    auto gallery = b; gallery.target = {"gallery", {{"image", b.image}, {"media", "120 42"}, {"hold", "10"}}};
    check(validBookmark(gallery), "source movie bookmark");
    gallery.target.commands = {{"image", b.image}, {"picture", "179"}, {"clut", "1"}, {"zero", "0"}};
    check(validBookmark(gallery), "picture settings bookmark");
    for (const auto& c : std::vector<ViewerCommand>{{"media", "730 1"}, {"media", "1 -1"}, {"media", "1 2 extra"},
            {"picture", "180"}, {"hold", "0"}, {"clip", "1 -1 3"}, {"clip", "1 0 0"}, {"start", ""}, {"wav", ""}, {"pause", ""}}) {
        gallery.target.commands = {{"image", b.image}, c}; check(!validBookmark(gallery), "reject unsafe gallery selector");
    }
    // One boolean everywhere (verbs.h parseBool): on/1/true/yes are on, off/0/false/no off, the rest refused.
    for (const char* word : {"on", "1", "true", "yes", "off", "0", "false", "no"}) {
        bool on = false, expect = word[0] == 'o' ? word[1] == 'n' : strchr("1ty", word[0]) != nullptr;
        check(parseBool(word, &on) && on == expect, "boolean words");
    }
    for (const char* word : {"", "2", "On", "enable", "off "}) {
        bool on = false; check(!parseBool(word, &on), "reject other boolean words");
    }
    sprite.target.commands[4].argument = "on"; check(validBookmark(sprite), "looping ability bookmark, as a word");
    sprite.target.commands[4].argument = "false"; check(validBookmark(sprite), "non-looping ability bookmark, as a word");
    sprite.target.commands[4].argument = "0";
    // A verb's argument read by its spec (verbs.h readArgs): fields, their fallbacks, words.
    Args a;
    check(readArgs(kept::maps::progress.args, "initial", a) && a.word[0] == 0, "a word in a number's place");
    check(readArgs(kept::maps::progress.args, "12", a) && a.word[0] == -1 && a.i() == 12, "a number");
    check(readArgs(verb::step.args, "", a) && a.given == 0 && a.i() == 1, "an optional field's fallback");
    check(readArgs(verb::focus.args, "off", a) && !a.on() && readArgs(verb::focus.args, "", a) && a.on(), "focus on or off");
    check(!readArgs(verb::focus.args, "maybe", a) && !readArgs(verb::info.args, "x", a), "refuse what a verb does not take");
    // Where a script may say more than a bookmark keeps (bookmark_words.h keptAs).
    auto map = b;
    map.target.commands.back() = {"progress", "initial"}; check(validBookmark(map), "map from a new game's start");
    map.target.commands.back() = {"progress", "game"}; check(!validBookmark(map), "a map never keeps the paused game's state");
    check(readArgs(kept::maps::progress.args, "game", a) && a.word[0] == 1, "a script may start from the paused game");
    map.target.commands.back() = {"worldtarget", "1 2"}; check(!validBookmark(map), "a bookmark keeps the whole target");
    auto music = b; music.target = {"jukebox", {{"image", b.image}, {"play", "#12"}, {"stop", ""}}};
    check(validBookmark(music), "a score by its number");
    for (const char* score : {"#128", "12", "Song of Ending", "#"}) {
        music.target.commands[1].argument = score; check(!validBookmark(music), "only a score's number is kept");
    }
    battle.target.commands = {{"image", b.image}, {"setup", "0 0 0"}};
    check(!validBookmark(battle), "a bookmark keeps the whole battle setup");
    check(readArgs(kept::battle::setup.args, "0 0 0", a) && a.given == 3 && a.i(4) == 0, "a script may leave its end out");
    auto model = b; model.target = {"models", {{"image", b.image}, {"source", "gears"}, {"item", "0"}, {"textures", "1"},
                                               {"edges", "off"}, {"light", "view"}, {"view", "10 20 1.5"}}};
    check(validBookmark(model), "model bookmark with booleans as words or digits");
    model.target.commands[3].argument = "maybe"; check(!validBookmark(model), "reject a word that is no boolean");
    std::ifstream input(file, std::ios::binary); std::vector<char> bytes((std::istreambuf_iterator<char>(input)), {}); input.close();
    auto malformed = [&](std::vector<char> data) {
        std::ofstream out(file, std::ios::binary | std::ios::trunc); out.write(data.data(), data.size()); out.close();
        check(!store.load(why) && store.items().size() == 2, "bad metadata preserves collection");
    };
    for (size_t length : {size_t(0), size_t(7), size_t(12), bytes.size() - 1}) malformed({bytes.begin(), bytes.begin() + length});
    auto data = bytes; data[7] = '2'; malformed(data);
    data = bytes; data.push_back('x'); malformed(data);
    data = bytes; data[8] = (char)255; malformed(data);
    data = bytes; data[12] = (char)255; data[13] = (char)255; malformed(data);
    malformed(std::vector<char>(1024 * 1024 + 1, 0));
    // Saving after a bad load is explicit; replacement is atomic and round-trips.
    check(store.rename(1, "Japan", why) && again.load(why) && again.items()[1].label == "Japan", "replace existing file");
    check(store.erase(0, why) && !reader.picture(1, loaded), "delete shifts indices safely");
    check(!store.erase(99, why) && !store.relocate(99, "x", why), "invalid indices");
    Bookmarks disabled; check(!disabled.put(b, index, why) && disabled.items().empty(), "settings none");
    auto blocker = root / "blocker"; std::ofstream(blocker) << "file";
    Bookmarks failure((blocker / "bookmarks").string());
    check(!failure.put(b, index, why) && failure.items().empty(), "write failure does not mutate memory");
    auto unicode = root / bookmarkPath("caf\xc3\xa9") / "bookmarks";
    auto native = unicode.u8string(); std::string utf8(reinterpret_cast<const char*>(native.data()), native.size());
    Bookmarks international(utf8);
    check(international.put(b, index, why) && international.rename(0, "updated", why), "UTF-8 file replacement");
    Bookmarks reload(utf8);
    check(reload.load(why) && reload.items()[0].label == "updated", "UTF-8 path read");
    check(international.picture(0, pixels, why) && international.erase(0, why), "UTF-8 preview write/delete");
    Bookmarks full((root / "full").string());
    for (size_t i = 0; i < Bookmarks::limit; ++i) check(full.put(asset((int)i), index, why), "bounded collection add");
    check(!full.put(asset(128), index, why) && full.items().size() == 128, "collection limit");
    check(full.rename(0, "still editable", why) && full.erase(0, why) && full.put(asset(128), index, why), "full collection recovery");
    checkRename((root / "rename").string());
    std::filesystem::remove_all(root);
    printf("bookmarks: %d checks passed\n", checks);
}
