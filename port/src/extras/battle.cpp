// The retail battle loader/renderers run in a private hardware world. The
// controls choose its actors and moves; they never touch the paused game.
#include "ui/l10n.h"
#include "ui/skin.h"
#include "ui/wrapped.h"
#include "viewer.h"
#include "replace.h"
#include "view.h"
#include "battle_clock.h"
#include "battle_list.h"
#include "battle_preview.h"
#include "battle_seek.h"
#include "battle_shown.h"
#include "gif_timing.h"
#include "battlefx_assets.h"
#include "entity_names.h"
#include "bookmark_source.h"
#include "bookmark_words.h"
#include "picker.h"
#include "export_provenance.h"
#include "raster.h"
#include "battle_moves.h"
#include "bestiary_data.h"
#include <algorithm>
#include <memory>
#include <optional>
#include <utility>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cstdarg>
extern "C" {
#include "cd/cd.h"
#include "sprites_enemy.h"
#include "sprites_game.h"
#include "tables.h"
#include "writers.h"
#include "wrap.h"
}
namespace {
using namespace extras;

// The packs a battle picture can show (the Enhanced look): the texture pack and the
// sprite library's cels, by content (none ships for battle yet: the note says so).
const unsigned battleLibraries = XG_REPLACE_PACK | XG_REPLACE_CELS;
constexpr int LIMIT = battleFrames; // bookmark_words.h, with the commands' other bounds
const char *const characters[] = {"Fei",      "Elly",    "Citan", "Bart",          "Billy",           "Rico",
                                  "Emeralda", "Chu-Chu", "Maria", "Citan (sword)", "Emeralda (adult)"};
struct Enemy {
    int set, entity;
    std::string label;
};
struct Move {
    int kind, id;
    std::string label;
    int program = 0;
    int category = M_RAW;
    bool gearTarget = false; // a Gear's deathblow or Infinity: the battle offers it against Gears only
};
struct MoveTiming {
    bool hasSequence = false;
    int sinceEnd = 0;
};
struct GifSave {
    XgBattlePreview *original = nullptr;
    int originalFrame = 0;
    MoveTiming originalTiming;
    XgGif *writer = nullptr;
    std::string path;
    std::vector<uint32_t> pixels;
    XgGifTiming timing{};
    int scale = 1, pictures = 0;
};
struct State {
    XgDisc *disc = nullptr;
    XgBattlePreview *preview = nullptr;
    std::unique_ptr<View> view{new View};
    std::vector<int> arenas;
    std::vector<Enemy> enemies;
    std::vector<Move> moves;
    std::optional<std::vector<int>> enemyRows;
    std::optional<std::vector<BattleMoveRow>> moveRows;
    std::vector<BattleAbility> abilities;
    std::vector<XgBattleTurn> turns; // the enemy's (kind 6 plays turns[id])
    int turnsFound = 0, turnsEvent = 0;
    BattleSetup choice{}, shown{}; // the lists' choice and the scene in preview
    bool firstTried = false, sceneAsked = false;
    int slot = 0, target = 3, selected = -1, frame = 0, group = BattleMoves;
    bool playing = false, full = false, allAbilities = false, enemyActs = false, audio = true;
    int speed = 2;
    bool repeat = false;
    BattleClock clock;
    MoveTiming timing;
    bool focused = false; // the focused view (viewer.h): the battle alone across the area
    int pictureSize = 0;
    GifSave gif;
    char filter[96]{}, enemyFilter[96]{};
};
State *S;
std::vector<uint8_t> read(int dir, int file) {
    return readDiscFile(S->disc, dir, file, 8 << 20);
}
void refresh() {
    if (!S->preview)
        return;
    S->view->show(xgBattlePreviewGpu(S->preview));
    int y = xgBattlePreviewScreenY(S->preview);
    S->view->setScene(0, y, 320, y + 224);
}
// The replay owns the current preview while saving. Keep the paused one
// so even a very late frame can be restored without replaying the move.
void stopGif() {
    auto &gif = S->gif;
    if (!gif.original) return;
    xgGifCancel(gif.writer); // null after close
    xgBattlePreviewDestroy(S->preview);
    S->preview = gif.original;
    S->frame = gif.originalFrame;
    S->timing = gif.originalTiming;
    gif = {};
    refresh();
}
void updateAudio() {
    xgBattlePreviewAudio(S->preview, S->playing && S->full && S->audio && S->speed == 2);
}
void pause() {
    stopGif();
    S->playing = false;
    S->clock = {};
    updateAudio();
}
std::string printed(const char *fmt, ...) {
    char text[160];
    va_list args;
    va_start(args, fmt);
    vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    return text;
}
std::string named(const char *withName, const char *numbered, const std::vector<std::string> &names, int i) {
    return i < int(names.size()) && !names[i].empty() ? printed(withName, names[i].c_str()) : printed(numbered, i + 1);
}
// A party member's or Gear's commands as its battle menus offer them
// (battle_moves.h): the entries it can ever learn, by the battle's names.
void partyMoves(const int info[8], const BattleNames &names) {
    int types[41], flags[41];
    int count = xgBattlePreviewCommands(S->preview, S->slot, types, flags);
    const XgBattleLearnable &learn = names.learn;
    if (!info[1]) {
        for (int e = 0; e < 7 && e < count; e++) {
            int place, cost = xgBattleAttackCost(e, &place);
            S->moves.push_back({5, e,
                                cost == 3 ? std::string(tr("Attack: 3 AP"))
                                          : printed(tr("Attack: %d AP, hit %d"), cost, place),
                                0, M_ATTACK});
        }
        for (int d = 0; d < learn.deathblows && 7 + d < count; d++)
            S->moves.push_back({5, 7 + d, named(tr("Deathblow: %s"), tr("Deathblow %d"), names.deathblows, d), 0,
                                M_DEATHBLOW});
        for (int n = 0; n < learn.ethers && 22 + n < count; n++)
            S->moves.push_back({5, 22 + n, named(tr("Ether: %s"), tr("Ether %d"), names.spells, n), 0, M_ETHER});
        return;
    }
    // an entry plays the Gear's program of its attack type: one this Gear has
    for (int e = 0; e < count; e++)
        if ((types[e] & 0xFF) >= info[2])
            types[e] = -1;
    auto plays = [&](int e) { return e < count && types[e] >= 0; };
    for (int level = 0; level < 3 && 15 + level < count; level++) {
        if (plays(level))
            S->moves.push_back({5, level, printed(tr("Attack: level %d"), level + 1), 0, M_ATTACK});
        if (plays(15 + level))
            S->moves.push_back({5, 15 + level, printed(tr("Attack: level %d, target on foot"), level + 1), 0, M_ATTACK});
    }
    std::vector<std::string> gearMoves(names.gearMoves.begin() + std::min<size_t>(3, names.gearMoves.size()),
                                       names.gearMoves.end());
    // Combos against Gears only (updateGearDeathblowComboInput: a target on
    // foot gets the plain attack; their programs wait for a Gear's answer)
    for (int i = 0; i < learn.gearDeathblows && 3 + i < count; i++)
        if (plays(3 + i))
            S->moves.push_back(
                {5, 3 + i, named(tr("Deathblow: %s"), tr("Deathblow %d"), gearMoves, i), 0, M_DEATHBLOW, true});
    std::vector<std::string> infinity(gearMoves.begin() + std::min<size_t>(9, gearMoves.size()), gearMoves.end());
    for (int i = 0; i < 3 && 12 + i < count; i++)
        if (plays(12 + i) && (types[12 + i] & 0xFF) >= 0x44 && (types[12 + i] & 0xFF) <= 0x46)
            S->moves.push_back(
                {5, 12 + i, named(tr("Infinity: %s"), tr("Infinity %d"), infinity, i), 0, M_INFINITY, true});
    // the Gear's Ethers: its table's leading named entries (battle_moves.h),
    // none for a pilot who learns none (Maria: the JP Gear 17/18 tables hold
    // placeholder names there)
    for (int n = 0; learn.gearEthers && n < 16 && 21 + n < count && types[21 + n] &&
                    n < int(names.gearEthersUsed.size()) && names.gearEthersUsed[n];
         n++)
        if (plays(21 + n))
            S->moves.push_back({5, 21 + n, named(tr("Ether: %s"), tr("Ether %d"), names.gearEthers, n), 0, M_ETHER});
    for (int n = 0; n < 4 && 37 + n < count; n++)
        if (plays(37 + n) && (types[37 + n] & 0xFF) >= 0x47 && (types[37 + n] & 0xFF) <= 0x4A &&
            n < int(names.gearSpecialsUsed.size()) && names.gearSpecialsUsed[n])
            S->moves.push_back({5, 37 + n, named(tr("Special: %s"), tr("Special %d"), names.gearSpecials, n), 0, M_SPECIAL});
}
// The enemy's turns as its scripts queue them (battle_moves.h). A Gear's
// turn plays programs of its own table: one the table lacks comes from its
// battle event's extra file (the last bosses), which this scene has not run.
// A Gear's turns are played against a party Gear, as its battles have it.
void enemyMoves(const int info[8]) {
    int size = 0, entry = xgDiscFileEntry(S->disc, 0x0D, 2 + 2 * S->shown.enemySet);
    uint8_t *set = entry >= 0 ? xgDiscReadEntry(S->disc, entry, &size) : nullptr;
    S->turns.assign(battleMoveIds, XgBattleTurn{}); // a turn's move id is its index
    int n = xgBattleTurns(set, size, S->shown.enemy, S->turns.data(), int(S->turns.size()), &S->turnsFound);
    free(set);
    S->turns.resize(std::max(0, n));
    for (int i = 0; i < int(S->turns.size()); i++) {
        const XgBattleTurn &t = S->turns[i];
        bool event = false;
        for (int k = 0; k < t.count && info[1]; k++)
            event |= (t.actions[k][0] == XG_ACT_ATTACK && t.actions[k][2] >= info[2]) ||
                     (t.actions[k][0] == XG_ACT_ANIMATION && t.actions[k][4] >= info[2]);
        if (event) { // listed nowhere; its index stays (bookmarks, the bestiary)
            S->turnsEvent++;
            continue;
        }
        char name[64] = "";
        if (t.nameIndex >= 0)
            xgBeastSetString(S->disc, S->shown.enemySet, t.nameIndex, name, sizeof(name));
        std::string steps;
        for (int k = 0; k < t.count; k++) {
            const uint8_t *a = t.actions[k];
            std::string step = a[0] == XG_ACT_MOVE && !(a[4] | a[5]) ? std::string(tr("approach"))
                               : a[0] == XG_ACT_ATTACK                ? printed(tr("attack %d"), a[2])
                               : a[0] == XG_ACT_ABILITY ? printed(tr("ability %d"), (a[4] | a[5] << 8) & 0x1FF)
                               : a[0] == XG_ACT_ANIMATION ? printed(tr("animation %d"), a[4])
                                                          : std::string();
            if (!step.empty())
                steps += (steps.empty() ? "" : ", ") + step;
        }
        std::string label = *name && !strchr(name, '"') ? std::string(name) : printed(tr("Turn %d"), i + 1);
        label += " (" + steps + ")";
        if (t.script == 2)
            label = printed(tr("%s, when attacked"), label.c_str());
        else if (t.script == 3)
            label = printed(tr("%s, after the party's turn"), label.c_str());
        S->moves.push_back({6, i, label, 0, M_TURN, info[1] != 0});
    }
}
void clearCatalog() {
    S->moveRows.reset();
    S->moves.clear();
    S->turns.clear();
    S->turnsFound = S->turnsEvent = 0;
    S->selected = -1;
}
void catalog() {
    stopGif();
    clearCatalog();
    int info[8];
    if (!xgBattlePreviewInfo(S->preview, S->slot, info))
        return;
    char label[96];
    BattleNames names;
    if (S->slot < 3) {
        names = battleNames(S->disc, S->shown.character, info[6], info[1] ? info[7] : -1);
        partyMoves(info, names);
    } else
        enemyMoves(info);
    // Poses and Gear programs; those the battle plays itself are named
    // (b_800B7C28.c: a Gear's turn starts with 0x1A and walks with 2, an
    // enemy Gear's ends with 0x1B, 0xFE returns with 4, cancelJumpAnim
    // 0x1F; a party sprite returns with 4, casts with 0x11 (0x1C for its
    // deathblow abilities), counters with 0x1B), and a Gear's command
    // programs by their command's name.
    std::vector<Move> poses;
    int types[41], flags[41], count = info[1] && S->slot < 3 ? xgBattlePreviewCommands(S->preview, S->slot, types, flags) : 0;
    for (int id = 0; id < info[2]; id++) {
        snprintf(label, sizeof(label), info[1] ? tr("Gear move %02d") : tr("Pose %02d"), id);
        std::string text = label;
        const char *role = nullptr;
        if (info[1])
            role = id == 2 ? tr("approach") : id == 4 ? tr("return") : id == 0x1A ? tr("turn start")
                   : id == 0x1B ? tr("turn end") : id == 0x1F ? tr("cancel") : nullptr;
        else if (S->slot < 3)
            role = id == 4 ? tr("return") : id == 0x11 ? tr("Ether casting") : id == 0x1B ? tr("counterattack")
                   : id == 0x1C ? tr("deathblow casting") : nullptr;
        if (role)
            text += std::string(": ") + role;
        else
            for (const auto &m : S->moves)
                if (m.kind == 5 && m.id < count && (types[m.id] & 0xFF) == id) {
                    text += " (" + m.label + ")";
                    break;
                }
        poses.push_back({info[1] ? 3 : S->slot >= 3 ? 4 : 0, id, text, 0, M_POSE});
    }
    // Every animation of the party member's special file and of the ability
    // banks (the ones its moves pick are named above).
    if (S->slot < 3 && !info[1]) {
        for (int id = 0; id < 14; id++) {
            snprintf(label, sizeof(label), tr("Special %02d"), id);
            std::string name =
                id >= 7 && id - 7 < int(names.deathblows.size()) ? names.deathblows[id - 7] : "";
            S->moves.push_back({1, id, name.empty() ? label : name, 0, M_RAW});
        }
        for (const auto &ability : S->abilities) {
            if (!S->allAbilities && (ability.id < info[4] || ability.id >= info[5] + 16))
                continue;
            for (int program = 0; program < ability.programs; program++) {
                auto text = ability.name;
                if (ability.programs > 1)
                    text += " / " + std::to_string(program + 1);
                S->moves.push_back({2, ability.id, std::move(text), program, M_RAW});
            }
        }
    }
    S->moves.insert(S->moves.end(), poses.begin(), poses.end());
}
void chooseEnemy(const Enemy &enemy) {
    S->choice.enemySet = enemy.set;
    S->choice.enemy = enemy.entity;
    S->choice.enemyLabel = enemy.label;
}
enum class Load { Requested, FirstDraw };
bool build(Load load = Load::Requested) {
    // Count a request even when the creation fails before there is a preview.
    if (load == Load::FirstDraw)
        S->firstTried = true;
    else
        S->sceneAsked = true;
    pause();
    XgBattlePreview *preview = nullptr;
    if (!battleLoad(S->choice, S->shown, [&](const BattleSetup &s) {
            preview = xgBattlePreviewCreate(S->disc, s.character, s.arena, s.enemySet, s.gear, s.enemy);
            return preview != nullptr;
        })) {
        battleLoadFailed(S->preview != nullptr, S->shown, S->choice);
        error("This arena or actor combination could not load");
        return false;
    }
    xgBattlePreviewDestroy(S->preview);
    S->preview = preview;
    xgBattlePreviewPresentation(S->preview, S->slot, S->full);
    S->frame = 0;
    catalog();
    refresh();
    return true;
}
// Start a move on the current scene: a turn (kind 6) runs its actions, the
// target mask of each the target, or the enemy itself when its scripts aim
// it at an enemy slot.
bool startNative(int kind, int id, int program) {
    auto move = std::find_if(S->moves.begin(), S->moves.end(), [&](const Move &m) {
        return m.kind == kind && m.id == id && m.program == program;
    });
    int target[8];
    if (move != S->moves.end() && move->gearTarget &&
        !(xgBattlePreviewInfo(S->preview, S->target, target) && target[1])) {
        if (kind == 6)
            error("A Gear's turn is played against a Gear: choose Gear or Omnigear for the party");
        else
            error("This Gear move is used against Gears: choose a Gear enemy");
        return false;
    }
    if (kind != 6)
        return xgBattlePreviewPlay(S->preview, S->slot, S->target, kind, id, program, S->full);
    if (id < 0 || id >= int(S->turns.size()))
        return false;
    if (move == S->moves.end()) {
        error("This turn plays programs its battle event loads: the scene cannot show it");
        return false;
    }
    const XgBattleTurn &t = S->turns[id];
    uint8_t actions[XG_TURN_ACTIONS][8];
    for (int k = 0; k < t.count; k++) {
        memcpy(actions[k], t.actions[k], 8);
        int mask = actions[k][6] | actions[k][7] << 8;
        mask = !(t.variable[k] & 0xC0) && mask && !(mask & 7) ? 1 << S->slot : 1 << S->target;
        actions[k][6] = uint8_t(mask);
        actions[k][7] = uint8_t(mask >> 8);
    }
    return xgBattlePreviewTurn(S->preview, S->slot, S->target, actions[0], t.count, S->full);
}
bool start(int kind, int id, int program) {
    bool started = startNative(kind, id, program);
    // Sample before the first tick, even for a scripted move or a seek.
    // A pose with no sequence cannot have ended.
    S->timing = {started && xgBattlePreviewActive(S->preview), 0};
    return started;
}
bool play(int index) {
    stopGif();
    if (index < 0 || index >= int(S->moves.size()))
        return false;
    Move move = S->moves[index];
    // Recreate the native world: no unfinished effect task, camera move,
    // damage state or sound from the last choice can leak into this one.
    if (!build())
        return false;
    auto found = std::find_if(S->moves.begin(), S->moves.end(), [&](const Move &m) {
        return m.kind == move.kind && m.id == move.id && m.program == move.program;
    });
    if (found == S->moves.end())
        return false;
    if (!start(move.kind, move.id, move.program)) {
        if (!found->gearTarget)
            error("Move %d could not start with these actors", move.id);
        return false;
    }
    S->selected = int(found - S->moves.begin());
    S->frame = 0;
    S->clock = {};
    return true;
}
bool canRepeat() {
    return S->repeat && S->selected >= 0 && S->timing.hasSequence && !xgBattlePreviewFailed(S->preview);
}
void step(int ticks) {
    if (!S->preview)
        return;
    ticks = std::clamp(ticks, 0, LIMIT - S->frame);
    if (ticks) {
        S->timing.sinceEnd = 0;
        xgBattlePreviewStep(S->preview, ticks);
        S->frame += ticks;
        refresh();
        if (xgBattlePreviewFailed(S->preview)) {
            pause();
            error("Move exceeded the preview limits");
        }
    }
    // Only an ended sequence can hold its last picture at the limit.
    // A paused export finishes on its own last picture.
    if (S->frame == LIMIT && S->playing && (!canRepeat() || xgBattlePreviewActive(S->preview)))
        pause();
}
// Restart, the slider and the seek verb: whether the move, or the scene without
// one, started again. The steps to the frame can still end in a failed preview.
bool seek(int frame) {
    int index = S->selected;
    pause();
    return battleSeek(index, frame, play, [] { return build(); }, step);
}
// Play or Pause pressed. A preview with no tick left starts over (xg-er1pm);
// one that cannot stays paused, with the error of its load on the status line.
void toggle() {
    stopGif();
    if (!S->preview && !build())
        return;
    switch (battlePress(S->playing, S->frame, LIMIT, xgBattlePreviewFailed(S->preview))) {
    case XG_PLAY_PAUSE:
        pause();
        return;
    case XG_PLAY_RESTART:
        if (!seek(0))
            return;
        break;
    default:
        break;
    }
    S->playing = true;
    S->clock = {};
    updateAudio();
}
void advance(double seconds) {
    double tickRate = xgSpriteTickRate(2);
    int ticks = battleClockSteps(S->clock, seconds, tickRate, S->speed);
    int hold = int(tickRate / 2 + 0.5);
    while (ticks > 0 && S->playing) {
        if (!canRepeat()) {
            step(ticks);
            return;
        }
        // Check before each tick so a batch crossing the end holds the
        // final picture and counts only the ticks after the sequence.
        bool active = xgBattlePreviewActive(S->preview);
        if (active)
            step(1);
        else
            ++S->timing.sinceEnd;
        if (battleRepeatNow(S->repeat, S->playing, active, S->timing.sinceEnd, hold)) {
            BattleClock clock = S->clock;
            if (!seek(0) || xgBattlePreviewFailed(S->preview)) return;
            toggle();
            S->clock = clock;
        }
        --ticks;
    }
}
bool background(int delta) {
    stopGif();
    auto i = std::find(S->arenas.begin(), S->arenas.end(), S->choice.arena);
    if (i == S->arenas.end() || S->arenas.empty())
        return false;
    int index = int(i - S->arenas.begin());
    int selected = S->selected, frame = S->frame;
    bool playing = S->playing;
    S->choice.arena = S->arenas[xgWrapStep(index, delta, int(S->arenas.size()))];
    if (selected >= 0) {
        if (!play(selected))
            return false;
        step(frame);
    } else if (!build())
        return false;
    if (playing)
        toggle();
    return true;
}
bool image(const char *path) {
    stopGif();
    const char *why = nullptr;
    XgDisc *d = xgDiscOpen(path, &why);
    if (!d) {
        error("%s", why ? why : "Cannot read disc");
        return false;
    }
    pause();
    xgBattlePreviewDestroy(S->preview);
    S->preview = nullptr;
    S->shown = {};
    S->firstTried = S->sceneAsked = false;
    xgDiscClose(S->disc);
    S->disc = d;
    S->enemyRows.reset();
    S->enemyFilter[0] = 0;
    S->enemies.clear();
    S->arenas.clear();
    clearCatalog();
    S->abilities = battleAbilities(d);
    for (int arena = 0; arena < battleArenas; arena++) {
        auto bytes = read(0x0F, 6 + 2 * arena);
        if (bytes.size() >= 24 && bytes[0] == 5)
            S->arenas.push_back(arena);
    }
    EntityNames names(d);
    for (int set = 0; 3 + 2 * set <= xgDiscDirFiles(d, 0x0D); set++) {
        auto bytes = read(0x0D, 3 + 2 * set);
        for (int entity = 0; entity < xgEnemySpriteCount(bytes.data(), int(bytes.size())); entity++) {
            XgEnemySprite sprite;
            int kind = xgEnemySpriteGet(bytes.data(), int(bytes.size()), entity, &sprite);
            if (!kind)
                continue;
            char label[192];
            std::string name = names.enemy(set, entity);
            snprintf(label, sizeof(label), "set %03d / %d", set, entity);
            S->enemies.push_back({set, entity, entityLabel(name, label) + (kind < 0 ? tr(" (Gear)") : "")});
        }
    }
    S->choice.arena = S->arenas.empty() ? 0 : S->arenas.front();
    chooseEnemy(S->enemies.empty() ? Enemy{} : S->enemies.front());
    return true;
}
void rasterPicture(std::vector<uint32_t> &pixels, int scale) {
    pixels.resize(320 * 224 * scale * scale);
    xgVgpuRaster(xgBattlePreviewGpu(S->preview), 0, xgBattlePreviewScreenY(S->preview), 320, 224, 1,
                 0xFF000000, pixels.data());
    if (scale == 2) {
        // Expand backwards in place so every source pixel becomes an exact 2 x 2 block.
        for (int y = 223; y >= 0; y--) {
            for (int x = 319; x >= 0; x--) {
                uint32_t colour = pixels[y * 320 + x];
                int at = 2 * (y * 640 + x);
                pixels[at] = pixels[at + 1] = pixels[at + 640] = pixels[at + 641] = colour;
            }
        }
    }
}
std::string picturePath(int gifScale) {
    const Move *move = S->selected >= 0 ? &S->moves[S->selected] : nullptr;
    std::string file = xgDiscRegion(S->disc) + std::to_string(xgDiscNumber(S->disc)) + "/battle/" +
                       battlePictureName(S->shown, S->slot, S->target, S->full, move ? move->kind : -1,
                                         move ? move->id : 0, move ? move->program : 0, S->frame, gifScale);
    return exportPath(file.c_str());
}
bool recordPicture(const std::string &path) {
    const Move *move = S->selected >= 0 ? &S->moves[S->selected] : nullptr;
    std::vector<ExportSource> sources{exportSource(S->disc, 0x0F, 6 + 2 * S->shown.arena, "arena"),
                                      exportSource(S->disc, 0x0D, 3 + 2 * S->shown.enemySet, "enemy bank")};
    int info[8];
    if (S->slot < 3 && xgBattlePreviewInfo(S->preview, S->slot, info) && !info[1]) {
        sources.push_back(exportSource(S->disc, 0x2D, info[3] - 17, "normal party sprites"));
        if (move) {
            if (move->kind == 1)
                sources.push_back(exportSource(S->disc, 0x2D, info[3], "party specials"));
            if (move->kind == 2) {
                sources.push_back(exportSource(S->disc, 0x0E, 0x22 + 2 * move->id, "ability controller"));
                sources.push_back(exportSource(S->disc, 0x0E, 0x23 + 2 * move->id, "ability texture"));
            }
        }
    }
    ExportSelection selection{{"actor", std::to_string(S->shown.character)}, {"move", std::to_string(S->selected)}};
    if (S->gif.original) {
        selection.emplace_back("scale", std::to_string(S->gif.scale));
        selection.emplace_back("hundredths", std::to_string(S->gif.timing.elapsed));
    } else {
        selection.emplace_back("frame", std::to_string(S->frame));
    }
    selection.emplace_back("presentation", S->full ? "battle" : "actor");
    return recordExport(path, "battle", std::move(sources), std::move(selection));
}
void exportPng() {
    stopGif();
    if (!S->preview) return;
    std::vector<uint32_t> pixels;
    rasterPicture(pixels, 1);
    auto path = picturePath(0);
    if (!xgPngWrite(path.c_str(), pixels.data(), 320, 224))
        error("%s", xgWriterError());
    else if (recordPicture(path))
        status("Saved a frame from the Attack viewer: %s", path.c_str());
}
bool canSaveGif() {
    return S->preview && S->selected >= 0 && S->selected < int(S->moves.size()) &&
           !xgBattlePreviewFailed(S->preview);
}
bool startGif() {
    pause();
    if (!canSaveGif()) return false;
    // seek calls play and build. Detach the paused preview before build
    // destroys its predecessor and arm the save only after their pauses.
    XgBattlePreview *original = std::exchange(S->preview, nullptr);
    int frame = S->frame, selected = S->selected;
    MoveTiming timing = S->timing;
    bool started = seek(0) && !xgBattlePreviewFailed(S->preview);
    auto &gif = S->gif;
    gif.original = original;
    gif.originalFrame = frame;
    gif.originalTiming = timing;
    if (!started) {
        stopGif();
        catalog();
        if (selected < int(S->moves.size())) S->selected = selected;
        return false;
    }
    gif.scale = S->pictureSize + 1;
    gif.path = picturePath(gif.scale);
    gif.timing = xgGifTiming(xgSpriteTickRate(2));
    gif.writer = xgGifCreate(gif.path.c_str(), 320 * gif.scale, 224 * gif.scale);
    if (!gif.writer) {
        error("%s", xgWriterError());
        stopGif();
        return false;
    }
    return true;
}
bool savePictures() {
    auto &gif = S->gif;
    for (int i = 0; i < 2; i++) {
        int delay = xgGifDelay(&gif.timing, xgBattlePreviewActive(S->preview), S->frame >= LIMIT);
        rasterPicture(gif.pixels, gif.scale);
        if (!xgGifAdd(gif.writer, gif.pixels.data(), delay)) {
            error("%s", xgWriterError());
            stopGif();
            return false;
        }
        gif.pictures++;
        if (gif.timing.done) {
            bool ok = xgGifClose(std::exchange(gif.writer, nullptr));
            if (!ok)
                error("%s", xgWriterError());
            else if (recordPicture(gif.path))
                status("Exported %s", gif.path.c_str());
            stopGif();
            return ok;
        }
        step(gif.timing.ticks);
        if (!gif.writer) return false; // a failed preview called pause()
    }
    return true;
}
void opened() {
    S = new State;
    S->view->setInteractive(false);
    S->view->setWholeFit(false); // a battle screen: fills the focused view
    std::vector<std::string> paths; // disc 1's first
    for (XgDisc* d : openDriveDiscs()) {
        paths.push_back(xgDiscPath(d));
        xgDiscClose(d);
    }
    for (const std::string& p : paths)
        if (image(p.c_str())) return;
}
void closed() {
    pause();
    xgBattlePreviewDestroy(S->preview);
    xgDiscClose(S->disc);
    delete S;
    S = nullptr;
}
void battleOptions();
void setFocused(bool on);
void focusedView(const Area& a);

// A confirmation can retry the same actor or form after a failed load.
template <size_t N> bool actorChoice(const char *id, int &current, const char *const (&names)[N]) {
    bool chosen = false;
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo(id, names[current])) {
        for (int i = 0; i < int(N); i++) {
            if (ImGui::Selectable(names[i], current == i)) {
                current = i;
                chosen = true;
            }
            if (current == i)
                ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    return chosen;
}

// Navigation in an open combo only moves focus. Report the choice after EndCombo.
bool sceneChoices(int order) {
    auto &choice = S->choice;
    bool chosen = actorChoice("##actor", choice.character, characters);
    const char *forms[] = {tr("Character"), tr("Gear"), tr("Omnigear")};
    if (chosen && choice.character == 7)
        choice.gear = 0;
    ImGui::BeginDisabled(choice.character == 7);
    if (actorChoice("##form", choice.gear, forms))
        chosen = true;
    ImGui::EndDisabled();

    char label[96]{};
    if (!S->arenas.empty())
        snprintf(label, sizeof(label), tr("Arena %02d"), choice.arena);
    ImGui::BeginDisabled(S->arenas.empty());
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##arena", label)) {
        for (int i : S->arenas) {
            snprintf(label, sizeof(label), tr("Arena %02d"), i);
            if (ImGui::Selectable(label, choice.arena == i)) {
                choice.arena = i;
                chosen = true;
            }
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();

    ImGui::BeginDisabled(S->enemies.empty());
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##enemy", choice.enemyLabel.c_str())) {
        if (ImGui::IsWindowAppearing()) {
            S->enemyFilter[0] = 0;
            S->enemyRows.reset();
        }
        ImGui::SetNextItemWidth(-1);
        if (ImGui::InputTextWithHint("##enemyfilter", tr("Find an enemy"), S->enemyFilter, sizeof(S->enemyFilter)))
            S->enemyRows.reset();
        ImGui::SetItemDefaultFocus();
        if (!S->enemyRows)
            S->enemyRows = battleEnemyRows(S->enemies, S->enemyFilter, order);
        for (int i : *S->enemyRows) {
            const auto &e = S->enemies[i];
            ImGui::PushID(i);
            if (ImGui::Selectable(e.label.c_str(), choice.enemySet == e.set && choice.enemy == e.entity)) {
                chooseEnemy(e);
                chosen = true;
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    return chosen;
}

int moveList(int order) {
    const char *groups[] = {tr("Moves"), tr("Poses"), tr("All animations")};
    ImGui::SetNextItemWidth(-1);
    if (ImGui::Combo("##group", &S->group, groups, IM_ARRAYSIZE(groups)))
        S->moveRows.reset();
    ImGui::SetNextItemWidth(-1);
    if (ImGui::InputTextWithHint("##filter", tr("Find a move"), S->filter, sizeof(S->filter)))
        S->moveRows.reset();
    if (!S->moveRows)
        S->moveRows = battleMoveRows(S->moves, S->group, S->filter, order);

    const char *headings[] = {N_("Attacks"), N_("Deathblows"), N_("Infinity"), N_("Ethers"),
                              N_("Specials"), N_("Enemy turns"), N_("Poses"), N_("Other animations")};
    static_assert(IM_ARRAYSIZE(headings) == M_COUNT);
    int chosen = -1;
    for (const auto &row : *S->moveRows) {
        if (row.index < 0) {
            ImGui::TextUnformatted(tr(headings[row.category]));
            continue;
        }
        ImGui::PushID(row.index);
        if (listItem(S->moves[row.index].label.c_str(), S->selected == row.index))
            chosen = row.index;
        ImGui::PopID();
    }
    return chosen;
}

// Measure the translated controls before sizing the list view's picture.
// The focused view's bar already wraps and reserves its own space.
enum class Controls { Measure, List, Focus };
int playbackControls(Controls mode) {
    const auto &style = ImGui::GetStyle();
    float available = ImGui::GetContentRegionAvail().x;
    float used = 0;
    int rows = 1;
    auto place = [&](const char *label, float width) {
        width += ImGui::CalcTextSize(label).x;
        if (mode == Controls::Focus) {
            focusSpace(width);
        } else if (used && used + width > available) {
            ++rows;
            used = 0;
        } else if (used && mode == Controls::List) {
            ImGui::SameLine();
        }
        used += width + style.ItemSpacing.x;
        return mode != Controls::Measure;
    };
    auto button = [&](const char *label) {
        return place(label, 2 * style.FramePadding.x) && ImGui::Button(label);
    };
    if (button(S->playing ? tr("Pause") : tr("Play")))
        toggle();
    if (button(tr("Step"))) {
        pause();
        step(1);
    }
    if (button(tr("Restart")))
        seek(0);
    if (mode != Controls::Focus && button(tr("Fit")))
        S->view->fit();

    const char *speeds[] = {"1/4", "1/2", "1x"};
    float widest = 0;
    for (const char *name : speeds)
        widest = std::max(widest, ImGui::CalcTextSize(name).x);
    float combo = widest + 2 * style.FramePadding.x + ImGui::GetFrameHeight();
    if (place(tr("Speed"), combo + style.ItemInnerSpacing.x)) {
        ImGui::SetNextItemWidth(combo);
        if (ImGui::Combo(tr("Speed"), &S->speed, speeds, IM_ARRAYSIZE(speeds)))
            updateAudio();
        ImGui::SetItemTooltip("%s", tr("Slower than 1x plays without sound."));
    }
    if (place(tr("Repeat"), ImGui::GetFrameHeight() + style.ItemInnerSpacing.x)) {
        skin::checkbox(tr("Repeat"), &S->repeat);
        ImGui::SetItemTooltip("%s", tr("Start the move again when it ends."));
    }
    return rows;
}

void draw(const Area &a) {
    if (viewerShortcuts()) {
        int delta =
            ImGui::IsKeyPressed(ImGuiKey_GamepadR2, false) - ImGui::IsKeyPressed(ImGuiKey_GamepadL2, false);
        if (delta) {
            background(delta);
            sound(1);
        }
    }
    // Scripts, bookmarks and the bestiary can choose a scene between opened() and draw().
    if (S->disc && battleFirstLoad(S->preview != nullptr, S->firstTried, S->sceneAsked))
        build(Load::FirstDraw);
    if (S->gif.writer) {
        savePictures();
    } else if (S->playing) {
        advance(ImGui::GetIO().DeltaTime);
    }
    if (S->focused) {
        focusedView(a);
        return;
    }
    bool focus = false;
    float split = std::min(165 * a.unit, a.size().x * .32f);
    if (beginPane("battlelist", a.min, ImVec2(a.min.x + split, a.max.y), "Scene + moves")) {
        static int order = BattleByName; // both lists, kept when the viewer closes
        const char *orders[] = {tr("As in the game"), tr("By name")};
        ImGui::TextUnformatted(tr("Order"));
        ImGui::SetNextItemWidth(-1);
        if (ImGui::Combo("##order", &order, orders, IM_ARRAYSIZE(orders))) {
            S->enemyRows.reset();
            S->moveRows.reset();
        }
        ImGui::BeginDisabled(!S->disc);
        if (sceneChoices(order))
            build();
        ImGui::EndDisabled();
        if (skin::checkbox(tr("Enemy acts"), &S->enemyActs)) {
            S->slot = S->enemyActs ? 3 : 0;
            S->target = S->enemyActs ? 0 : 3;
            catalog();
            pause();
            xgBattlePreviewPresentation(S->preview, S->slot, S->full);
            refresh();
        }
        ImGui::Separator();
        int chosen = moveList(order); // play() rebuilds the catalog, so finish the list first
        if (chosen >= 0 && play(chosen)) {
            toggle();
            focus = true; // the move across the area once this frame is drawn
        }
    }
    endPane();
    if (beginPane("battleview", ImVec2(a.min.x + split + 8 * a.unit, a.min.y), a.max, "Attack viewer",
                  false)) {
        if (S->gif.writer) {
            if (ImGui::Button(tr("Cancel"))) stopGif();
            ImGui::SameLine();
            ImGui::Text(tr("Saving: %d pictures"), S->gif.pictures);
        }
        if (S->selected >= 0 && S->selected < int(S->moves.size()))
            wrappedText("%s", S->moves[S->selected].label.c_str());
        if (skin::checkbox(tr("Full battle"), &S->full)) {
            if (S->selected >= 0)
                seek(0);
            else {
                pause();
                xgBattlePreviewPresentation(S->preview, S->slot, S->full);
                refresh();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button(tr("Options / export")))
            ImGui::OpenPopup("battleoptions");
        if (S->preview) {
            ImGui::SameLine();
            if (ImGui::Button(tr("Full view")))
                focus = true;
        }
        battleOptions();
        int rows = playbackControls(Controls::Measure) + 1; // frame slider
        float bottom = ImGui::GetFrameHeightWithSpacing() * rows + 6 * a.unit;
        S->view->setReplacements(lookLibraries(battleLibraries));
        if (S->preview)
            S->view->draw(ImVec2(ImGui::GetContentRegionAvail().x,
                                 std::max(1.f, ImGui::GetContentRegionAvail().y - bottom)));
        else
            ImGui::Dummy(ImVec2(1, std::max(1.f, ImGui::GetContentRegionAvail().y - bottom)));
        playbackControls(Controls::List);
        int frame = S->frame;
        ImGui::SetNextItemWidth(-1);
        if (ImGui::SliderInt("##frame", &frame, 0, LIMIT, tr("Frame %d")))
            seek(frame);
    }
    endPane();
    if (focus) setFocused(true);
}

// The Options window ("battleoptions", opened in the current window) and its disc picker.
void battleOptions() {
    if (commandPopup("battleoptions")) {
        if (ImGui::Button(tr(NC_("action", "Bookmark")))) bookmarkSelection();
        if (skin::checkbox(tr("Include all ability banks"), &S->allAbilities))
            catalog();
        if (skin::checkbox(tr("Battle audio"), &S->audio))
            updateAudio();
        lookOptions(battleLibraries, lookCovered(S->view.get(), battleLibraries));
        if (ImGui::Button(tr("Open disc image...")))
            openPicker("battledisc", "Open a disc image", "", ".cue;.bin;.chd;.pbp", false);
        if (ImGui::Button(tr("Export PNG")))
            exportPng();
        ImGui::BeginDisabled(S->gif.writer != nullptr);
        const char *sizes[] = {"320 x 224", "640 x 448"};
        ImGui::SetNextItemWidth(96 * unit());
        ImGui::Combo(tr("Picture size"), &S->pictureSize, sizes, IM_ARRAYSIZE(sizes));
        ImGui::BeginDisabled(!canSaveGif());
        if (ImGui::Button(tr("Save animation")) && startGif())
            ImGui::CloseCurrentPopup();
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        wrappedText(tr("Saves the move as a moving picture (GIF), without sound, up to 20 seconds."));
        wrappedText(tr("L2/R2: previous/next arena. Square: play/pause. Triangle: one frame. R3: fit."));
        if (ImGui::Button(tr("Extras controls"))) {
            ImGui::CloseCurrentPopup();
            openHelp();
        }
        ImGui::EndPopup();
    }
    std::string chosen;
    if (picker("battledisc", &chosen))
        image(chosen.c_str());
}

// ---- the focused view: the battle alone across the area, its controls in a bar --------------------

void setFocused(bool on) {
    if (on == S->focused || (on && !S->preview)) return;
    S->focused = on;
    S->view->fit(); // the new space
    if (on) focusEnter();
    else focusLeave();
}

void focusedView(const Area& a) {
    if (!S->preview) { setFocused(false); return; }
    FocusLayout f = focusLayout(a, 1);
    if (beginPane("battlefocus", f.min, f.max, nullptr, false)) {
        S->view->setReplacements(lookLibraries(battleLibraries));
        S->view->draw(ImGui::GetContentRegionAvail());
        bool move = S->selected >= 0 && S->selected < int(S->moves.size());
        focusPicture(move ? S->moves[S->selected].label.c_str() : nullptr);
    }
    endPane();
    if (beginFocusBar(f)) setFocused(false);
    if (S->gif.writer) {
        focusText(tr("Saving: %d pictures"), S->gif.pictures);
        if (focusButton("Cancel")) stopGif();
    }
    if (focusCheckbox("Full battle", &S->full)) {
        if (S->selected >= 0)
            seek(0);
        else {
            pause();
            xgBattlePreviewPresentation(S->preview, S->slot, S->full);
            refresh();
        }
    }
    playbackControls(Controls::Focus);
    focusText(tr("Frame %d"), S->frame);
    focusZoom(S->view.get(), 1); // 1:1: one battle-screen pixel per window pixel
    focusLook(battleLibraries, lookCovered(S->view.get(), battleLibraries));
    if (focusButton("Options")) ImGui::OpenPopup("battleoptions");
    battleOptions();
    endFocusBar();
}

bool back() {
    if (!S->focused) return false;
    setFocused(false);
    return true;
}
bool focused() { return S->focused; }
bool imageVerb(const Args &a) { return image(a.text); }
bool setupVerb(const Args &a) {
    S->choice.character = a.i(0);
    S->choice.arena = a.i(1);
    S->choice.gear = a.i(3);
    int set = a.i(2), entity = a.i(4);
    auto found = std::find_if(S->enemies.begin(), S->enemies.end(),
                              [&](const Enemy &e) { return e.set == set && e.entity == entity; });
    chooseEnemy(found != S->enemies.end() ? *found : Enemy{set, entity, printed(tr("Enemy %03d / %d"), set, entity)});
    return build();
}
bool moveVerb(const Args &a) {
    int slot = a.i(0), target = a.i(1), kind = a.i(2), id = a.i(3), program = a.i(4);
    if (!build())
        return false;
    S->slot = slot;
    S->target = target;
    S->enemyActs = slot >= 3;
    S->full = a.on(5);
    S->allAbilities = true;
    catalog();
    for (int i = 0; i < int(S->moves.size()); i++)
        if (S->moves[i].kind == kind && S->moves[i].id == id && S->moves[i].program == program) {
            S->selected = i;
            break;
        }
    return start(kind, id, program);
}
bool presentationVerb(const Args &a) {
    S->slot = a.i(0);
    S->target = a.i(1);
    S->full = a.on(2);
    S->enemyActs = S->slot >= 3;
    pause();
    catalog();
    int ok = xgBattlePreviewPresentation(S->preview, S->slot, S->full);
    refresh();
    return ok;
}
bool animVerb(const Args &a) { return play(a.i()); }
bool seekVerb(const Args &a) {
    seek(a.i());
    return true;
}
bool stepVerb(const Args &a) {
    pause();
    step(a.i());
    return true;
}
bool arenaVerb(const Args &a) { return background(a.i()); }
// Step until the move's native sequence ends (or `arg` frames).
bool finishVerb(const Args &a) {
    int limit = std::clamp(a.i(), 1, LIMIT);
    pause();
    while (S->frame < limit && S->preview && xgBattlePreviewActive(S->preview) && !xgBattlePreviewFailed(S->preview))
        step(std::min(10, limit - S->frame));
    bool done = S->preview && !xgBattlePreviewActive(S->preview) && !xgBattlePreviewFailed(S->preview);
    const Move *m = S->selected >= 0 ? &S->moves[S->selected] : nullptr;
    fprintf(stderr, "battle finish: actor %d form %d enemy %d/%d move %d %d %d: %s, frame %d%s, %d primitives: %s\n",
            S->shown.character, S->shown.gear, S->shown.enemySet, S->shown.enemy, m ? m->kind : -1, m ? m->id : -1,
            m ? m->program : -1, done ? "ended" : "running", S->frame,
            xgBattlePreviewFailed(S->preview) ? ", failed" : "",
            S->preview ? xgVgpuPrimCount(xgBattlePreviewGpu(S->preview)) : 0, m ? m->label.c_str() : "");
    return true;
}
// Time each party command in the requested range on a scene of its own.
// The displayed preview and the player's Full battle setting stay as they were.
bool timingsVerb(const Args &a) {
    if (!S->preview || S->slot != 0)
        return false;
    const auto &s = S->shown;
    for (const auto &m : S->moves) {
        if (m.kind != 5 || m.id < a.i(0) || m.id > a.i(1))
            continue;
        auto time = [&](bool full, int limit) {
            auto *p = xgBattlePreviewCreate(S->disc, s.character, s.arena, s.enemySet, s.gear, s.enemy);
            int frames = xgBattlePreviewTime(p, m.id, full, limit);
            xgBattlePreviewDestroy(p);
            return frames;
        };
        int full = time(true, LIMIT);
        int actor = time(false, full > 0 ? std::min(3 * full, LIMIT) : LIMIT);
        fprintf(stderr, "battle timing: actor %d form %d enemy %d/%d command %d full %d short %d: %s\n",
                s.character, s.gear, s.enemySet, s.enemy, m.id, full, actor, m.label.c_str());
    }
    return true;
}
bool infoVerb(const Args &) {
    xgBattlePreviewDump(S->preview);
    fprintf(stderr, "battle preview: %d moves, frame %d, %d primitives, screenY %d\n",
            int(S->moves.size()), S->frame,
            (S->preview ? xgVgpuPrimCount(xgBattlePreviewGpu(S->preview)) : 0),
            xgBattlePreviewScreenY(S->preview));
    return true;
}
bool catalogVerb(const Args &) {
    int counts[M_COUNT] = {};
    for (const auto &m : S->moves) {
        fprintf(stderr, "battle move: %d %d %d %s\n", m.kind, m.id, m.program, m.label.c_str());
        counts[m.category]++;
    }
    fprintf(stderr,
            "battle catalog: actor %d form %d slot %d enemy %d/%d: %d attacks, %d deathblows, %d infinity, "
            "%d ethers, %d specials, %d turns (%d seen, %d need their battle event), %d poses, %d other animations\n",
            S->shown.character, S->shown.gear, S->slot, S->shown.enemySet, S->shown.enemy, counts[M_ATTACK],
            counts[M_DEATHBLOW], counts[M_INFINITY], counts[M_ETHER], counts[M_SPECIAL], counts[M_TURN], S->turnsFound,
            S->turnsEvent, counts[M_POSE], counts[M_RAW]);
    return true;
}
bool pauseVerb(const Args &) {
    pause();
    return true;
}
bool toggleVerb(const Args &) {
    toggle();
    return true;
}
bool speedVerb(const Args &a) {
    S->speed = a.i();
    updateAudio();
    return true;
}
bool repeatVerb(const Args &a) {
    S->repeat = a.on();
    return true;
}
bool fitVerb(const Args &) {
    S->view->fit();
    return true;
}
bool exportVerb(const Args &) {
    exportPng();
    return true;
}
bool exportGifVerb(const Args &) {
    if (!startGif()) return false;
    while (S->gif.writer)
        if (!savePictures()) return false;
    return true;
}
const Verb verbs[] = {
    {verb::image, imageVerb},
    {verb::focus, focusVerb<setFocused, focused>},
    {kept::battle::setup, setupVerb},
    {kept::battle::move, moveVerb},
    {kept::battle::presentation, presentationVerb},
    {verbSpec("anim", args(anyInteger())), animVerb},
    {kept::battle::seek, seekVerb},
    {verb::step, stepVerb},
    {verbSpec("arena", args(anyInteger())), arenaVerb}, // the arena n backgrounds on
    {verbSpec("finish", atLeast(args(anyInteger()), 0)), finishVerb},
    {verbSpec("timings", args(integer(0, 40), integer(0, 40))), timingsVerb},
    {verb::info, infoVerb},
    {verbSpec("catalog", noArgs), catalogVerb}, // the actor's moves, on stderr
    {verb::pause, pauseVerb},
    {verb::toggle, toggleVerb},
    {verbSpec("speed", args(integer(0, 2))), speedVerb},
    {verbSpec("repeat", args(boolean())), repeatVerb},
    {verb::fit, fitVerb},
    {verbSpec("export", anyText), exportVerb}, // the picture as PNG
    {verbSpec("exportgif", noArgs), exportGifVerb},
};
bool bookmark(Bookmark &b) {
    stopGif();
    if (!S->preview || !bookmarkSource(b, S->disc, "battle",
                                       S->selected >= 0 ? S->moves[S->selected].label : tr("Attack viewer")))
        return false;
    char value[128];
    b.target.commands.push_back({"setup", battleSetupValue(S->shown)});
    if (S->selected >= 0) {
        const Move &m = S->moves[S->selected];
        snprintf(value, sizeof(value), "%d %d %d %d %d %d", S->slot, S->target, m.kind, m.id, m.program,
                 S->full);
        b.target.commands.push_back({"move", value});
        b.target.commands.push_back({"seek", std::to_string(S->frame)});
    } else {
        snprintf(value, sizeof(value), "%d %d %d", S->slot, S->target, S->full);
        b.target.commands.push_back({"presentation", value});
    }
    b.target.commands.push_back({"pause", ""});
    return true;
}
View *picture() {
    return S->preview ? S->view.get() : nullptr;
}
const Viewer viewer = {"battle", "Attack viewer", "Watch any move of any character, Gear or enemy, frame by frame.",
                       44,       opened,           closed,
                       draw,     back,             verbs,
                       pause,    nullptr,          bookmark,
                       picture};
} // namespace
XG_EXTRAS_VIEWER(viewer);
