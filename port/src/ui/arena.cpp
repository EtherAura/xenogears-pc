// PvP pages in F1 > Extras (port/src/system/arena.h; xg-htn.35.16): Battling's own
// two-player bouts from wherever the game is, who plays on what, and where
// the match is; the battle music; versus battles (a formation, or a mirror
// match: a copy of the party, or party vs party: each player's own, from a
// save or of ready-made heroes, arena_saves.cpp) and their party; and
// Online: a session with a player elsewhere (port/src/system/netplay_launch.c),
// in a window of its own. A match's end (Rematch or Leave) is the game's own,
// in its own windows (port/src/game/main/arena.c, versus.c, battling/arena.c).
// Minigames (port/src/system/minigame.h): the game's field minigames as matches.

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <string>
#include <vector>

#include "arena_saves.h"
#include "heropage.h"
#include "imgui.h"
#include "imgui_internal.h" // NavActivateId: a choice made with the keyboard or a gamepad
#include "l10n.h"
#include "member_names.h"
#include "menu.h"
#include "options.h"
#include "sfx.h"
#include "skin.h"

extern "C" {
#include "cd/cd.h"
#include "extras/versus_list.h"
#include "extras/bestiary_data.h"
#include "system/arena_roster.h"
#include "system/arena_rules.h"
#include "system/arena.h"
#include "system/gamedata.h"
#include "system/minigame.h"
#include "system/netplay.h"
#include "system/netplay_settings.h"
#include "system/pad.h"
#include "system/settings.h"
}

extern "C" void pcArenaLog(const char* fmt, ...); // include/pc_arena.h: XG_ARENA_LOG=1

// The jukebox's scores (extras/extras.h): weak, a build without the extras has none.
extern "C" int extrasJukeboxSongCount(void) __attribute__((weak));
extern "C" const char* extrasJukeboxSongTitle(int i, int* musicId) __attribute__((weak));
extern "C" void extrasJukeboxPreview(int musicId) __attribute__((weak));

namespace menu {

const char* onlineDiscText(); // sections.cpp

// The team editor's rows take the chosen enemy and draft directly, independent of the disc catalogue.
bool arenaEnemyQuantity(ArenaEnemyTeam& team, int& quantity, int cap, const XgBeast* enemy) {
    quantity = std::min(quantity, std::max(1, cap));
    opt::row(N_("Quantity"));
    ImGui::SetNextItemWidth(-1);
    ImGui::BeginDisabled(cap == 0);
    skin::sliderInt("##quantity", &quantity, 1, std::max(1, cap), "%d", ImGuiSliderFlags_AlwaysClamp);
    ImGui::EndDisabled();
    hint("Number of copies to add. This team can have up to %d enemies.", cap);
    opt::plain();
    markBlock();
    bool added = false;
    ImGui::BeginDisabled(!enemy || team.count + quantity > cap);
    if (ImGui::Button(tr("Add"))) {
        added = pcArenaTeamAdd(&team, ArenaEnemy{(unsigned char)enemy->set, (unsigned char)enemy->type}, quantity, cap) != 0;
    }
    ImGui::EndDisabled();
    hint("Add the chosen enemy to this team.");
    return added;
}

bool arenaEnemyStats(ArenaEnemyTeam& team, int i, const char* name) {
    const char* stats[ARENA_ROSTER_STATS] = {
        N_("HP"), N_("Physical attack"), N_("Ether"), N_("Defense"), N_("Ether defense"), N_("Agility"),
    };
    bool changed = false;
    opt::plain();
    ImGui::PushID(i);
    markBlock();
    bool showStats = ImGui::CollapsingHeader(tr("Enemy stats"));
    hint("%s %u%%  %s %u%%  %s %u%%\n%s %u%%  %s %u%%  %s %u%%", tr(stats[0]), team.multiplier[i][0],
         tr(stats[1]), team.multiplier[i][1], tr(stats[2]), team.multiplier[i][2], tr(stats[3]), team.multiplier[i][3],
         tr(stats[4]), team.multiplier[i][4], tr(stats[5]), team.multiplier[i][5]);
    if (showStats) {
        for (int stat = 0; stat < ARENA_ROSTER_STATS; stat++) {
            opt::row(stats[stat]);
            int percent = team.multiplier[i][stat];
            ImGui::SetNextItemWidth(-1);
            ImGui::PushID(stat);
            bool adjusted = skin::sliderInt("##multiplier", &percent, 25, 400, "%d%%", ImGuiSliderFlags_AlwaysClamp, 10, true);
            ImGui::PopID();
            if (adjusted) {
                team.multiplier[i][stat] = percent;
                changed = true;
            }
            hint("Scale this stat for %s.", name);
        }
        opt::plain();
    }
    ImGui::PopID();
    return changed;
}

namespace {

bool needsArenaPicture;
bool launchAfterArenaPicture;
NetplayStart nextOnlineMatch;

const char* gamepadName(int port) {
    return padProfileDevice(port) != 0 ? padProfileName(port) : nullptr;
}

// Who plays on what, and the keyboard for player 2. gears: the players are
// the arena's two Gears (else a match with nothing to name them by).
void players(bool gears = true) {
    bool keyboard2 = pcArenaKeyboardOffered() && pcArenaPlayer2Keyboard();
    const char* pad1 = gamepadName(0);
    const char* pad2 = gamepadName(1);
    char line[320];
    if (keyboard2) {
        snprintf(line, sizeof line,
                 tr(gears ? "Player 1, the left Gear: %s. Player 2, the right Gear: the keyboard%s%s."
                          : "Player 1: %s. Player 2: the keyboard%s%s."),
                 pad1 != nullptr ? pad1 : tr("no gamepad (connect one)"), pad2 != nullptr ? tr(" and ") : "",
                 pad2 != nullptr ? pad2 : "");
    } else {
        snprintf(line, sizeof line,
                 tr(gears ? "Player 1, the left Gear: the keyboard%s%s. Player 2, the right Gear: %s."
                          : "Player 1: the keyboard%s%s. Player 2: %s."),
                 pad1 != nullptr ? tr(" and ") : "", pad1 != nullptr ? pad1 : "",
                 pad2 != nullptr ? pad2 : tr("a second gamepad (none connected)"));
    }
    auto showDevices = [](const char* player, const char* gamepad, bool keyboard) {
        opt::row(player);
        if (gamepad && keyboard) {
            ImGui::Text("%s + %s", gamepad, tr("Keyboard"));
        } else {
            const char* device = gamepad ? gamepad : tr(keyboard ? "Keyboard" : "No gamepad is connected.");
            textLines(device);
        }
    };
    showDevices(N_("Player 1"), pad1, !keyboard2);
    hint("%s", line);
    showDevices(N_("Player 2"), pad2, keyboard2);
    hint("%s", line);
    if (pcArenaKeyboardOffered()) {
        opt::row(N_("Player 2 on the keyboard"));
        bool on = keyboard2;
        if (skin::checkbox("##p2-keyboard", &on)) {
            sfx::play(sfx::CHOOSE);
            pcArenaSetPlayer2Keyboard(on);
        }
        hint("Player 1 then plays on the gamepad.");
    }
}

// The battle music (xg-htn.35.146; system/arena.c): the jukebox's scores by
// their titles, the game's own first; while the list is open the highlighted
// score plays quietly (the jukebox's player, over the paused game), and stops
// when the list closes (or the menu: extrasJukeboxEnd). The setting is read
// where the battle's music starts; online the host's is both players'.
struct {
    bool open = false;   // the list was open the frame before
    int previewing = -2; // the music ID it previews (-1: none; -2: nothing asked)
    int labelFor = -1;   // the setting the label is of
    std::string label;   // its title (kept while the menu is closed: no disc read to show it)
} BM;

void musicPicker() {
    if (extrasJukeboxSongCount == nullptr) return; // a build without the extras: no list
    opt::row(N_("Battle music"));
    int value = pcArenaMusicSetting();
    if (value == 0) {
        BM.label = tr("Game's default");
        BM.labelFor = 0;
    } else if (BM.labelFor != value) {
        int n = extrasJukeboxSongCount();
        BM.label.clear();
        for (int i = 0; i < n && BM.label.empty(); i++) {
            int id = -1;
            const char* t = extrasJukeboxSongTitle(i, &id);
            if (t != nullptr && id + 1 == value) BM.label = t;
        }
        if (BM.label.empty()) {
            char text[64];
            snprintf(text, sizeof text, tr("Music %d"), value - 1);
            BM.label = text;
        }
        BM.labelFor = value;
    }
    ImGui::BeginDisabled(settingsPinned("arena_music") != 0);
    bool open = skin::beginCombo("##arenamusic", BM.label.c_str());
    if (open) {
        int n = extrasJukeboxSongCount();
        int highlighted = -2;
        if (skin::comboItem(tr("Game's default"), value == 0)) pcArenaSetMusic(0);
        if (value == 0) ImGui::SetItemDefaultFocus();
        if (skin::comboItemHighlighted()) highlighted = -1;
        for (int i = 0; i < n; i++) {
            int id = -1;
            const char* t = extrasJukeboxSongTitle(i, &id);
            if (t == nullptr || id < 0 || id >= ARENA_MUSIC_IDS) continue;
            char label[256];
            snprintf(label, sizeof label, "%s##song%d", t, i);
            bool chosen = value == id + 1;
            if (skin::comboItem(label, chosen)) pcArenaSetMusic(id + 1);
            if (chosen) ImGui::SetItemDefaultFocus();
            if (skin::comboItemHighlighted()) highlighted = id;
        }
        skin::endCombo();
        if (highlighted != -2 && highlighted != BM.previewing) {
            extrasJukeboxPreview(highlighted);
            BM.previewing = highlighted;
        }
    } else if (BM.open) {
        extrasJukeboxPreview(-1); // the list closed: the preview stops
        BM.previewing = -2;
    }
    BM.open = open;
    ImGui::EndDisabled();
    hint("The battle music of Battling and versus battles: the game's own (Battling's theme, the regular battle "
         "theme), or any of the jukebox's songs. Online, the host's choice plays for both players.");
}

// The stage of a mirror match or party vs party (xg-htn.35.143; system/arena.c
// lists the stages, each checked by a run): named after where it appears in
// the game (the bestiary's places), with the rooms its battles are in. The
// setting is read when the match is asked; online the host's.
struct StageName {
    int id;            // the stage's number (the battle config's arena)
    const char* name;  // the place
    const char* where; // where in it the game's battles on this stage are
};
const StageName stageNames[] = {
    {3, N_("Mountain Path"), N_("The trail from Lahan up to Citan's house.")},
    {1, N_("Blackmoon Forest"), N_("Its entrance, the large tree and the Rankar clearing.")},
    {7, N_("Duneman Isle"), N_("The Aveh desert's dunes, below the sandfall and by the skeleton remains.")},
    {14, N_("Nisan"), N_("The town gate.")},
    {13, N_("Aveh Castle"), N_("A castle hall: up the ladder from the Bledavik sewers, and the tower passage.")},
    {9, N_("Nortune sewers"), N_("Under Kislev's capital: the channels and the maintenance passages.")},
    {10, N_("Nortune Gear dock"), N_("Under the battle arena: the hangar stairs, the storerooms and passages.")},
    {50, N_("Ethos headquarters"), N_("The front hall, the bishop's stairs and the landings.")},
    {71, N_("Ethos transport"), N_("On deck, outside the Ethos ship.")},
    {23, N_("Zeboim"), N_("The buried city under the Ethos dig site, and the dig site's transfer lobby.")},
    {30, N_("Lighthouse"), N_("The underground landing below the lighthouse: a ruined city.")},
    {35, N_("Shevat"), N_("The outer escape lift and the terrace.")},
    {38, N_("Grahf's arena"), N_("The stage from Grahf's on-foot battle.")},
    {59, N_("Solaris"), N_("Etrenank's lower levels, the Soylent System and Krelian's laboratory.")},
    {32, N_("Anima Relic 1"), N_("The relic's corridors and lift lobby, and the Nisan mausoleum's metal bridge.")},
    {44, N_("Grassland (world map)"), N_("The world map's grassland, where most random battles on foot are.")},
    {47, N_("Badlands (world map)"), N_("The world map's rocky wastes.")},
    {43, N_("Snowfield (world map)"), N_("The world map's snowfields.")},
};

const StageName* stageName(int id) {
    for (const StageName& s : stageNames)
        if (s.id == id) return &s;
    return nullptr;
}

void stagePicker() {
    opt::row(N_("Battle stage"));
    int value = pcArenaStageSetting(); // always one of the list's (Blackmoon Forest by default)
    char label[160];
    const StageName* shown = stageName(value - 1);
    if (shown == nullptr) snprintf(label, sizeof label, tr("Stage %d"), value - 1);
    ImGui::BeginDisabled(settingsPinned("arena_stage") != 0);
    if (skin::beginCombo("##arenastage", shown != nullptr ? tr(shown->name) : label)) {
        for (int i = 0; i < pcArenaStageCount(); i++) {
            int id = pcArenaStageId(i);
            const StageName* s = stageName(id);
            char item[192], number[64];
            snprintf(number, sizeof number, tr("Stage %d"), id);
            snprintf(item, sizeof item, "%s##stage%d", s != nullptr ? tr(s->name) : number, id);
            bool chosen = value == id + 1;
            if (skin::comboItem(item, chosen)) pcArenaSetStage(id + 1);
            if (chosen) ImGui::SetItemDefaultFocus();
        }
        skin::endCombo();
    }
    ImGui::EndDisabled();
    if (shown != nullptr) hint("%s", tr(shown->where));
    hint("The party and player 2 stand where the game's own battles there put a party and its enemies.");
}

struct FormationChoice {
    int selected = -1;
    char filter[48] = "";
};
struct {
    XgVersusScan* scan = nullptr;
    bool scanned = false;
    std::string disc;
    std::vector<XgVersusFormation> list;
    FormationChoice local, online;
} formations;

char rosterCode[ARENA_LOADOUT_CODE] = "";
bool mixedEnemiesOnly[2]; // Mixed teams: a player who brings no party, only enemies (not both)

void allGearsOption() {
    opt::row(N_("Every Gear"));
    bool all = pcArenaAllGearsSetting() != 0;
    if (skin::checkbox("##all-gears", &all)) {
        sfx::play(sfx::CHOOSE);
        pcArenaSetAllGears(all);
    }
    hint("All 49 Gears to choose from, Argento too, not only those the story has reached.");
}

bool matches(const XgVersusFormation& f, const char* filter) {
    if (filter[0] == '\0') return true;
    std::string a = f.label, b = filter;
    for (auto& c : a) c = (char)tolower((unsigned char)c);
    for (auto& c : b) c = (char)tolower((unsigned char)c);
    return a.find(b) != std::string::npos;
}

// A minigame whose field only Disc 1 holds, asked for with that disc neither in the drive nor at hand
// (system/arena.h pcArenaMinigameReady): the match is not offered, and this says why.
const char* const minigameDisc1 =
    N_("This minigame is played from Disc 1. Choose its image under System > Discs and BIOS.");

// Why a match cannot start now (pcArenaMatchAvailable), or where it starts.
void availability(bool available, const char* why) {
    if (available) {
        hint("From anywhere: your game waits in memory meanwhile (save states are off until you leave).");
    } else if (netplayActive()) {
        hint("Not in an online session's window.");
    } else if (pcArenaMatchKind() != 0) {
        hint("A match is on.");
    } else if (why != nullptr) {
        hint("%s", why);
    }
}

// A match from the menu (system/arena.c): where it is, and the way back.
void matchState(int phase, void (*resumeGame)()) {
    switch (phase) {
    case ARENA_PHASE_PENDING:
        ImGui::TextUnformatted(tr("Starting the match..."));
        break;
    case ARENA_PHASE_LEAVING:
        ImGui::TextUnformatted(tr("Back to your game..."));
        break;
    default:
        markBlock();
        if (pcArenaPractice()) {
            hint("Practice ends when you escape or leave the match. Escape always works, except inside a Gear with "
                 "Allow dismounting on (Special replaces Escape: dismount first or leave here).");
        } else if (pcArenaMatchSolo()) {
            hint("A fight from the Bestiary: at its end choose Rematch or Leave.");
        } else {
            hint("In a match: at its end both players choose Rematch or Leave. Leave brings your game back as it "
                 "was.");
        }
        if (ImGui::Button(tr("Leave the match"))) {
            sfx::play(sfx::BACK);
            pcArenaMatchQuit();
            resumeGame();
        }
        break;
    }
}

// A mirror match (versusBlock): player 2 commands a copy of the party
// (include/pc_arena.h, port/src/game/battle/mirror.c); no formation to choose.
void mirrorBlock(void (*resumeGame)()) {
    XgPartyRecord record;
    bool partyOk = arenaSavesPanel(1, &record);
    const char* why = nullptr;
    bool available = pcArenaMatchAvailable(&why) != 0;
    opt::plain();
    markBlock();
    ImGui::BeginDisabled(!available || !partyOk);
    if (ImGui::Button(tr("Fight##mirror"))) {
        if (pcArenaMatchStartSaved(ARENA_MATCH_MIRROR, 0, 0, &record)) {
            needsArenaPicture = true;
            sfx::play(sfx::CHOOSE);
            resumeGame();
        } else {
            sfx::play(sfx::BUZZ);
        }
    }
    ImGui::EndDisabled();
    availability(available, why);
}

// Party vs party (xg-htn.35.143): each player's party from a memory-card save
// or of ready-made heroes (arena_saves.cpp), player 1's against player 2's on one machine; the match
// as a mirror match's (system/arena.c pcArenaMatchStartParty,
// port/src/game/battle/mirror.c).
void partyBlock(void (*resumeGame)()) {
    static XgPartyRecord record[2], logged[2];
    static bool haveLogged[2] = {false, false};
    bool ok[2] = {false, false};
    for (int p = 0; p < 2; p++) {
        opt::plain();
        ImGui::Dummy(ImVec2(0, 4 * skin::unit()));
        ok[p] = arenaSavesPanel(p + 1, &record[p], pcVersusComSetting(p) != 0, true);
        if (!ok[p]) {
            haveLogged[p] = false;
            continue;
        }
        std::string members, english; // shown, and for the log
        char line[96];
        XgPartyMember m;
        for (int k = 0; xgPartyMemberInfo(&record[p], k, &m); k++) {
            snprintf(line, sizeof line, tr("%s (level %d)"), tr(memberNames[m.id]), m.level);
            if (k > 0) members += " / ";
            members += line;
            snprintf(line, sizeof line, "%s%s %d, HP %d/%d, EP %d/%d", k > 0 ? "; " : "", memberNames[m.id], m.level,
                     m.hp, m.maxHp, m.ep, m.maxEp);
            english += line;
        }
        int items = 0, rounds = 0;
        while (items < XG_PARTY_ITEMS && record[p].m298_itemIds[items] != 0) items++;
        while (rounds < XG_PARTY_ITEMS && record[p].m2F8_ammoIds[rounds] != 0) rounds++;
        hint("Party: %s, with %d kinds of items and %d kinds of rounds.", members.c_str(), items, rounds);
        if (!haveLogged[p] || memcmp(&logged[p], &record[p], sizeof record[p]) != 0) {
            uint32_t h = 2166136261u; // FNV-1a of the record's bytes: the same on every machine
            for (size_t i = 0; i < sizeof record[p]; i++) h = (h ^ ((const uint8_t*)&record[p])[i]) * 16777619u;
            pcArenaLog("party vs party: player %d's party record (%u bytes, fnv1a %08x): %s; %d items, %d ammo", p + 1,
                       (unsigned)sizeof record[p], (unsigned)h, english.c_str(), items, rounds);
            logged[p] = record[p];
            haveLogged[p] = true;
        }
    }
    opt::plain();
    ImGui::Dummy(ImVec2(0, 4 * skin::unit()));
    const char* why = nullptr;
    bool available = pcArenaMatchAvailable(&why) != 0;
    markBlock();
    ImGui::BeginDisabled(!available || !ok[0] || !ok[1]);
    if (ImGui::Button(tr("Fight##party"))) {
        if (pcArenaMatchStartParty(&record[0], &record[1], nullptr)) {
            needsArenaPicture = true;
            sfx::play(sfx::CHOOSE);
            resumeGame();
        } else {
            sfx::play(sfx::BUZZ);
        }
    }
    ImGui::EndDisabled();
    if (available && (!ok[0] || !ok[1])) hint("Choose a party for each player.");
    availability(available, why);
}

// Each player sees their own side's HP and EP; the opponent's only with this
// (system/arena.c; the Enemy info window, port/src/game/battle/enemyinfo.c).
void opponentHpOption() {
    opt::row(N_("Opponent's HP and EP"));
    bool opponentHp = pcVersusOpponentHpSetting() != 0;
    ImGui::BeginDisabled(settingsPinned("arena_opponent_hp") != 0);
    if (skin::checkbox("##opponent-hp", &opponentHp)) {
        sfx::play(sfx::CHOOSE);
        pcVersusSetOpponentHp(opponentHp);
    }
    ImGui::EndDisabled();
    hint("In battle, Select shows the opponent's members with their HP and EP (the Enemy info window). Off, "
         "neither player sees the other's. Online, the host's choice holds for both players.");
}


struct RosterCatalog {
    std::string disc;
    std::vector<XgBeast> beasts, gears;
} rosterCatalog;

bool loadRosterCatalog(const char* path) {
    if (path == nullptr) return false;
    if (rosterCatalog.disc == path) return !rosterCatalog.beasts.empty();
    rosterCatalog = {};
    rosterCatalog.disc = path;
    XgDisc* disc = xgDiscOpen(path, nullptr);
    if (disc == nullptr) return false;
    XgBeast* read = nullptr;
    int count = xgBeastsRead(disc, &read, 0);
    for (int i = 0; i < count; i++) {
        if (pcArenaCatalogTakes(&read[i], 0)) rosterCatalog.beasts.push_back(read[i]);
        if (pcArenaCatalogTakes(&read[i], 1)) rosterCatalog.gears.push_back(read[i]);
    }
    free(read);
    xgDiscClose(disc);
    return !rosterCatalog.beasts.empty();
}

ArenaCatalog rosterCatalogView() {
    return {rosterCatalog.beasts.data(), (int)rosterCatalog.beasts.size(), rosterCatalog.gears.data(),
            (int)rosterCatalog.gears.size()};
}

const XgBeast* rosterEnemy(const std::vector<XgBeast>& catalog, ArenaEnemy id) {
    return pcArenaCatalogFind(catalog.data(), (int)catalog.size(), id);
}

// A loadout's code as the review reads it, with the disc's records at hand: false where it cannot be reviewed.
bool reviewLoadout(const char* code, ArenaLoadout* loadout) {
    int party[3];
    return pcArenaLoadoutDecode(code, loadout, party) && loadRosterCatalog(cdSwapPath(0));
}

// Whether a loadout can be confirmed: the disc in the drive can field it (system/arena_rules.c).
// The same decision on both peers online: each reviews the same code against the same disc.
bool rosterPlayable(const char* code) {
    ArenaLoadout loadout = {};
    if (!reviewLoadout(code, &loadout)) return false;
    ArenaCatalog catalog = rosterCatalogView();
    return pcArenaLoadoutPlayable(&loadout, &catalog) != 0;
}

void showRosterReview(const char* code, const XgPartyRecord& record, const XgPartyRecord& second = {}) {
    ArenaLoadout loadout = {};
    if (!reviewLoadout(code, &loadout)) {
        ImGui::TextUnformatted(tr("This loadout cannot be reviewed with the current disc."));
        return;
    }
    if (const StageName* stage = stageName(loadout.stage)) ImGui::Text("%s %s", tr("Stage"), tr(stage->name));
    else ImGui::Text(tr("Stage %d"), loadout.stage);
    if (loadout.mixed || loadout.side[0].count == 0) {
        ImGui::TextUnformatted(tr(loadout.startInGear ? "Start in Gear" : "Start on foot"));
        if (loadout.callGear) ImGui::TextUnformatted(tr("Enable Gear"));
        if (loadout.allowExitGear) ImGui::TextUnformatted(tr("Dismounting allowed"));
    }
    for (int side = 0; side < 2; side++) {
        ImGui::SeparatorText(tr(side == 0 ? "Player 1" : "Player 2"));
        const ArenaEnemyTeam& team = loadout.side[side];
        const XgPartyRecord& saved = side == 0 ? record : second;
        bool enemiesOnly = loadout.mixed && !saved.m3_count; // a mixed match's side that brought no party
        if ((loadout.mixed || team.count == 0) && !enemiesOnly) {
            ImGui::TextUnformatted(tr("Character party"));
            if (!saved.m3_count && !loadout.mixed) ImGui::TextUnformatted(tr("Player 1 chooses their own party."));
            XgPartyMember member;
            for (int i = 0; xgPartyMemberInfo(&saved, i, &member); i++) {
                ImGui::BulletText(tr("%s (level %d)"), tr(memberNames[member.id]), member.level);
            }
            int count = 0, types = 0;
            for (int i = 0; i < XG_PARTY_ITEMS && saved.m298_itemIds[i] != 0; i++) {
                types++;
                count += saved.m2C8_itemCounts[i];
            }
            if (types) ImGui::Text(tr("Party items: %d types, %d total"), types, count);
        }
        for (int i = 0; i < team.count; i++) {
            const XgBeast* enemy = rosterEnemy(rosterCatalog.beasts, team.enemy[i]);
            if (enemy == nullptr) {
                ImGui::BulletText(tr("Unavailable enemy (%u.%u)"), team.enemy[i].bank, team.enemy[i].type);
                continue;
            }
            ImGui::BulletText("%d. %s", i + 1, enemy->name[0] ? enemy->name : tr("Enemy"));
            ImGui::TextWrapped(tr("HP %u%%  Physical attack %u%%  Ether %u%%"),
                        team.multiplier[i][0], team.multiplier[i][1], team.multiplier[i][2]);
            ImGui::TextWrapped(tr("Defense %u%%  Ether defense %u%%  Agility %u%%"),
                        team.multiplier[i][3], team.multiplier[i][4], team.multiplier[i][5]);
            ImGui::TextWrapped(tr("Base HP %d  ATK %d  ETH %d  DEF %d  EDEF %d  AGI %d"), enemy->hp, enemy->attack,
                        enemy->ether, enemy->defence, enemy->etherDefence, enemy->agility);
            if ((loadout.callGear || loadout.startInGear) && (team.gearSlots & (1 << i))) {
                const XgBeast* gear = rosterEnemy(rosterCatalog.gears, team.gear[i]);
                if (gear != nullptr) ImGui::Text(tr("Gear %s"), gear->name[0] ? gear->name : tr("Assigned"));
            }
        }
        int types = 0, count = 0;
        for (int quantity : team.items) {
            if (quantity) types++;
            count += quantity;
        }
        if (types) ImGui::Text(tr("Save items: %d types, %d total"), types, count);
    }
}

// The review's Confirm on one machine: each player's Select (or a COM's side) confirms, read before it
// is drawn (system/arena_rules.c pcArenaConfirmPoll).
void confirmLocalRoster(ArenaLoadoutReview& review, bool canApprove, ArenaConfirmPads& pads,
                        const char*& error, bool& reviewing, void (*resumeGame)()) {
    pcArenaConfirmPoll(&review, &pads, canApprove);
    const char* why = nullptr;
    bool available = pcArenaMatchAvailable(&why);
    markBlock();
    ImGui::SeparatorText(tr("Confirm loadout"));
    ImGui::TextUnformatted(tr("Select: Confirm"));
    hint("Each player presses Select on their controller.");
    ImGui::BeginDisabled(!canApprove);
    if (pads.device[0] == 0 && ImGui::Button(tr("Confirm as Player 1"))) pcArenaLoadoutApprove(&review, 0, 1);
    ImGui::EndDisabled();
    ImGui::Text("%s  ·  %s", tr(review.ready & 1 ? "Player 1 ready" : "Waiting for Player 1"),
                tr(review.ready & 2 ? "Player 2 ready" : "Waiting for Player 2"));
    ImGui::BeginDisabled(!available || !canApprove || !pcArenaLoadoutReady(&review));
    if (ImGui::Button(tr("Fight##custom"))) {
        if (pcArenaRosterStart(&review, &error)) {
            needsArenaPicture = true;
            pcArenaLoadoutChanged(&review);
            reviewing = false;
            resumeGame();
        }
    }
    ImGui::EndDisabled();
    if (error != nullptr) hint("%s", tr(error));
    availability(available, why);
    if (ImGui::Button(tr("Back to teams"))) {
        reviewing = false;
        pcArenaLoadoutChanged(&review);
    }
}

void rosterBlock(bool online, void (*resumeGame)(), bool mixed = false, int ownSide = 0,
                 XgPartyRecord* ownRecord = nullptr) {
    if (online) rosterCode[0] = 0;
    struct Draft {
        ArenaLoadoutReview review{};
        std::string discPath;
        bool reviewing = false;
        char localCode[ARENA_LOADOUT_CODE]{};
        int selected[2] = {-1, -1};
        int quantities[2] = {1, 1};
        const char* error = nullptr;
    };
    static Draft drafts[5];
    Draft& draft = drafts[!online ? (mixed ? 1 : 0) : (mixed ? 3 + ownSide : 2)];
    auto& [review, discPath, reviewing, localDraft, selected, quantities, error] = draft;
    static bool both = false;
    static char filter[64] = "";
    static ArenaConfirmPads pads = {};
    int session = netplaySessionState();
    if (session != NETPLAY_IDLE && session != NETPLAY_OVER) {
        pcArenaLoadoutChanged(&review);
        hint("End the online session to edit the loadout.");
        return;
    }
    const char* path = cdSwapPath(0);
    if (!loadRosterCatalog(path)) {
        hint("Enemy team selection requires a Xenogears disc.");
        return;
    }
    const auto& beasts = rosterCatalog.beasts;
    const auto& gears = rosterCatalog.gears;
    if (discPath != path) {
        discPath = path;
        review = {};
        reviewing = false;
        selected[0] = selected[1] = -1;
        error = nullptr;
    }
    if (!online && reviewing) {
        opt::plain();
        markBlock();
        ImGui::SeparatorText(tr("Review enemy stats"));
        bool canConfirm = rosterPlayable(localDraft);
        showRosterReview(localDraft, review.current.record, review.current.secondRecord);
        confirmLocalRoster(review, canConfirm, pads, error, reviewing, resumeGame);
        return;
    }
    bool changed = false;
    if (!mixed) {
        opt::row(N_("Enemy teams on both sides"));
        changed |= skin::checkbox("##both-enemy-teams", &both);
        hint("Give both players enemy teams, or use a character party for Player 1.");
    }
    if (!mixed && !both && review.current.loadout.side[0].count != 0) {
        review.current.loadout.side[0].count = 0;
        review.current.loadout.side[0].gearSlots = 0;
        memset(review.current.loadout.side[0].items, 0, ARENA_ROSTER_ITEMS);
    }
    static unsigned char startInGear = 0, callGear = 0, allowExitGear = 0;
    ArenaLoadout& loadout = review.current.loadout;
    auto gearOption = [&changed](const char* label, const char* description, const char* id, unsigned char& value) {
        opt::row(label);
        bool on = value != 0;
        if (skin::checkbox(id, &on)) {
            value = on;
            changed = true;
        }
        hint("%s", tr(description));
    };
    if (!mixed && !both) {
        gearOption(N_("Start in Gear"), N_("Start compatible fighters in their assigned Gears."),
                   "##start-in-gear", startInGear);
        gearOption(N_("Enable Gear"), N_("Let both players call an assigned Gear during a fight."),
                   "##call-gear", callGear);
        gearOption(N_("Allow dismounting"), N_("Use Call Gear again to return to fighting on foot."),
                   "##exit-gear", allowExitGear);
    }
    loadout.mixed = mixed;
    loadout.startInGear = mixed || both ? 0 : startInGear;
    loadout.callGear = mixed || both ? 0 : callGear;
    loadout.allowExitGear = mixed || both ? 0 : allowExitGear;
    bool usesAssignedGears = loadout.callGear || loadout.startInGear;
    if (!online || !mixed || ownSide == 0) stagePicker();
    unsigned char stage = pcArenaStageSetting() > 0 ? pcArenaStageSetting() - 1 : 0;
    changed |= stage != review.current.loadout.stage;
    review.current.loadout.stage = stage;
    int party[3] = {0, 2, 255}; // hidden by the enemy-team battle when both sides use enemies
    XgPartyRecord record{}, second{};
    bool partyOk;
    if (mixed && online) {
        partyOk = arenaSavesPanel(0, &record);
        if (ownRecord) *ownRecord = record;
    } else if (mixed) {
        // One player may bring no party: that side is then its enemies only, with items of its own
        // (system/arena_roster.c pcArenaRosterCheckMixed; a local match's: online each player brings a
        // party). Not both: two teams of enemies are the Custom teams page's.
        for (int player = 0; player < 2; player++) {
            opt::row(player == 0 ? N_("Player 1: enemies only") : N_("Player 2: enemies only"));
            if (skin::checkbox(player == 0 ? "##p1-enemies-only" : "##p2-enemies-only", &mixedEnemiesOnly[player])) {
                sfx::play(sfx::CHOOSE);
                if (mixedEnemiesOnly[player]) mixedEnemiesOnly[!player] = false;
                changed = true;
            }
            hint("This player brings no party: that side is the enemies added for it, with the items "
                 "chosen for it.");
        }
        const bool bothParties = !mixedEnemiesOnly[0] && !mixedEnemiesOnly[1];
        partyOk = mixedEnemiesOnly[0] || arenaSavesPanel(1, &record, false, bothParties);
        bool secondOk = mixedEnemiesOnly[1] || arenaSavesPanel(2, &second, false, bothParties);
        partyOk = partyOk && secondOk;
    } else {
        partyOk = both || online || arenaSavesPanel(1, &record);
    }
    if (record.m3_count) {
        for (int i = 0; i < 3; i++) party[i] = record.m4_members[i];
    }
    changed |= memcmp(review.current.party, party, sizeof(party)) != 0 ||
               memcmp(&review.current.record, &record, sizeof record) != 0 ||
               memcmp(&review.current.secondRecord, &second, sizeof second) != 0;
    memcpy(review.current.party, party, sizeof(party));
    review.current.record = record;
    review.current.secondRecord = second;
    int members[2] = {0, 0}; // mixed teams: the saved characters on each side, beside its enemies
    if (mixed && online) {
        members[ownSide] = record.m3_count;
    } else if (mixed) {
        members[0] = record.m3_count;
        members[1] = second.m3_count;
    }
    opt::row(N_("Filter by enemy"));
    ImGui::SetNextItemWidth(-1);
    ImGui::InputText("##custom-enemy-filter", filter, sizeof(filter));
    hint("Filter the enemy choices by name.");
    int firstSide = mixed ? (online ? ownSide : 0) : both ? 0 : 1;
    int sideEnd = mixed && online ? ownSide + 1 : 2;
    for (int side = firstSide; side < sideEnd; side++) {
        opt::plain();
        ArenaEnemyTeam& team = review.current.loadout.side[side];
        int cap = pcArenaSideCap(side, members[side]);
        ImGui::PushID(side);
        opt::group(side == 0 ? N_("Player 1 enemies") : N_("Player 2 enemies"));
        opt::row(N_("Enemy"));
        const char* chosen = selected[side] < 0 ? tr("Choose an enemy")
                             : beasts[selected[side]].name[0] ? beasts[selected[side]].name : tr("Enemy");
        if (skin::beginCombo("##enemy", chosen, ImGuiComboFlags_HeightLarge)) {
            for (int i = 0; i < (int)beasts.size(); i++) {
                const auto& b = beasts[i];
                std::string name = b.name;
                std::string query = filter;
                auto lower = [](unsigned char ch) { return (char)tolower(ch); };
                std::transform(name.begin(), name.end(), name.begin(), lower);
                std::transform(query.begin(), query.end(), query.begin(), lower);
                if (name.find(query) == std::string::npos) continue;
                char label[110];
                snprintf(label, sizeof(label), "%s (%d.%d)##enemy%d",
                         b.name[0] ? b.name : tr("Enemy"), b.set, b.type, i);
                if (skin::comboItem(label, selected[side] == i)) selected[side] = i;
                if (selected[side] == i) ImGui::SetItemDefaultFocus();
            }
            skin::endCombo();
        }
        hint("Choose the enemy to add to this team.");
        changed |= arenaEnemyQuantity(team, quantities[side], cap, selected[side] < 0 ? nullptr : &beasts[selected[side]]);
        for (int i = 0; i < team.count; i++) {
            ArenaEnemy id = team.enemy[i];
            auto found = std::find_if(beasts.begin(), beasts.end(), [id](const XgBeast& b) {
                return b.set == id.bank && b.type == id.type;
            });
            char name[110];
            snprintf(name, sizeof name, "%d. %s", i + 1,
                     found != beasts.end() && found->name[0] ? found->name : tr("Enemy"));
            opt::row(name);
            ImGui::PushID(i);
            bool remove = ImGui::SmallButton(tr("Remove"));
            ImGui::PopID();
            hint("Remove %s from this team.", name);
            if (remove) {
                pcArenaTeamRemove(&team, i);
                i--;
                changed = true;
                continue;
            }
            if (usesAssignedGears) {
                opt::row(N_("Gear"));
                ArenaEnemy gear = team.gear[i];
                bool assigned = (team.gearSlots & (1 << i)) != 0;
                auto choice = std::find_if(gears.begin(), gears.end(), [gear](const XgBeast& b) {
                    return b.set == gear.bank && b.type == gear.type;
                });
                ImGui::PushID(i);
                if (skin::beginCombo("##gear", assigned && choice != gears.end() ? choice->name : tr("No Gear assigned"),
                                     ImGuiComboFlags_HeightLarge)) {
                    if (skin::comboItem(tr("No Gear assigned"), !assigned)) {
                        team.gearSlots &= ~(1 << i);
                        changed = true;
                    }
                    for (const auto& b : gears) {
                        char label[100];
                        snprintf(label, sizeof(label), "%s (%d.%d)",
                                 b.name[0] ? b.name : tr("Gear"), b.set, b.type);
                        bool current = assigned && b.set == gear.bank && b.type == gear.type;
                        if (skin::comboItem(label, current)) {
                            team.gear[i] = ArenaEnemy{(unsigned char)b.set, (unsigned char)b.type};
                            team.gearSlots |= 1 << i;
                            changed = true;
                        }
                        if (current) ImGui::SetItemDefaultFocus();
                    }
                    skin::endCombo();
                }
                ImGui::PopID();
                hint("Assign a Gear to %s.", name);
            }
            changed |= arenaEnemyStats(team, i, name);
        }
        // Online both sides bring saved parties, regardless of the local enemies-only checkboxes.
        if (mixed && (online || !mixedEnemiesOnly[side])) {
            if (memchr(team.items, 0, sizeof team.items) != team.items ||
                memcmp(team.items, team.items + 1, sizeof team.items - 1) != 0) {
                memset(team.items, 0, sizeof team.items); // left from the Custom teams page, or the box unticked
                changed = true;
            }
            ImGui::PopID();
            continue;
        }
        opt::plain();
        markBlock();
        bool showItems = ImGui::CollapsingHeader(tr("Use items from a save"));
        int itemTypes = 0;
        for (unsigned char count : team.items) itemTypes += count != 0;
        hint("Item types available in battle: %d", itemTypes);
        if (showItems && online && side == 0) {
            hint("Player 1 chooses their own items.");
        } else if (showItems) {
            static_assert(ARENA_ROSTER_ITEMS == XG_PARTY_ITEMS);
            const uint8_t* save = arenaItemSavePicker(side);
            opt::plain();
            ImGui::BeginDisabled(save == nullptr || team.count == 0);
            if (ImGui::Button(tr("Use this save's items"))) {
                changed |= xgPartyReadItems(save, team.items) != 0;
            }
            ImGui::EndDisabled();
            if (itemTypes != 0) {
                ImGui::SameLine();
                if (ImGui::Button(tr("Clear items"))) {
                    memset(team.items, 0, ARENA_ROSTER_ITEMS);
                    changed = true;
                }
            }
        }
        ImGui::PopID();
    }
    if (changed) {
        pcArenaLoadoutChanged(&review);
        error = nullptr;
    }
    bool canApprove = partyOk && pcArenaTeamsReady(&loadout, both, online, members) != 0;
    if (online) {
        rosterCode[0] = '\0';
        memset(loadout.side[0].items, 0, sizeof loadout.side[0].items);
        if (canApprove) pcArenaLoadoutEncode(&loadout, party, rosterCode);
        return;
    }
    opt::plain();
    markBlock();
    ImGui::BeginDisabled(!canApprove);
    if (ImGui::Button(tr("Review enemy stats"))) {
        reviewing = pcArenaLoadoutEncode(&review.current.loadout, party, localDraft) != 0;
        pcArenaLoadoutChanged(&review);
        pcArenaConfirmBegin(&pads);
    }
    ImGui::EndDisabled();
}

const XgVersusFormation* formationPicker(FormationChoice& choice, bool practice = false) {
    opt::row(N_("Enemy formation"));
    const char* path = cdSwapPath(0);
    if (formations.disc != (path ? path : "")) { // another disc in the drive: its tables
        if (formations.scan != nullptr) xgVersusScanFree(formations.scan);
        formations = {};
        formations.disc = path ? path : "";
    }
    if (!formations.scanned) {
        if (formations.scan == nullptr) formations.scan = xgVersusScanBegin();
        if (formations.scan == nullptr || xgVersusScanStep(formations.scan, 12)) {
            if (formations.scan != nullptr) {
                XgVersusFormation* l = nullptr;
                int n = xgVersusScanResult(formations.scan, &l);
                if (n > 0) formations.list.assign(l, l + n);
                free(l);
                xgVersusScanFree(formations.scan);
                formations.scan = nullptr;
            }
            formations.scanned = true;
        } else {
            ImGui::ProgressBar((float)xgVersusScanProgress(formations.scan), ImVec2(-1, 0), tr("Reading the battles"));
            if (practice) {
                // The picker is the first row. Give its progress bar the same navigation ID
                // so focus stays here as the list appears, unless the player has moved on.
                const ImRect bar(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
                const ImGuiID id = ImGui::GetID("##versuslist");
                if (ImGui::ItemAdd(bar, id)) ImGui::RenderNavCursor(bar, id);
            }
            return nullptr;
        }
    }
    if (formations.list.empty()) {
        ImGui::TextUnformatted(tr("Unavailable"));
        hint("No battles found on the disc in the drive.");
        return nullptr;
    }
    const char* preview = choice.selected < 0 ? tr("Choose an enemy formation.") : formations.list[choice.selected].label;
    if (skin::beginCombo("##versuslist", preview, ImGuiComboFlags_HeightLarge)) {
        for (int i = 0; i < (int)formations.list.size(); i++) {
            const XgVersusFormation& f = formations.list[i];
            if (!matches(f, choice.filter)) continue;
            char label[160];
            snprintf(label, sizeof label, "%s##f%d", f.label, i);
            if (skin::comboItem(label, choice.selected == i)) {
                if (choice.selected != i) sfx::play(sfx::CHOOSE);
                choice.selected = i;
            }
            if (choice.selected == i) ImGui::SetItemDefaultFocus();
        }
        skin::endCombo();
    }
    const XgVersusFormation* selected = choice.selected < 0 ? nullptr : &formations.list[choice.selected];
    if (selected) hint("%s. Battle table %d, config %d.", selected->label, selected->table, selected->config);
    else hint("Choose an enemy formation.");
    opt::row(N_("Filter by enemy"));
    ImGui::SetNextItemWidth(-1);
    ImGui::InputText("##versusfilter", choice.filter, sizeof choice.filter);
    hint("Filter the formations by enemy name.");
    return selected;
}

bool versusStatus(void (*resumeGame)()) {
    int kind = 0;
    int match = pcArenaMatchPhase(&kind);
    if (match != ARENA_PHASE_IDLE &&
        (kind == ARENA_MATCH_VERSUS || kind == ARENA_MATCH_MIRROR || kind == ARENA_MATCH_PARTY || kind == ARENA_MATCH_ROSTER)) {
        matchState(match, resumeGame);
        return true;
    }
    int table = 0, config = 0;
    int phase = pcVersusPhase(&table, &config);
    if (phase == ARENA_PHASE_PENDING) {
        ImGui::TextUnformatted(tr("Asked: the battle starts as soon as you are free to walk around in a field."));
        if (ImGui::Button(tr("Cancel##versus"))) {
            sfx::play(sfx::BACK);
            pcVersusCancel();
        }
        return true;
    }
    if (phase != ARENA_PHASE_IDLE) {
        ImGui::TextUnformatted(tr("In a versus battle."));
        return true;
    }
    return false;
}

// The COM's level (arena_com_level; Battling's COM LEVEL), for every battle
// mode where a COM fights.
void comLevelOption(bool plays = false, bool first = false) {
    static const char* const levels[] = {N_("Easy"), N_("Normal"), N_("Hard")};
    int level = pcArenaComLevelSetting();
    opt::row(first ? N_("COM 1 level") : N_("COM level")); // (`first`: beside another COM's own row)
    if (skin::beginCombo("##com-level", tr(levels[level]))) {
        for (int i = 0; i < 3; i++) {
            if (skin::comboItem(tr(levels[i]), level == i) && level != i) {
                pcArenaSetComLevel(i);
                sfx::play(sfx::CHOOSE);
            }
            if (level == i) ImGui::SetItemDefaultFocus();
        }
        skin::endCombo();
    }
    if (plays) hint("How well the COM plays."); // (a minigame's)
    else hint("How well the COM fights.");
}

// COM sides (xg-9rjj.2; system/arena.h): each side of a versus battle a
// player's or the COM's, the COM's level, and whether its turns show its
// choices. Online they are the host's.
void comSideOptions() {
    static const char* const who[2][2] = {{N_("Player 1"), N_("COM")}, {N_("Player 2"), N_("COM")}};
    static const char* const rows[2] = {N_("Side 1 fights by"), N_("Side 2 fights by")};
    static const char* const ids[2] = {"##side1-com", "##side2-com"};
    bool any = false;
    for (int side = 0; side < 2; side++) {
        int com = pcVersusComSetting(side) != 0;
        opt::row(rows[side]);
        if (skin::beginCombo(ids[side], tr(who[side][com]))) {
            for (int i = 0; i < 2; i++) {
                if (skin::comboItem(tr(who[side][i]), com == i) && com != i) {
                    pcVersusSetCom(side, i);
                    sfx::play(sfx::CHOOSE);
                }
                if (com == i) ImGui::SetItemDefaultFocus();
            }
            skin::endCombo();
        }
        hint(side == 0 ? "Who commands the first side: Player 1, or the COM."
                       : "Who commands the second side: Player 2, or the COM.");
        any |= pcVersusComSetting(side) != 0;
    }
    if (!any) return;
    comLevelOption();
    opt::row(N_("Show COM turns"));
    bool show = pcArenaComShowSetting() != 0;
    if (skin::checkbox("##com-show", &show)) {
        sfx::play(sfx::CHOOSE);
        pcArenaSetComShow(show);
    }
    hint("On, a COM fighter opens its command ring and makes its choices at a player's pace. Off, it acts at once.");
}

void partyRulesOption() {
    opt::row(N_("Equal party rules"));
    bool equal = pcVersusPartyRulesSetting() != 0;
    if (skin::checkbox("##party-rules", &equal)) {
        sfx::play(sfx::CHOOSE);
        pcVersusSetPartyRules(equal);
    }
    hint("Give Player 2's party the same attack bonuses as Player 1's. Called Gears take free spots and fallen allies "
         "keep theirs. Leave off for older replays.");
}

void versusGearOptions() {
    opt::row(N_("Start in Gear"));
    bool startsInGear = pcVersusGearsSetting() != 0;
    if (skin::checkbox("##party-gears", &startsInGear)) {
        sfx::play(sfx::CHOOSE);
        pcVersusSetGears(startsInGear);
    }
    hint("Start compatible fighters in their assigned Gears.");

    opt::row(N_("Enable Gear"));
    bool call = pcVersusCallGearSetting() != 0;
    if (skin::checkbox("##call-gear", &call)) {
        sfx::play(sfx::CHOOSE);
        pcVersusSetCallGear(call);
    }
    hint("Let the party call its Gears in formations that support them.");

    opt::row(N_("Allow dismounting"));
    bool exit = pcVersusExitGearSetting() != 0;
    if (skin::checkbox("##exit-gear", &exit)) {
        sfx::play(sfx::CHOOSE);
        pcVersusSetExitGear(exit);
    }
    hint("Use Call Gear again to return to fighting on foot.");
}

// A battle was asked for: the page shatters into it and the game goes on, or the refusal sounds.
bool battleAsked(bool started, void (*resumeGame)()) {
    if (!started) {
        sfx::play(sfx::BUZZ);
        return false;
    }
    needsArenaPicture = true;
    sfx::play(sfx::CHOOSE);
    resumeGame();
    return true;
}

void versusFormation(bool practice, void (*resumeGame)()) {
    const XgVersusFormation* formation = formationPicker(formations.local, practice);
    versusGearOptions();
    XgPartyRecord record;
    bool partyOk = arenaSavesPanel(1, &record);
    const char* why = nullptr;
    bool available = pcArenaMatchAvailable(&why) != 0;
    opt::plain();
    markBlock();
    ImGui::BeginDisabled(!available || formation == nullptr || !partyOk);
    if (ImGui::Button(tr(practice ? "Start" : "Fight"))) {
        battleAsked(practice ? pcArenaMatchStartPractice(formation->table, formation->config, &record)
                             : pcArenaMatchStartSaved(ARENA_MATCH_VERSUS, formation->table, formation->config, &record),
                    resumeGame);
    }
    ImGui::EndDisabled();
    availability(available, why);
}

bool customEnemyTeams(bool& custom) {
    opt::row(N_("Enemy team"));
    if (skin::beginCombo("##enemy-team", tr(custom ? "Custom teams" : "Preset formation"))) {
        const bool wasCustom = custom;
        if (skin::comboItem(tr("Preset formation"), !wasCustom)) {
            custom = false;
            sfx::play(sfx::CHOOSE);
        }
        if (!wasCustom) ImGui::SetItemDefaultFocus();
        if (skin::comboItem(tr("Custom teams"), wasCustom)) {
            custom = true;
            sfx::play(sfx::CHOOSE);
        }
        if (wasCustom) ImGui::SetItemDefaultFocus();
        skin::endCombo();
    }
    hint("Choose an existing enemy formation or build custom teams.");
    return custom;
}

void versusBlock(void (*resumeGame)()) {
    if (versusStatus(resumeGame)) return;
    if (opt::beginSubmenu("formation", N_("Enemy battle"), nullptr,
                          N_("Fight preset enemy formations or build custom teams for two players."))) {
        static bool custom = false;
        customEnemyTeams(custom);
        comSideOptions();
        musicPicker();
        if (custom) {
            rosterBlock(false, resumeGame);
        } else {
            opponentHpOption();
            versusFormation(false, resumeGame);
        }
        opt::endSubmenu();
    }
    if (opt::beginSubmenu("practice", N_("Practice battle"), nullptr,
                          N_("Try every command on an enemy that stands still. Nothing is used up and nobody falls. "
                             "Your own game waits unchanged."))) {
        versusFormation(true, resumeGame);
        opt::endSubmenu();
    }
    if (opt::beginSubmenu("mirror", N_("Mirror match"), nullptr,
                          N_("Player 2 commands a copy of your party, with its own command ring and copy of your items."))) {
        comSideOptions();
        musicPicker();
        opponentHpOption();
        stagePicker();
        versusGearOptions();
        partyRulesOption();
        mirrorBlock(resumeGame);
        opt::endSubmenu();
    }
    if (opt::beginSubmenu("local-party", N_("Party vs party"), nullptr,
                          N_("Each player controls a party of their own, from a memory card save or of ready-made heroes."))) {
        comSideOptions();
        musicPicker();
        opponentHpOption();
        stagePicker();
        versusGearOptions();
        partyRulesOption();
        partyBlock(resumeGame);
        opt::endSubmenu();
    }
    if (opt::beginSubmenu("local-mixed", N_("Mixed teams"), nullptr,
                          N_("Fight on foot with characters and enemies on either team."))) {
        comSideOptions();
        musicPicker();
        partyRulesOption();
        rosterBlock(false, resumeGame, true);
        opt::endSubmenu();
    }
}

enum OnlineMatch { OnlineBattling, OnlineVersus, OnlineParty, OnlineCustom, OnlineMixed, OnlineMinigame };

// The card table's own players, in the opponents' order: a side's look there, and how its COM plays.
const char* const cardPlayerNames[MINIGAME_CARD_OPPONENTS] = {
    N_("Boy at the supply entrance"), N_("Man in the beer hall"), N_("Big Joe"), N_("Queenie"), N_("Kanna")};

// How the card game's COM plays (minigame_cards_opponent): like one of the game's own card players, whoever it
// plays as. `com`: the COM plays (else no row: the number as set). `second`: the port's COM plays the other
// side, so this one is named apart.
int cardOpponentRow(bool com, bool second = false) {
    int opponent = pcMinigameCardsOpponentSetting();
    if (!com) return opponent;
    opt::row(second ? N_("COM 2 plays like") : N_("COM plays like"));
    if (skin::beginCombo("##minigame-opponent", tr(cardPlayerNames[opponent]))) {
        for (int i = 0; i < MINIGAME_CARD_OPPONENTS; i++) {
            if (skin::comboItem(tr(cardPlayerNames[i]), opponent == i) && opponent != i) {
                pcMinigameSetCardsOpponent(i);
                sfx::play(sfx::CHOOSE);
            }
            if (opponent == i) ImGui::SetItemDefaultFocus();
        }
        skin::endCombo();
    }
    hint("How the COM plays: like one of the game's own card players, from the easiest to the hardest.");
    return pcMinigameCardsOpponentSetting();
}

// Who plays a side of a minigame (system/minigame.h "Seats"; minigame_side1, minigame_side2, or `stored` for an
// online session's, which the host sets for that session): a player, the COM where one can play that side, or
// off line, on the second side of a minigame the story plays alone, nobody. The seat chosen.
int minigameSeatRow(int game, int side, int seat, bool online, int* stored = nullptr) {
    static const char* const rows[2] = {N_("Side 1 is played by"), N_("Side 2 is played by")};
    static const char* const ids[2] = {"##minigame-side1", "##minigame-side2"};
    static const char* const who[2][3] = {{N_("Player 1"), N_("COM"), N_("Nobody")}, {N_("Player 2"), N_("COM"), N_("Nobody")}};
    bool offered[3] = {true, (pcMinigameComSides(game) & (1 << side)) != 0,
                       side == 1 && !online && pcMinigameAlone(game) != 0};
    opt::row(rows[side]);
    if (skin::beginCombo(ids[side], tr(who[side][seat]))) {
        for (int i = 0; i < 3; i++) {
            if (!offered[i]) continue;
            if (skin::comboItem(tr(who[side][i]), seat == i) && seat != i) {
                if (stored != nullptr) *stored = i;
                else pcMinigameSetSeat(side, i);
                seat = i;
                sfx::play(sfx::CHOOSE);
            }
            if (seat == i) ImGui::SetItemDefaultFocus();
        }
        skin::endCombo();
    }
    return seat;
}

// Who plays a minigame (minigame_player1, minigame_player2; system/minigame.h): any of the game's characters,
// whoever has joined. The row shows who a match asked now starts with: the party's own until one is chosen.
// `taken`: the other side's character, which is not offered (-1: none). `joiner`: player 2 on a machine of
// their own (an online session's: system/netplay.c "Who plays"). `com`: the COM plays that side; `coms`: and
// the other side too, each with a row.
void minigameCharacterRow(int player, int current, int taken, bool joiner = false, bool com = false,
                          int looks = MINIGAME_CHARACTERS, bool coms = false) {
    static const char* const rows[2] = {N_("Player 1 plays as"), N_("Player 2 plays as")};
    static const char* const both[2] = {N_("COM 1 plays as"), N_("COM 2 plays as")};
    static const char* const ids[2] = {"##minigame-player1", "##minigame-player2"};
    // the eleven, then (at the card table) its own card players
    auto name = [](int c) { return c < MINIGAME_CHARACTERS ? memberNames[c] : cardPlayerNames[c - MINIGAME_CHARACTERS]; };
    opt::row(com && coms ? both[player] : com ? N_("COM plays as") : rows[player]);
    if (skin::beginCombo(ids[player], tr(name(current)))) {
        for (int c = 0; c < looks; c++) {
            if (c == taken) continue;
            if (skin::comboItem(tr(name(c)), current == c) && current != c) {
                pcMinigameSetCharacter(player, c);
                sfx::play(sfx::CHOOSE);
            }
            if (current == c) ImGui::SetItemDefaultFocus();
        }
        skin::endCombo();
    }
    if (com) {
        hint("The COM's character.");
    } else if (player == 0) {
        hint("Player 1's character. Until you choose one, it is your party's leader.");
    } else if (joiner) {
        hint("Your character in the card game and the fair's games. Until you choose one, it is your party's "
             "leader. One of the card game's own players plays only there. If the host plays the same "
             "character, the game picks another for you.");
    } else if (looks > MINIGAME_CHARACTERS) {
        hint("Player 2's character. Until you choose one, it is one of the card game's own players.");
    } else {
        hint("Player 2's character. Until you choose one, it is your party's second member, or Elly.");
    }
}

// An online minigame's seats, the host's for the session (both sides a player's until changed), and what they
// make of the page: each side's seat as the minigame chosen has it.
int onlineSeats[2] = {MINIGAME_SEAT_PLAYER, MINIGAME_SEAT_PLAYER};

int onlineSeat(int game, int side) {
    return onlineSeats[side] == MINIGAME_SEAT_COM && (pcMinigameComSides(game) & (1 << side)) ? MINIGAME_SEAT_COM
                                                                                           : MINIGAME_SEAT_PLAYER;
}

// An online minigame's characters, each side's own: the host's rows are the first side's (a player's or the
// COM's, in the minigame it hosts, where that has a choice) and the second side's where the COM plays it; the
// joiner's is their own, for a minigame that has one for player 2. `as`: this side's character, and for the
// host the second side's COM's, each its id plus one, 0 where there is none to choose.
void onlineMinigameCharacters(bool host, int as[2]) {
    int game = pcMinigameGameSetting();
    int who[2] = {-1, -1};
    as[0] = as[1] = 0;
    if (!host) {
        int named = pcMinigameCharacterSetting(MINIGAME_CARDS, 1); // (whichever minigame the host has)
        pcMinigameWho(MINIGAME_METRONOME, 0, pcArenaGameLoaded(), who); // (the party's leader)
        if (named >= 0) who[0] = named;
        minigameCharacterRow(1, who[0], -1, true, false, MINIGAME_LOOKS(MINIGAME_CARDS));
        as[0] = who[0] + 1;
        return;
    }
    int seat[2] = {onlineSeat(game, 0), onlineSeat(game, 1)};
    int terms = pcMinigameTermsSeats(game, pcMinigameOpponentSetting(game), seat[0], seat[1]);
    int choosers = terms < 0 ? 0 : pcMinigameChoosers(game, pcMinigamePlayers(terms));
    if (choosers < 1) return;
    bool second = choosers == 2 && seat[1] == MINIGAME_SEAT_COM; // the COM's second side: the host's choice too
    int named[2] = {pcMinigameCharacterSetting(game, 0), second ? pcMinigameCharacterSetting(game, 1) : -1};
    if (named[1] == named[0]) named[1] = -1;
    pcMinigameWho(game, pcMinigameTermsAs(game, terms, named[0], named[1]), pcArenaGameLoaded(), who);
    bool coms = second && seat[0] == MINIGAME_SEAT_COM; // a row each
    minigameCharacterRow(0, who[0], -1, false, seat[0] == MINIGAME_SEAT_COM, pcMinigameLooks(game), coms);
    as[0] = who[0] + 1;
    if (second) {
        minigameCharacterRow(1, who[1], who[0], false, true, pcMinigameLooks(game), coms);
        as[1] = who[1] + 1;
    }
}

struct {
    bool loaded = false;
    bool host = true;
    char code[64] = "";
    char address[256] = "";
    int port = 7461;
    int delay = 3;
    bool joinerPicks = true;
    bool custom = false;     // the active session's mode
    bool started = false;    // one was asked for since its page was drawn last
    XgPartyRecord record;    // this machine's party (the online browser's)
} O;

// Why the last session ended (netplay.c's word on its status line).
void endText(const char* d, char* out, size_t size) {
    const char* rest = strchr(d, ' ');
    rest = rest != nullptr ? rest + 1 : "";
    struct {
        const char* word;
        const char* text;
    } const ends[] = {
        {"battling", N_("Battling was left (EXIT in its menu).")},
        {"versus p1", N_("The versus battle is over: player 1 (the host) won.")},
        {"versus p2", N_("The versus battle is over: player 2 won.")},
        {"versus escaped", N_("The versus battle is over: player 1 (the host) escaped.")},
        {"leave", N_("A player chose Leave at the match's end.")},
        {"left", N_("The other player left.")},
        {"startingtimeout", N_("The other player's game did not finish connecting.")},
        {"silent", N_("The other player stopped answering.")},
        {"quit", N_("The session's window was closed.")},
        {"nobody", N_("Nobody joined in time.")},
        {"noanswer", N_("No answer from the host: check the address, the port, the host's firewall and the code.")},
        {"build", N_("The host runs another version of the game: both players need the same one.")},
        {"region", N_("The host plays the other region's game (US/JP).")},
        {"busy", N_("The host is busy.")},
        {"pick", N_("Select Versus battle and choose an enemy formation, then join again.")},
        {"mode", N_("The host is playing a different match type. Ask them to host Gear Battling.")},
        {"notminigame", N_("The host is playing a different match type. Ask them to host a minigame.")},
        {"minigame", N_("The host is hosting a minigame. Select Minigames and Online play, then join again.")},
        {"disc", N_("The other player's disc is not the same as yours.")},
        {"disc1", minigameDisc1},
        {"parked", N_("Return to your game before starting another extra mode.")},
        {"loadout", N_("Both players need to approve the same valid custom loadout.")},
        {"noparty", N_("Select Party vs party and choose a party, then join again.")},
        {"stage", N_("The host's battle stage is not one of this game's.")},
        {"address", N_("The address is not host:port, or that host is unknown.")},
        {"error", N_("The network could not be used (is the port in use?).")},
    };
    for (const auto& e : ends) {
        if (strncmp(d, e.word, strlen(e.word)) == 0 && (d[strlen(e.word)] == '\0' || d[strlen(e.word)] == ' ')) {
            snprintf(out, size, "%s", tr(e.text));
            if (strcmp(e.word, "disc") == 0) {
                size_t n = strlen(out);
                snprintf(out + n, size - n, " %s",
                         tr("A disc with a mod that changes the game plays only against the same disc image; "
                            "translations play against anyone."));
            }
            return;
        }
    }
    // party vs party: "<word> <reason> <character id>" (netplay.c's header)
    int reason = 0, member = 255;
    char why[320];
    if (sscanf(d, "partyrefused %d %d", &reason, &member) >= 1) {
        arenaPartyReason(reason, member, why, sizeof why);
        snprintf(out, size, tr("The other player's game refused your party: %s"), why);
        return;
    }
    if (sscanf(d, "peerparty %d %d", &reason, &member) >= 1) {
        arenaPartyReason(reason, member, why, sizeof why);
        snprintf(out, size, tr("The host's party could not be used here: %s"), why);
        return;
    }
    if (sscanf(d, "ownparty %d %d", &reason, &member) >= 1) {
        arenaPartyReason(reason, member, why, sizeof why);
        snprintf(out, size, tr("Your party could not be used: %s"), why);
        return;
    }
    if (strncmp(d, "desync ", 7) == 0) {
        snprintf(out, size, tr("The two games went apart at vblank %s, so the session stopped."), rest);
        if (portDataReport()->changes > 0) {
            size_t n = strlen(out);
            snprintf(out + n, size - n, " %s",
                     tr("Your disc is modified: if its mod changes the game, the other player needs the same disc "
                        "image."));
        }
    } else if (strncmp(d, "exit ", 5) == 0) {
        snprintf(out, size, tr("The session's window closed (exit code %s)."), rest);
    } else if (strncmp(d, "start ", 6) == 0) {
        snprintf(out, size, tr("The session could not start: %s"), rest);
    } else {
        snprintf(out, size, "%s", d);
    }
}


NetplayStart draftedRoster = {};
bool reviewingDraft;
bool rosterLobbyError;

// The status page replaces the setup controls in the same pane. When the
// focused control disappears, let navigation pick the first available action.
void focusLobbyActions(const char* first, const char* second = nullptr) {
    ImGuiWindow* pane = ImGui::GetCurrentWindow();
    ImGuiContext& g = *ImGui::GetCurrentContext();
    if (g.NavWindow == pane && g.NavCursorVisible && g.NavId && g.NavId != pane->GetID(first) &&
        (!second || g.NavId != pane->GetID(second))) {
        ImGui::NavInitWindow(pane, true);
    }
}

// An online match to launch once this frame's picture is taken (arenaFinishMenuFrame): the menu
// shatters into it.
void launchOnline(const NetplayStart& start) {
    nextOnlineMatch = start;
    needsArenaPicture = launchAfterArenaPicture = O.started = true;
}

bool reviewOnlineRoster() {
    // The lobby read, and its outcome decided, before anything is drawn (system/arena_rules.c): when
    // both players confirmed, each launches the agreed match. This frame still shows the agreed stats
    // (its picture is the shatter's).
    ArenaLobby lobby;
    if (pcArenaLobbyPoll(&lobby)) launchOnline(lobby.agreed);
    const int state = lobby.state;
    const NetplayStart& agreed = lobby.agreed;
    const char* proposal = lobby.proposal;
    const char* detail = lobby.detail;
    if (state == NETPLAY_ROSTER_IDLE && !reviewingDraft && !rosterLobbyError) return false;

    markBlock();
    const bool review = state == NETPLAY_ROSTER_REVIEW || reviewingDraft;
    const char* close = tr(reviewingDraft ? "Back to teams" : "Close lobby");
    if (review) {
        ImGui::SeparatorText(tr("Review enemy stats"));
        const char* roster = reviewingDraft ? draftedRoster.roster : proposal;
        bool canConfirm = rosterPlayable(roster);
        if (reviewingDraft) showRosterReview(roster, draftedRoster.record);
        else showRosterReview(roster, agreed.record, agreed.secondRecord);
        const char* confirm = reviewingDraft ? tr("Propose loadout") : tr("Confirm loadout");
        focusLobbyActions(canConfirm ? confirm : close, close);
        ImGui::BeginDisabled(!canConfirm);
        if (ImGui::Button(confirm)) {
            if (reviewingDraft) {
                reviewingDraft = false;
                rosterLobbyError = !netplayRosterLobbyStart(&draftedRoster);
            } else {
                netplayRosterLobbyConfirm(proposal, &agreed.record, &agreed.secondRecord);
            }
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
    } else if (state == NETPLAY_ROSTER_READY) {
        // Keep the agreed stats on the last rendered frame for the shatter (launched above).
        ImGui::SeparatorText(tr("Loadout confirmed"));
        showRosterReview(agreed.roster, agreed.record, agreed.secondRecord);
        return true;
    } else if (state == NETPLAY_ROSTER_FAILED || rosterLobbyError) {
        ImGui::TextWrapped("%s", rosterLobbyError ? tr("The lobby could not start.") : tr(detail));
    } else {
        const char* waiting = proposal[0] ? "Loadout confirmed. Starting the match."
                                          : "Waiting for Player 1 to confirm the loadout.";
        if (agreed.host) waiting = proposal[0] ? "Waiting for Player 2 to confirm the loadout."
                                                   : "Waiting for Player 2 to propose a loadout.";
        ImGui::TextUnformatted(tr(waiting));
        if (!agreed.host && proposal[0]) showRosterReview(proposal, agreed.record, agreed.secondRecord);
    }
    if (!review) focusLobbyActions(close);
    if (ImGui::Button(close)) {
        reviewingDraft = rosterLobbyError = false;
        netplayRosterLobbyStop();
    }
    return true;
}

bool onlineStatus() {
    int state = netplaySessionState();
    if (netplayActive() && state == NETPLAY_IDLE) {
        markBlock();
        ImGui::TextUnformatted(tr("Online match in progress."));
        hint("At the end of a match, choose Rematch or Leave. EXIT in Battling closes the session.");
        return true;
    }
    char line[512];
    if (state != NETPLAY_IDLE && state != NETPLAY_OVER) {
        const char* d = netplaySessionDetail();
        switch (state) {
        case NETPLAY_HOSTING:
            snprintf(line, sizeof line, tr("Waiting for player 2 on UDP port %s. They join with your address, this "
                                           "port and the code."), d);
            break;
        case NETPLAY_JOINING:
            snprintf(line, sizeof line, tr("Joining %s..."), d);
            break;
        case NETPLAY_LOADING:
            snprintf(line, sizeof line, "%s", tr("Starting the match. Waiting for both games to finish loading."));
            break;
        case NETPLAY_CONNECTED:
            snprintf(line, sizeof line, tr("Playing with %s (input delay %d). They see your address, as you see "
                                           "theirs."), d, netplaySessionDelay());
            break;
        default:
            snprintf(line, sizeof line, "%s", tr("Starting the session..."));
            break;
        }
        textLines(line);
        int refusedReason = 0, refusedMember = 255;
        if (state == NETPLAY_HOSTING && netplaySessionRefusedParty(&refusedReason, &refusedMember)) {
            ImGui::PushStyleColor(ImGuiCol_Text, skin::textWarning);
            if (O.custom) {
                ImGui::TextWrapped("%s", tr("The joining player approved a different loadout. Waiting for a match."));
            } else {
                char why[320];
                arenaPartyReason(refusedReason, refusedMember, why, sizeof why);
                ImGui::TextWrapped(tr("A player joined with a party that cannot be used, and was refused (they "
                                      "see why): %s Waiting for another."), why);
            }
            ImGui::PopStyleColor();
        }
        if (netplaySessionPaused()) ImGui::TextUnformatted(tr("The other player paused."));
        if (netplaySessionLost()) {
            textLines("The connection is lost: the session waits for it to come back (up to a minute), then "
                      "goes on where it stopped.");
        }
        markBlock();
        const char* end = tr("End the session");
        focusLobbyActions(end);
        if (ImGui::Button(end)) {
            sfx::play(sfx::BACK);
            netplaySessionStop();
        }
        hint("End the match for both players and return to the paused game.");
        return true;
    }
    return reviewOnlineRoster();
}

// Show the controls for the selected match type.
void onlineBlock(OnlineMatch mode) {
    if (!O.loaded) {
        O.loaded = true;
        // Clamped as the widgets below clamp an edit: a value edited by hand in settings.ini never reaches a session.
        O.port = netplaySavedPort(settingsGet("netplay_port"));
        O.delay = netplaySavedDelay(settingsGet("netplay_delay"));
        const char* a = settingsGet("netplay_address");
        if (a != nullptr) snprintf(O.address, sizeof O.address, "%s", a);
    }
    int state = netplaySessionState();
    if (state == NETPLAY_OVER) {
        opt::plain();
        markBlock();
        char why[400], line[512];
        endText(netplaySessionDetail(), why, sizeof why);
        snprintf(line, sizeof line, tr("The last session: %s"), why);
        textLines(line);
        // (one that was refused at once leaves a long page at its button, far below this line)
        if (O.started) ImGui::SetScrollY(0.0f);
        O.started = false;
    }
    opt::row(N_("Connection"));
    if (skin::beginCombo("##netplay-role", tr(O.host ? "Host (player 1)" : "Join (player 2)"))) {
        const bool wasHost = O.host;
        if (skin::comboItem(tr("Host (player 1)"), wasHost)) O.host = true;
        if (wasHost) ImGui::SetItemDefaultFocus();
        if (skin::comboItem(tr("Join (player 2)"), !wasHost)) O.host = false;
        if (!wasHost) ImGui::SetItemDefaultFocus();
        skin::endCombo();
    }
    if (mode == OnlineMinigame && !O.host) {
        hint("Use the same game version, disc and session code. The host chooses the minigame.");
    } else {
        hint("Use the same game version, disc and session code.");
    }
    // A modified disc (system/gamedata.h, xg-mrj.4.10): the other player needs that very image.
    if (const char* format = onlineDiscText()) {
        ImGui::PushStyleColor(ImGuiCol_Text, skin::textWarning); // in the game's gold, as the menu's warnings
        ImGui::TextWrapped(tr(format), portDataReport()->mod);
        ImGui::PopStyleColor();
    }
    if (mode == OnlineBattling) hint("After connecting, choose BONUS BATTLING, then Player 1 vs Player 2.");
    opt::row(N_("Session code"));
    ImGui::SetNextItemWidth(-1);
    ImGui::InputText("##netplaycode", O.code, sizeof O.code, ImGuiInputTextFlags_Password);
    hint("The same word for both players. It keeps others out of the session; it does not encrypt it.");
    if (O.host) {
        opt::row(N_("UDP port"));
        ImGui::SetNextItemWidth(-1);
        skin::inputInt("##netplay-port", &O.port, NETPLAY_PORT_MIN, NETPLAY_PORT_MAX, 1, 100);
        hint("Use a reachable UDP port. Play on the same network, over a VPN, or forward the port on the host's router.");
        opt::row(N_("Input delay"));
        ImGui::SetNextItemWidth(-1);
        skin::sliderInt("##netplay-delay", &O.delay, 1, 8, "%d", ImGuiSliderFlags_AlwaysClamp);
        hint("Vblanks between a press and what it does, the same on both screens: 2 on a home network, 3 to 6 over "
             "the internet.");
    } else {
        opt::row(N_("The host's address:port"));
        ImGui::SetNextItemWidth(-1);
        ImGui::InputText("##netplayaddress", O.address, sizeof O.address);
        hint("A name or an IPv4 address, then the port (192.168.1.20:7461); an IPv6 address goes in brackets "
             "([2001:db8::20]:7461).");
    }
    if (O.host && mode != OnlineBattling && mode != OnlineMinigame) comSideOptions(); /* the session's, as the host sets them */
    const bool mixed = mode == OnlineMixed;
    const bool custom = mode == OnlineCustom || mixed;
    const bool bringing = mode == OnlineParty || mixed || (mode == OnlineVersus && O.host);
    bool partyOk = false;
    int minigameOpponent = 0;
    int minigameAs[2] = {0, 0};
    int minigameSeats[2] = {MINIGAME_SEAT_PLAYER, MINIGAME_SEAT_PLAYER};
    const uint8_t* hostItemSave = nullptr;
    const XgVersusFormation* formation = nullptr;
    switch (mode) {
    case OnlineBattling:
        if (O.host) allGearsOption();
        break;
    case OnlineVersus:
        if (O.host) {
            opt::row(N_("Player 2 chooses the formation"));
            skin::checkbox("##joiner-picks", &O.joinerPicks);
            hint("On, Player 2 chooses the enemy formation when joining. Off, the host chooses it here.");
        }
        if (!O.host || !O.joinerPicks) formation = formationPicker(formations.online);
        if (O.host) {
            opponentHpOption();
            versusGearOptions();
            partyOk = arenaSavesPanel(0, &O.record);
        }
        break;
    case OnlineParty:
        if (O.host) {
            partyRulesOption();
            stagePicker();
            opponentHpOption();
            versusGearOptions();
        }
        partyOk = arenaSavesPanel(0, &O.record, false, O.host);
        hint("Both players bring a party of their own, from a save or of ready-made heroes. Edited saves are accepted "
             "within the game's ranges.");
        break;
    case OnlineCustom:
        if (O.host) {
            partyOk = arenaSavesPanel(0, &O.record);
            hint("Choose a party if you want to play with characters.");
            opt::plain();
            markBlock();
            hostItemSave = arenaHostItemSavePicker(ImGui::CollapsingHeader(tr("Use items from a save")));
            hint("Optional inventory for your team in enemy vs enemy.");
        } else {
            rosterBlock(true, nullptr);
        }
        break;
    case OnlineMixed:
        if (O.host) partyRulesOption();
        rosterBlock(true, nullptr, true, O.host ? 0 : 1, &O.record);
        partyOk = O.record.m3_count != 0;
        break;
    case OnlineMinigame:
        // the host's minigame and terms are the session's (who plays each side too, as the host sets the versus
        // battles' sides); the minigame's own music plays
        if (O.host) {
            int game = pcMinigameGameSetting();
            for (int side = 0; side < 2; side++) {
                minigameSeats[side] = onlineSeat(game, side);
                if (!(pcMinigameComSides(game) & (1 << side))) continue; // a player's side, with nothing to choose
                minigameSeats[side] = minigameSeatRow(game, side, minigameSeats[side], true, &onlineSeats[side]);
                hint(side == 0 ? "Who plays the first side: Player 1, or the COM."
                               : "Who plays the second side: Player 2, or the COM.");
            }
            bool own = minigameSeats[0] == MINIGAME_SEAT_COM ||
                       (minigameSeats[1] == MINIGAME_SEAT_COM && pcMinigameAlone(game)); // the port's COM plays
            if (own && game != MINIGAME_RPS) {
                comLevelOption(true, game == MINIGAME_CARDS && minigameSeats[1] == MINIGAME_SEAT_COM);
            }
            if (game == MINIGAME_CARDS) {
                minigameOpponent = cardOpponentRow(minigameSeats[1] == MINIGAME_SEAT_COM, minigameSeats[0] == MINIGAME_SEAT_COM);
            }
            else minigameOpponent = pcMinigameOpponentSetting(game); // the page's level
        }
        onlineMinigameCharacters(O.host, minigameAs);
        opt::specRow("minigame_marker");
        break;
    }
    if (O.host && mode != OnlineMinigame) musicPicker();
    // a host's minigame whose field is Disc 1's needs that disc at hand (the joiner's side is checked as it connects)
    bool discAtHand = mode != OnlineMinigame || !O.host || pcArenaMinigameReady(pcMinigameGameSetting()) != 0;
    bool ready = O.code[0] != '\0' && (!bringing || partyOk) && (!custom || (O.host && !mixed) || rosterCode[0]) &&
                 (O.host ? mode != OnlineVersus || O.joinerPicks || formation : strchr(O.address, ':') != nullptr) &&
                 discAtHand;
    const char* start = custom ? (O.host ? tr("Open lobby") : mixed ? tr("Join lobby") : tr("Review enemy stats"))
                               : (O.host ? tr("Host##netplay") : tr("Join##netplay"));
    opt::plain();
    markBlock();
    ImGui::BeginDisabled(!ready);
    if (ImGui::Button(start)) {
        NetplayStart s = {};
        s.host = O.host;
        snprintf(s.code, sizeof s.code, "%s", O.code);
        s.port = O.port;
        snprintf(s.address, sizeof s.address, "%s", O.address);
        s.delay = O.delay;
        s.progress = pcArenaAllGearsSetting() ? 1000 : netplaySessionStory();
        s.versus = O.host && mode == OnlineVersus;
        s.partyVsParty = O.host && mode == OnlineParty;
        s.battlingOnly = !O.host && mode == OnlineBattling;
        s.minigame = mode == OnlineMinigame;
        if (s.minigame && O.host) {
            s.minigameGame = pcMinigameGameSetting();
            s.minigameTerms = pcMinigameTermsSeats(s.minigameGame, minigameOpponent, minigameSeats[0], minigameSeats[1]);
            s.minigameAs2 = minigameAs[1];
        }
        if (s.minigame) s.minigameAs = minigameAs[0];
        s.hasParty = (bringing || (custom && O.host)) && partyOk;
        if (s.hasParty) s.record = O.record;
        if (const XgHeroLoadout* heroes = s.hasParty && s.partyVsParty ? arenaHostHeroes() : nullptr) {
            s.heroesFollow = 1;
            s.heroes = *heroes;
        }
        s.mixedRoster = mixed;
        s.joinerPicks = s.versus && O.joinerPicks;
        s.pick = !O.host && formation;
        if (mixed || (custom && !O.host)) memcpy(s.roster, rosterCode, sizeof(s.roster));
        if (hostItemSave != nullptr) xgPartyReadItems(hostItemSave, s.rosterHostItems);
        if (formation) {
            s.table = formation->table;
            s.config = formation->config;
        }
        if (s.versus) {
            for (int i = 0; i < 3; i++) s.party[i] = s.record.m4_members[i];
        }
        settingsDescribe("netplay_port", "Online play (F1 > Extras > Versus battle): the UDP port to host on (default 7461)");
        settingsDescribe("netplay_delay", "Online: the input delay to host with, in vblanks (1..8; default 3)");
        settingsDescribe("netplay_address", "Online: the last host joined, host:port");
        settingsSetInt("netplay_port", O.port);
        settingsSetInt("netplay_delay", O.delay);
        if (!O.host) settingsSet("netplay_address", O.address);
        settingsSave();
        O.custom = custom;
        if (custom && (O.host || mixed)) {
            rosterLobbyError = !netplayRosterLobbyStart(&s);
        } else if (custom) {
            draftedRoster = s;
            reviewingDraft = true;
        } else {
            launchOnline(s);
        }
    }
    ImGui::EndDisabled();
    if (!discAtHand) hint("%s", tr(minigameDisc1));
    else if (O.code[0] == '\0') hint("Enter the session code.");
    else if (!O.host && strchr(O.address, ':') == nullptr) hint("Enter the host's address and port.");
    else if (bringing && !partyOk) hint("Choose a party: a memory card save or ready-made heroes.");
    else if ((mixed || (custom && !O.host)) && !rosterCode[0]) hint("Build a valid loadout to review it.");
    else if (!ready) hint("Choose an enemy formation or let Player 2 choose.");
    else if (mixed) hint("Each player chooses their own team. Both players review the matchup before confirming.");
    else if (custom && O.host) hint("Player 2 proposes the teams. Review their stats here before confirming.");
    else hint("Both players see each other's IP address. The host's gameplay settings apply to both players.");
}

void onlineMenu() {
    const struct {
        OnlineMatch mode;
        const char* id;
        const char* label;
        const char* description;
    } modes[] = {
        {OnlineBattling, "online-battling", N_("Battling"), N_("Two-player Gear Battling online.")},
        {OnlineVersus, "online-formation", N_("Enemy battle"), N_("Fight preset enemy formations or build custom teams for two players.")},
        {OnlineParty, "online-party", N_("Party vs party"),
         N_("Both players bring a party of their own, from a save or of ready-made heroes.")},
        {OnlineMixed, "online-mixed", N_("Mixed teams"), N_("Each player brings characters and can add enemies to their team.")},
    };
    for (const auto& mode : modes) {
        if (opt::beginSubmenu(mode.id, mode.label, nullptr, mode.description)) {
            static bool custom = false;
            onlineBlock(mode.mode == OnlineVersus && customEnemyTeams(custom) ? OnlineCustom : mode.mode);
            opt::endSubmenu();
        }
    }
}

void versusMenu(void (*resumeGame)()) {
    if (opt::atRoot()) opt::group(N_("Local play"));
    versusBlock(resumeGame);
    if (opt::atRoot()) opt::group(N_("Online play"));
    onlineMenu();
}

// Battling's match (xg-9rjj.1; arena_battling_mode): its main menu, or one of
// BONUS BATTLING's modes, started at that mode's Gear select.
int battlingMatchOption() {
    static const char* const modes[] = {N_("Battling's menu"), N_("Player 1 vs COM"), N_("Player 1 vs Player 2"),
                                        N_("COM vs COM")};
    int mode = pcArenaBattlingModeSetting();
    opt::row(N_("Match"));
    if (skin::beginCombo("##battling-mode", tr(modes[mode]))) {
        for (int i = 0; i < 4; i++) {
            if (skin::comboItem(tr(modes[i]), mode == i) && mode != i) {
                pcArenaSetBattlingMode(i);
                sfx::play(sfx::CHOOSE);
            }
            if (mode == i) ImGui::SetItemDefaultFocus();
        }
        skin::endCombo();
    }
    switch (mode) {
    case ARENA_BATTLING_PVC: hint("You fight the COM. Choose your Gear, then the COM's."); break;
    case ARENA_BATTLING_PVP: hint("Two players on this device. Each chooses a Gear."); break;
    case ARENA_BATTLING_CVC: hint("Watch two COM Gears fight. Choose both Gears."); break;
    default: hint("Battling's own main menu: Bonus Battling, Practice and Tutorial."); break;
    }
    return pcArenaBattlingModeSetting();
}

void battlingBlock(void (*resumeGame)()) {
    int mode = battlingMatchOption();
    if (mode == ARENA_BATTLING_PVC || mode == ARENA_BATTLING_CVC) comLevelOption();
    if (mode == ARENA_BATTLING_MENU || mode == ARENA_BATTLING_PVP) players();
    allGearsOption();
    musicPicker();
    opt::plain();
    markBlock();
    int kind = 0;
    int match = pcArenaMatchPhase(&kind);
    switch (match != ARENA_PHASE_IDLE ? -1 : pcArenaPhase()) {
    case -1:
        if (kind == ARENA_MATCH_BATTLING) {
            matchState(match, resumeGame);
        } else {
            ImGui::TextUnformatted(tr(kind == ARENA_MATCH_MINIGAME ? "A match is on." : "In a versus battle."));
        }
        break;
    case ARENA_PHASE_IDLE: {
        const char* why = nullptr;
        bool available = pcArenaMatchAvailable(&why) != 0;
        ImGui::BeginDisabled(!available);
        if (ImGui::Button(tr("Go to the arena"))) {
            if (pcArenaMatchStart(ARENA_MATCH_BATTLING, mode, pcArenaComLevelSetting(), nullptr, 0)) {
                needsArenaPicture = true; // the menu shatters into Battling (system/arena.c)
                sfx::play(sfx::CHOOSE);
                resumeGame();
            } else {
                sfx::play(sfx::BUZZ);
            }
        }
        ImGui::EndDisabled();
        availability(available, why);
        if (available && mode == ARENA_BATTLING_MENU) {
            hint("Choose a mode in Battling's Bonus Battling. After a bout, choose Rematch or Leave.");
        } else if (available) {
            hint(mode == ARENA_BATTLING_PVP ? "Both players can rematch or leave after a bout."
                                            : "After a bout, choose Rematch or Leave.");
        }
        break;
    }
    case ARENA_PHASE_PENDING:
        ImGui::TextUnformatted(tr("Asked: it opens as soon as you are free to walk around in a field."));
        if (ImGui::Button(tr("Cancel"))) {
            sfx::play(sfx::BACK);
            pcArenaCancel();
        }
        break;
    case ARENA_PHASE_STARTING:
    case ARENA_PHASE_LEAVING:
        ImGui::TextUnformatted(tr("On the way to the arena."));
        break;
    default:
        ImGui::TextUnformatted(tr("In the arena: EXIT in its main menu brings you back."));
        break;
    }
}

void battleArena(void (*resumeGame)()) {
    if (onlineStatus()) return;
    static bool online = false;
    opt::row(N_("Play mode"));
    if (skin::beginCombo("##arena-play-mode", tr(online ? "Online play" : "Local play"))) {
        const bool wasOnline = online;
        if (skin::comboItem(tr("Local play"), !wasOnline) && wasOnline) {
            online = false;
            sfx::play(sfx::CHOOSE);
        }
        if (!wasOnline) ImGui::SetItemDefaultFocus();
        if (skin::comboItem(tr("Online play"), wasOnline) && !wasOnline) {
            online = true;
            sfx::play(sfx::CHOOSE);
        }
        if (wasOnline) ImGui::SetItemDefaultFocus();
        skin::endCombo();
    }
    hint(online ? "Two-player Gear Battling online." : "Gear Battling on this device: against a player or the COM.");
    if (online) onlineBlock(OnlineBattling);
    else battlingBlock(resumeGame);
}

// Minigames (system/minigame.h; xg-4zrl): one of the game's field minigames
// as a match: which, on this device or online, who plays each side (a player
// or the COM) and as whom.
void minigamesMenu(void (*resumeGame)()) {
    static const char* const games[MINIGAME_COUNT] = {N_("Card game"), N_("Rock-paper-scissors"), N_("Metronome"),
                                                      N_("Merry Go Pop"), N_("Whose Balloons")};
    static bool onlinePlay = false; // the Play mode row's Online play, for this visit of the page (never a setting)
    int game = pcMinigameGameSetting();
    opt::row(N_("Minigame"));
    if (skin::beginCombo("##minigame", tr(games[game]))) {
        for (int i = 0; i < MINIGAME_COUNT; i++) {
            if (skin::comboItem(tr(games[i]), game == i) && game != i) {
                pcMinigameSetGame(i);
                sfx::play(sfx::CHOOSE);
            }
            if (game == i) ImGui::SetItemDefaultFocus();
        }
        skin::endCombo();
    }
    game = pcMinigameGameSetting();
    // Its field's disc is in the drive, or that disc's image is known (system/arena.h). Where neither is so, Start
    // and Host are off; the reason leads this row's lines too, where the cursor can come (it skips a button that
    // is off).
    bool discAtHand = pcArenaMinigameReady(game) != 0;
    if (!discAtHand) hint("%s", tr(minigameDisc1));
    if (game == MINIGAME_RPS) {
        hint("The Lahan house's rock-paper-scissors, against the husband. Choose Rock, Scissors or Paper before "
             "the count ends. The first to win five throws takes the match.");
    } else if (game == MINIGAME_METRONOME) {
        hint("The Metronome Piggy Bank in Nortune. Stop the arm in the middle: it stops a moment after the press.");
    } else if (game == MINIGAME_POP) {
        hint("The Bledavik fair's balloon game. Run or jump into the balloons to pop them before the time is up. "
             "Blue balloons score 10, green 20, yellow 40 and red 80; a white one takes 100 away.");
    } else if (game == MINIGAME_BALLOONS) {
        hint("The Bledavik fair's other balloon game. Children drop in and let their balloons go. Jump into a balloon "
             "to catch it, then talk to its child to give it back. Each balloon returned lights or darkens a random "
             "panel of the floor, and a full line of lit panels is a bingo.");
    } else {
        hint("The Thames' card game. Walk to one of your cards: L1 plays it on the left pile, R1 on the right, if "
             "it is one above or below the pile's card. On an empty place, either button draws your next card. The "
             "first to play every card wins. Select quits.");
    }
    // on this device, or (system/minigame.h pcMinigameOnline) online
    bool forOnline = pcMinigameOnline(game) != 0;
    bool online = forOnline && onlinePlay;
    if (forOnline) {
        opt::row(N_("Play mode"));
        if (skin::beginCombo("##minigame-play-mode", tr(online ? "Online play" : "Local play"))) {
            if (skin::comboItem(tr("Local play"), !online) && online) {
                onlinePlay = false;
                sfx::play(sfx::CHOOSE);
            }
            if (!online) ImGui::SetItemDefaultFocus();
            if (skin::comboItem(tr("Online play"), online) && !online) {
                onlinePlay = true;
                sfx::play(sfx::CHOOSE);
            }
            if (online) ImGui::SetItemDefaultFocus();
            skin::endCombo();
        }
        online = onlinePlay;
        if (!online) {
            hint("A match on this device: each side is a player's or the COM's.");
        } else if (game == MINIGAME_RPS) {
            hint("Two players online: the host is Player 1, and the player who joins is Player 2, the husband. Both "
                 "choose unseen: Up for Rock, Left or Right for Scissors, Down for Paper. A player who chooses "
                 "nothing in time loses the throw.");
        } else if (game == MINIGAME_METRONOME) {
            hint("Two players online: the host is Player 1, and the player who joins is Player 2. Each has one turn "
                 "at the same arm: Player 1 stops it until the first miss, then Player 2 does. After a stop, the "
                 "next player's confirm button lets the arm swing on. The longer run of hits wins.");
        } else if (game == MINIGAME_POP) {
            hint("Two players online: the host is Player 1, and the player who joins is Player 2. Both pop the same "
                 "balloons, and whoever scores more wins.");
        } else if (game == MINIGAME_BALLOONS) {
            hint("Two players online: the host is Player 1, and the player who joins is Player 2. Both catch and "
                 "return balloons, each holding one at a time, and whoever returns more wins.");
        } else {
            hint("Two players online: the host is Player 1, and the player who joins is Player 2. Player 2 plays the "
                 "far side: Left and Right walk to the next card, L1 and R1 play it.");
        }
    }
    // who plays each side (system/minigame.h "Seats"; an online session's: onlineBlock, the host's), and as whom,
    // where the minigame has a choice
    int seat[2] = {MINIGAME_SEAT_PLAYER, MINIGAME_SEAT_PLAYER};
    int who[2] = {-1, -1};
    if (!online) {
        seat[0] = pcMinigameSeatSetting(game, 0);
        seat[1] = pcMinigameSeatSetting(game, 1);
        int at[2] = {seat[0], seat[1]}; // (as the rows are drawn; a change shows from the next frame)
        int terms = pcMinigameTermsSeats(game, pcMinigameOpponentSetting(game), at[0], at[1]);
        bool sides = pcMinigameSeat(game, terms, 1) != MINIGAME_SEAT_NOBODY;
        int choosers = pcMinigameChoosers(game, pcMinigamePlayers(terms));
        if (sides && (pcMinigameComSides(game) & 1)) {
            minigameSeatRow(game, 0, at[0], false);
            hint("Who plays the first side: Player 1, or the COM.");
        }
        bool coms = choosers == 2 && at[0] == MINIGAME_SEAT_COM && at[1] == MINIGAME_SEAT_COM; // a row each
        // Rock-paper-scissors always plays Fei, but its terms cannot name a character.
        if (choosers > 0) {
            int named[2] = {pcMinigameCharacterSetting(game, 0), choosers == 2 ? pcMinigameCharacterSetting(game, 1) : -1};
            if (named[1] == named[0]) named[1] = -1; // (the first side's choice stands; the second gets the party's next)
            pcMinigameWho(game, pcMinigameTermsAs(game, terms, named[0], named[1]), pcArenaGameLoaded(), who);
            minigameCharacterRow(0, who[0], who[1], false, at[0] == MINIGAME_SEAT_COM, pcMinigameLooks(game), coms);
        }
        minigameSeatRow(game, 1, at[1], false);
        if (at[1] == MINIGAME_SEAT_NOBODY && game == MINIGAME_METRONOME) {
            hint("One player against the arm. After each stop the bank asks whether to go on. The match ends when "
                 "you stop there, and its result is your longest run of hits.");
        } else if (at[1] == MINIGAME_SEAT_NOBODY) {
            hint("One player, as in the story.");
        } else if (at[0] == MINIGAME_SEAT_COM && at[1] == MINIGAME_SEAT_COM) {
            hint("The COM plays both sides: a match to watch.");
        } else if (at[0] == MINIGAME_SEAT_COM) {
            hint("Player 2 plays against the COM, on the second controller.");
        } else if (at[1] == MINIGAME_SEAT_COM && game == MINIGAME_METRONOME) {
            hint("Player 1 and the COM have one turn each at the same arm: Player 1 stops it until the first miss, "
                 "then the COM does. The longer run of hits wins.");
        } else if (at[1] == MINIGAME_SEAT_COM && game == MINIGAME_POP) {
            hint("Player 1 and the COM pop the same balloons. Whoever scores more wins.");
        } else if (at[1] == MINIGAME_SEAT_COM && game == MINIGAME_BALLOONS) {
            hint("Player 1 and the COM catch and return balloons, each holding one at a time. Whoever returns more "
                 "balloons wins.");
        } else if (at[1] == MINIGAME_SEAT_COM) {
            hint("One player against the COM.");
        } else if (game == MINIGAME_POP) {
            hint("Two players on this device pop the same balloons. Whoever scores more wins.");
        } else if (game == MINIGAME_BALLOONS) {
            hint("Two players on this device catch and return balloons, each holding one at a time. Whoever returns "
                 "more balloons wins.");
        } else if (game == MINIGAME_METRONOME) {
            hint("Two players on this device have one turn each at the same arm: Player 1 stops it until the first "
                 "miss, then Player 2 does. After a stop, the next player's confirm button lets the arm swing on. "
                 "The longer run of hits wins.");
        } else if (game == MINIGAME_RPS) {
            hint("Two players on this device. Player 2 is the husband. Both choose unseen: Up for Rock, Left or "
                 "Right for Scissors, Down for Paper. A player who chooses nothing in time loses the throw.");
        } else {
            hint("Two players on this device. Player 2 plays the far side: Left and Right walk to the next card, L1 "
                 "and R1 play it.");
        }
        if (choosers == 2) {
            minigameCharacterRow(1, who[1], who[0], false, at[1] == MINIGAME_SEAT_COM, pcMinigameLooks(game), coms);
        }
        // the port's own COM plays at the versus battles' level (rock-paper-scissors' throws are drawn)
        bool own = at[0] == MINIGAME_SEAT_COM || (at[1] == MINIGAME_SEAT_COM && pcMinigameAlone(game));
        if (own && game != MINIGAME_RPS) comLevelOption(true, game == MINIGAME_CARDS && at[1] == MINIGAME_SEAT_COM);
    }
    int opponent = 0;
    if ((game == MINIGAME_POP || game == MINIGAME_BALLOONS) && !(online && !O.host)) {
        // the fair's games: the level the game's barker would ask (online: the host's)
        static const char* const levels[MINIGAME_LEVELS] = {N_("Easy"), N_("Hard")};
        opponent = pcMinigameLevelSetting();
        opt::row(N_("Difficulty"));
        if (skin::beginCombo("##minigame-level", tr(levels[opponent]))) {
            for (int i = 0; i < MINIGAME_LEVELS; i++) {
                if (skin::comboItem(tr(levels[i]), opponent == i) && opponent != i) {
                    pcMinigameSetLevel(i);
                    sfx::play(sfx::CHOOSE);
                }
                if (opponent == i) ImGui::SetItemDefaultFocus();
            }
            skin::endCombo();
        }
        opponent = pcMinigameLevelSetting();
        if (game == MINIGAME_POP) hint("On Hard, coloured lights hide the balloons' colours.");
        else hint("On Hard, eleven children drop in, not six.");
    }
    if (online) {
        onlineBlock(OnlineMinigame); // the connection, then (the host's) seats, the characters, and Host or Join
        return;
    }
    if (game == MINIGAME_CARDS) opponent = cardOpponentRow(seat[1] == MINIGAME_SEAT_COM, seat[0] == MINIGAME_SEAT_COM);
    if (seat[1] == MINIGAME_SEAT_PLAYER) players(false);
    opt::plain();
    markBlock();
    int kind = 0;
    int match = pcArenaMatchPhase(&kind);
    if (match != ARENA_PHASE_IDLE) {
        if (kind == ARENA_MATCH_MINIGAME) {
            matchState(match, resumeGame);
        } else {
            ImGui::TextUnformatted(tr("A match is on."));
        }
        return;
    }
    const char* why = nullptr;
    bool available = pcArenaMatchAvailable(&why) != 0;
    ImGui::BeginDisabled(!available || !discAtHand);
    if (ImGui::Button(tr("Start"))) {
        // with the characters the rows show
        int terms = pcMinigameTermsAs(game, pcMinigameTermsSeats(game, opponent, seat[0], seat[1]), who[0], who[1]);
        if (pcArenaMatchStart(ARENA_MATCH_MINIGAME, game, terms, nullptr, 1)) {
            sfx::play(sfx::CHOOSE);
            resumeGame();
        } else {
            sfx::play(sfx::BUZZ);
        }
    }
    ImGui::EndDisabled();
    if (available && !discAtHand) {
        hint("%s", tr(minigameDisc1));
        return;
    }
    availability(available, why);
    if (available) hint("Nothing won or lost is kept. After a game, choose Rematch or Leave.");
}

} // namespace

void arenaFinishMenuFrame() {
    if (!needsArenaPicture) return;
    needsArenaPicture = false;
    pcArenaCaptureMenuPicture();
    if (launchAfterArenaPicture) {
        launchAfterArenaPicture = false;
        sfx::play(netplayLaunch(&nextOnlineMatch) ? sfx::CHOOSE : sfx::BUZZ);
    }
}

void captureBattleMenuOnRender() {
    needsArenaPicture = true;
}

bool arenaStartFight(const unsigned char (&config)[0x20], bool gears, int music, void (*resumeGame)()) {
    PcArenaFight fight = {};
    memcpy(fight.config, config, sizeof fight.config);
    fight.gears = gears;
    fight.music = music;
    XgPartyRecord party;
    return battleAsked(pcArenaGameParty(&party, nullptr) && pcArenaMatchStartFight(&fight, &party), resumeGame);
}

void arenaSection(ArenaPart part, void (*resumeGame)()) {
    ImGui::PushID(static_cast<int>(part));
    opt::beginPage("arena", EXTRAS);
    switch (part) {
    case ArenaPart::Battling: battleArena(resumeGame); break;
    case ArenaPart::Versus:
        if (!onlineStatus()) versusMenu(resumeGame);
        break;
    case ArenaPart::Minigames:
        if (!onlineStatus()) minigamesMenu(resumeGame);
        break;
    }
    opt::endPage();
    ImGui::PopID();
    if (heroPageLeft()) resumeGame();
}

void arenaFallback(void (*resumeGame)()) {
    ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), ImGui::GetIO().DisplaySize, IM_COL32(0, 0, 8, 255));
    if (onlineStatus()) return;
    opt::beginPage("arena-fallback", EXTRAS);
    if (opt::atRoot()) {
        opt::group(N_("Battle arena"));
        battleArena(resumeGame);
    }
    versusMenu(resumeGame);
    opt::endPage();
    if (heroPageLeft()) resumeGame();
}

} // namespace menu
