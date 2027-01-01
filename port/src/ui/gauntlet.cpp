// Boss gauntlet setup, progress and records in F1 > Extras.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <string>
#include <vector>

#include "imgui.h"
#include "arena_saves.h"
#include "heropage.h"
#include "wrapped.h"
#include "l10n.h"
#include "menu.h"
#include "options.h"
#include "sfx.h"
#include "skin.h"

extern "C" {
#include "system/arena.h"
#include "system/gauntlet.h"
#include "system/gauntlet_clock.h"
#include "system/gameplay.h"
#include "system/settings.h"
#include "cd/cd.h"

// The story table (extras/tables.h) is absent in some menu tests.
int xgStoryChapterCount(void) __attribute__((weak));
int xgStoryChapterStart(int chapter) __attribute__((weak));
const char* xgStoryChapterName(int chapter) __attribute__((weak));
int xgStoryCount(void) __attribute__((weak));
}

namespace menu {

namespace {

struct {
    XgGauntletScan* scan = nullptr;
    bool scanned = false;
    int discs = 0;
    std::string paths[2];
    std::vector<PcGauntletBoss> bosses;
} G;

void scanBosses() {
    const char* first = cdSwapPath(0);
    const char* second = cdSwapPath(1);
    std::string paths[] = {first ? first : "", second ? second : ""};
    if (paths[1] < paths[0]) std::swap(paths[0], paths[1]);
    if (paths[0] != G.paths[0] || paths[1] != G.paths[1]) {
        if (G.scan != nullptr) xgGauntletScanFree(G.scan);
        G.scan = nullptr;
        G.scanned = false;
        G.discs = 0;
        G.bosses.clear();
        G.paths[0] = paths[0];
        G.paths[1] = paths[1];
    }
    if (G.scanned) return;
    if (G.scan == nullptr) G.scan = xgGauntletScanBegin();
    if (G.scan == nullptr) {
        G.scanned = true;
        return;
    }
    if (!xgGauntletScanStep(G.scan, 64)) return;
    PcGauntletBoss* list = nullptr;
    int n = xgGauntletScanResult(G.scan, &list);
    G.discs = xgGauntletScanDiscs(G.scan);
    if (n > 0) G.bosses.assign(list, list + n);
    free(list);
    xgGauntletScanFree(G.scan);
    G.scan = nullptr;
    G.scanned = true;
}

void timerOption() {
    markBlock();
    bool on = pcGauntletTimerSetting() != 0;
    if (skin::checkbox(tr("Show the timer"), &on)) {
        sfx::play(sfx::CHOOSE);
        pcGauntletSetTimer(on);
    }
    hint("The time since this run began, in the corner of the screen, with your best time for the same fights, "
         "recovery and difficulty beside it.");
}

int pick(const char* label, const char* id, const char* const* names, int count, int value) {
    if (!opt::row(label)) return value;
    int chosen = opt::listChoice(id, names, count, value);
    if (chosen != value) sfx::play(sfx::CHOOSE);
    return chosen;
}

// Each chapter with a boss ends a prefix of the scan. Keep the chapter's
// start in the settings, even when a different disc leaves gaps in the list.
struct Chapter {
    int start, last, fights;
    const char* name;
};

Chapter chapterPicker(int picks[PC_GAUNTLET_MAX], bool fitsBoss) {
    const int n = pcGauntletUpTo(G.bosses.data(), (int)G.bosses.size(), UINT16_MAX, picks, PC_GAUNTLET_MAX);
    std::vector<Chapter> choices = {{-1, n ? G.bosses[picks[n - 1]].story : 0, n, tr("Every boss")}};
    const int saved = settingsInt("gauntlet_chapter", -1);
    int selected = 0;
    if (xgStoryChapterCount && xgStoryChapterStart && xgStoryChapterName && xgStoryCount) {
        const int chapters = xgStoryChapterCount();
        int next = 0;
        for (int c = 0; c < chapters && next < n; c++) {
            const int start = xgStoryChapterStart(c);
            const int last = (c + 1 < chapters ? xgStoryChapterStart(c + 1) : xgStoryCount()) - 1;
            if (G.bosses[picks[next]].story > last) continue;
            while (next < n && G.bosses[picks[next]].story <= last) next++;
            const char* name = xgStoryChapterName(c);
            if (start == saved) selected = (int)choices.size();
            choices.push_back({start, last, next, name && *name ? name : tr("(an unnamed chapter)")});
        }
    }
    if (opt::row(N_("Fight up to"))) {
        if (skin::beginCombo("##gauntlet_chapter", choices[selected].name, ImGuiComboFlags_HeightLarge)) {
            for (int i = 0; i < (int)choices.size(); i++) {
                ImGui::PushID(choices[i].start); // a chapter name may occur more than once
                if (skin::comboItem(choices[i].name, selected == i) && selected != i) {
                    selected = i;
                    sfx::play(sfx::CHOOSE);
                    settingsDescribe("gauntlet_chapter",
                                     "Boss gauntlet with ready-made heroes: chapter start, -1 for every boss");
                    settingsSetInt("gauntlet_chapter", choices[i].start);
                    settingsSave();
                }
                if (selected == i) ImGui::SetItemDefaultFocus();
                ImGui::PopID();
            }
            skin::endCombo();
        }
        hint("The bosses of the story up to and including this chapter. A few whose place in the story is not known "
             "are left out.");
        if (fitsBoss) {
            hint("Rico, and Id and Grahf in their first fights, are far too strong for the story's party: the heroes "
                 "meet these three at a higher level.");
        }
    }
    return choices[selected];
}

// The heroes' lowest and highest level in these fights, where it fits the boss.
std::string levelsOf(const int* picks, int fights) {
    if (fights == 0) return "";
    int low = pcGauntletBossFits(&G.bosses[picks[0]]), high = low;
    for (int i = 1; i < fights; i++) {
        const int level = pcGauntletBossFits(&G.bosses[picks[i]]);
        low = std::min(low, level);
        high = std::max(high, level);
    }
    char text[64];
    if (low == high) snprintf(text, sizeof text, tr("level %d"), low);
    else snprintf(text, sizeof text, tr("level %d to %d"), low, high);
    return text;
}

// What follows "heroes-<level>-" in a name of pcGauntletHeroName, and the level, 0 for "boss". Null for other names.
const char* afterHeroLevel(const char* name, int* level) {
    *level = 0;
    if (strncmp(name, "heroes-", 7) != 0) return nullptr;
    name += 7;
    if (strncmp(name, "boss-", 5) == 0) return name + 5;
    if (*name < '1' || *name > '9') return nullptr;
    char* end;
    const long number = strtol(name, &end, 10);
    if (number > 99 || *end != '-') return nullptr;
    *level = (int)number;
    return end + 1;
}

/* gauntlet.c's preset labels, for the catalogs */
const char* const presetLabels[PC_GAUNTLET_PRESETS] = {N_("Every boss, story order"), N_("Character bosses"),
                                                       N_("Gear bosses"), NC_("gauntlet", "Custom")};

std::string label(const char* gauntlet) {
    int follows;
    gauntlet = pcGauntletPlainName(gauntlet, &follows);
    if (follows) {
        char text[256];
        snprintf(text, sizeof text, tr("%s, bosses follow the party's level"), label(gauntlet).c_str());
        return text;
    }
    if (strcmp(gauntlet, "saved-story") == 0) return tr("Bosses through the save");
    // pcGauntletHeroName: only translate a whole known key. Other runs may have names of their own.
    int level;
    if (const char* rest = afterHeroLevel(gauntlet, &level)) {
        std::string items = rest;
        const auto cut = [&](const std::string& suffix) {
            if (items.size() < suffix.size() || items.compare(items.size() - suffix.size(), suffix.size(), suffix) != 0) return false;
            items.resize(items.size() - suffix.size());
            return true;
        };
        const bool changed = cut("-changed");
        const char* shops = cut("-strong") ? N_("Stronger") : cut("-best") ? N_("The best there is") : nullptr;
        const char* amount = items == "none" ? NC_("hero items", "None") : items == "few" ? N_("A few")
                           : items == "plenty" ? N_("Plenty") : nullptr;
        if (amount) {
            char text[256];
            if (level) snprintf(text, sizeof text, tr("Ready-made heroes, level %d, items: %s"), level, tr(amount));
            else snprintf(text, sizeof text, tr("Ready-made heroes, level fits the boss, items: %s"), tr(amount));
            std::string line = text;
            if (shops) {
                snprintf(text, sizeof text, tr("%s, equipment: %s"), line.c_str(), tr(shops));
                line = text;
            }
            if (changed) {
                snprintf(text, sizeof text, tr("%s, changed by hand"), line.c_str());
                line = text;
            }
            return line;
        }
    }
    int preset = pcGauntletPresetOf(gauntlet);
    return preset >= 0 ? tr(presetLabels[preset]) : gauntlet;
}

/* gauntlet.c's recovery labels, for the catalogs and where they are shown */
const char* const recoveryLabels[PC_GAUNTLET_RECOVERIES] = {N_("Full"), NC_("recovery", "None"), N_("25%"), N_("50%"),
                                                           N_("Revive only")};

// A record keeps its recovery and its difficulty by the settings' names (gauntlet.c): here as the menu names them.
const char* recoveryText(const char* name) {
    for (int i = 0; i < PC_GAUNTLET_RECOVERIES; i++) {
        if (strcmp(pcGauntletRecoveryName(i), name) == 0) return tr(recoveryLabels[i]);
    }
    return name;
}

const char* difficultyText(const char* name) {
    return strcmp(name, "normal") == 0 ? tr("Normal") : strcmp(name, "hard") == 0 ? tr("Hard")
         : strcmp(name, "custom") == 0 ? tr("Custom") : name;
}

// The records of the cleared runs.
void records() {
    char time[32];
    PcGauntletRecord list[6];
    int r = pcGauntletRecords(list, 6);
    if (r > 0) {
        ImGui::Dummy(ImVec2(0, 4 * skin::unit()));
        ImGui::TextUnformatted(tr("Cleared"));
        for (int i = 0; i < r; i++) {
            char line[512];
            snprintf(line, sizeof line, tr("%s: %d fights in %s, %d retries, recovery %s, %s (%s)"),
                     label(list[i].gauntlet).c_str(), list[i].fights,
                     gauntletTimeText(list[i].vblanks, time, sizeof time), list[i].retries, recoveryText(list[i].recovery),
                     difficultyText(list[i].difficulty), list[i].when);
            ImGui::Bullet();
            textLines(line);
        }
    }
    // The fastest clear of each gauntlet, recovery, difficulty and number of fights (gauntlet.c).
    PcGauntletRecord best[32];
    int b = pcGauntletBestTimes(best, 32);
    if (b > 0) {
        ImGui::Dummy(ImVec2(0, 4 * skin::unit()));
        ImGui::TextUnformatted(tr("Best times"));
        for (int i = 0; i < b; i++) {
            char line[512];
            snprintf(line, sizeof line, tr("%s: %d fights in %s, %d retries, recovery %s, %s"),
                     label(best[i].gauntlet).c_str(), best[i].fights,
                     gauntletTimeText(best[i].vblanks, time, sizeof time), best[i].retries, recoveryText(best[i].recovery),
                     difficultyText(best[i].difficulty));
            ImGui::Bullet();
            textLines(line);
        }
    }
    const char* path = pcGauntletRecordsPath();
    hint("Records: %s", path ? path : "none (no settings file)");
}

void gauntletPage(void (*resumeGame)()) {
    textLines("Fight the story's bosses one after another, with the party of a save or with ready-made heroes.");
    int current = 0, count = 0, retries = 0, skipped = 0, quitting = 0;
    int state = pcGauntletStatus(&current, &count, &retries, &skipped, &quitting);
    bool fromAnywhere = pcGauntletLaunchActive() != 0;
    if (fromAnywhere && state != PC_GAUNTLET_RUNNING) {
        hint("Starting or leaving the gauntlet...");
        if (state == PC_GAUNTLET_WAITING && ImGui::Button(tr("Leave gauntlet"))) {
            sfx::play(sfx::BACK);
            pcGauntletLeave();
            resumeGame();
        }
        return;
    }
    if (state == PC_GAUNTLET_WAITING) {
        wrappedText(tr("%s: %d fights, waiting to start."), label(pcGauntletName()).c_str(), count);
        if (skipped) ImGui::Text(tr("%d skipped: nobody picked can fight them."), skipped);
        hint("It starts when you are free to move in a field, or on foot or in Gears on the world map.");
        if (ImGui::Button(tr("Cancel"))) {
            sfx::play(sfx::BACK);
            pcGauntletCancel();
        }
        records();
        return;
    }
    if (state == PC_GAUNTLET_RUNNING) {
        wrappedText(tr("%s: fight %d of %d"), label(pcGauntletName()).c_str(), current + 1, count);
        textLines(pcGauntletFightName(current));
        if (int level = pcGauntletFightLevel(current)) ImGui::Text(tr("Level of the heroes: %d"), level);
        ImGui::Text(tr("Retries: %d"), retries);
        timerOption();
        if (quitting) {
            hint("The run ends after this fight; the game is then put back as it was before it.");
        } else if (ImGui::Button(tr("Quit after this fight"))) {
            sfx::play(sfx::BACK);
            pcGauntletCancel();
        }
        if (fromAnywhere && ImGui::Button(tr("Leave gauntlet"))) {
            sfx::play(sfx::BACK);
            pcGauntletLeave();
            resumeGame();
        }
        records();
        return;
    }
    scanBosses();
    static std::string heroLevels; // of the last frame's fights: their row comes before the chapter's
    const GauntletParty party = gauntletPartyPicker(heroLevels.c_str());
    const bool fitsBoss = party.loadout && party.loadout->levelFrom == XG_HERO_LEVEL_BOSS;
    int picks[PC_GAUNTLET_MAX];
    Chapter chapter{};
    if (party.choosingHeroes && G.scanned) chapter = chapterPicker(picks, fitsBoss);
    heroLevels = levelsOf(picks, chapter.fights);
    opt::plain();
    int fights = 0;
    if (!G.scanned) {
        textLines("Reading bosses from the discs...");
    } else if (G.bosses.empty()) {
        textLines("No bosses found on the configured discs.");
    } else if (party.choosingHeroes) {
        ImGui::Text(tr("Fights: %d"), chapter.fights);
        if (party.heroes) fights = chapter.fights;
    } else if (party.save) {
        fights = pcGauntletSavedFights(G.bosses.data(), (int)G.bosses.size(), party.save);
        if (fights < 0) textLines("The selected save has no usable party.");
        else if (fights == 0) textLines("No bosses are available at this save's story progress.");
    }

    int recovery = pcGauntletRecoverySetting();
    int recoveryPicked = pick(N_("Recovery"), "##gauntlet_recovery", recoveryLabels, PC_GAUNTLET_RECOVERIES, recovery);
    if (recoveryPicked != recovery) pcGauntletSetRecovery(recovery = recoveryPicked);
    hint("Between fights: Full restores HP, EP, Gear HP and fuel; None keeps them as the fight left them; "
         "25%% or 50%% of each maximum; Revive only brings a knocked-out member back at 10%% HP. Items used "
         "stay used for the run.");
    if (fitsBoss) {
        hint("When the heroes' level changes from one fight to the next, they keep their share of HP, EP, Gear HP and "
             "fuel, and as many items of each kind as they have left. The items may be better ones.");
    }
    static const char* const bosses[2] = {N_("As in the story"), N_("Follow the party's level")};
    const int follow = pcGauntletBossesFollow() && !fitsBoss;
    ImGui::BeginDisabled(fitsBoss);
    const int followPicked = pick(N_("Bosses"), "##gauntlet_bosses", bosses, 2, follow);
    ImGui::EndDisabled();
    if (followPicked != follow) pcGauntletSetBossesFollow(followPicked);
    if (fitsBoss) {
        hint("The heroes' level already fits every boss, so the bosses stay as in the story.");
    } else {
        hint("Follow the party's level: every boss gets stronger or weaker with your party, so that it is as hard as in "
             "the story. With ready-made heroes only their level counts, so better equipment still helps. A save's party "
             "counts with everything it wears.");
    }
    // Auto (xg-9rjj.3): the COM fights with the party (port/src/game/battle/com.c); its level and
    // whether its turns show are the battle modes' own settings.
    static const char* const fighters[2] = {N_("Player"), N_("COM")};
    static const char* const levels[3] = {N_("Easy"), N_("Normal"), N_("Hard")};
    static const char* const turns[2] = {N_("Act at once"), N_("Show its choices")};
    int com = pcGauntletAutoSetting() != 0;
    int comPicked = pick(N_("Party fights by"), "##gauntlet_auto", fighters, 2, com);
    if (comPicked != com) pcGauntletSetAuto(com = comPicked);
    hint("The COM fights with your party while you watch. Its clears are not kept as records.");
    if (com) {
        int level = pcArenaComLevelSetting();
        int levelPicked = pick(N_("COM level"), "##gauntlet_com_level", levels, 3, level);
        if (levelPicked != level) pcArenaSetComLevel(levelPicked);
        int show = pcArenaComShowSetting() != 0;
        int showPicked = pick(N_("COM turns"), "##gauntlet_com_show", turns, 2, show);
        if (showPicked != show) pcArenaSetComShow(showPicked);
    }
    opt::plain();
    timerOption();
    markBlock();
    const char* why = nullptr;
    bool available = pcGauntletLaunchAvailable(&why) != 0;
    ImGui::BeginDisabled(!available || fights <= 0);
    if (ImGui::Button(tr("Start"))) {
        bool started;
        if (party.heroes) {
            char name[64];
            pcGauntletHeroName(party.loadout, name, sizeof name);
            started = pcGauntletLaunchHeroes(G.bosses.data(), picks, fights, party.loadout, chapter.last, name) > 0;
        } else {
            started = pcGauntletLaunch(G.bosses.data(), (int)G.bosses.size(), party.save) > 0;
        }
        sfx::play(started ? sfx::CHOOSE : sfx::BUZZ);
        if (started) {
            captureBattleMenuOnRender();
            resumeGame();
        }
    }
    ImGui::EndDisabled();
    if (why) textLines(why);
    if (G.scanned && G.discs != 0 && G.discs != 3) {
        hint("Only disc %d is configured. The boss list uses that disc.", G.discs == 1 ? 1 : 2);
    }
    if (com) hint("The COM fights with your party while you watch. Its clears are not kept as records.");
    bool cheats = false;
    for (int i = 0; i < PC_CHEAT_COUNT; i++) cheats = cheats || pcGameplayCheatSetting(i) != 0;
    if (cheats) hint("A cheat is on (F1 > Gameplay > Cheats): a clear is not kept as a record.");
    hint("When you leave the gauntlet, play resumes where you were.");
    int last = pcGauntletLastResult();
    if (last >= 0) hint(last ? "The last run was cleared." : "The last run ended before its last fight.");
    records();
}

} // namespace

void gauntletSection(void (*resumeGame)()) {
    opt::beginPage("gauntlet", EXTRAS);
    gauntletPage(resumeGame);
    opt::endPage();
    if (heroPageLeft()) resumeGame();
}

} // namespace menu
