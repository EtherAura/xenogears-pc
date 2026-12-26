// Boss gauntlet setup, progress and records in F1 > Extras.

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <string>
#include <vector>

#include "imgui.h"
#include "arena_saves.h"
#include "wrapped.h"
#include "l10n.h"
#include "menu.h"
#include "sfx.h"
#include "skin.h"

extern "C" {
#include "system/arena.h"
#include "system/gauntlet.h"
#include "system/gauntlet_clock.h"
#include "system/gameplay.h"
#include "cd/cd.h"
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
    bool on = pcGauntletTimerSetting() != 0;
    if (skin::checkbox(tr("Show the timer"), &on)) {
        sfx::play(sfx::CHOOSE);
        pcGauntletSetTimer(on);
    }
    hint("The time since this run began, in the corner of the screen, with your best time for the same fights, "
         "recovery and difficulty beside it.");
}

// A label, then its choices on one line as the game's menus show them (the
// chosen one magenta), or a drop-down list where they do not fit.
int pick(const char* label, const char* id, const char* const* names, int count, int value) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(tr(label));
    ImGui::SameLine();
    float avail = ImGui::GetContentRegionAvail().x;
    float w = skin::valueWidth();
    if (w > avail && avail > 0.0f) w = avail;
    if (w < avail) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + floorf(avail - w));
    int chosen = value;
    ImGui::PushID(id);
    if (skin::beginCombo("##list", tr(names[value]), 0, w)) {
        for (int i = 0; i < count; i++) {
            if (skin::comboItem(tr(names[i]), value == i)) chosen = i;
            if (value == i) ImGui::SetItemDefaultFocus();
        }
        skin::endCombo();
    }
    ImGui::PopID();
    if (chosen != value) sfx::play(sfx::CHOOSE);
    return chosen;
}

/* gauntlet.c's preset labels, for the catalogs */
const char* const presetLabels[PC_GAUNTLET_PRESETS] = {N_("Every boss, story order"), N_("Character bosses"),
                                                       N_("Gear bosses"), NC_("gauntlet", "Custom")};

const char* label(const char* gauntlet) {
    if (strcmp(gauntlet, "saved-story") == 0) return tr("Bosses through the save");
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
            char line[256];
            snprintf(line, sizeof line, tr("%s: %d fights in %s, %d retries, recovery %s, %s (%s)"),
                     label(list[i].gauntlet), list[i].fights,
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
            char line[256];
            snprintf(line, sizeof line, tr("%s: %d fights in %s, %d retries, recovery %s, %s"),
                     label(best[i].gauntlet), best[i].fights,
                     gauntletTimeText(best[i].vblanks, time, sizeof time), best[i].retries, recoveryText(best[i].recovery),
                     difficultyText(best[i].difficulty));
            ImGui::Bullet();
            textLines(line);
        }
    }
    const char* path = pcGauntletRecordsPath();
    hint("Records: %s", path ? path : "none (no settings file)");
}

} // namespace

void gauntletSection(void (*resumeGame)()) {
    textLines("Fight the bosses through the selected save's story progress using its party.");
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
        ImGui::Text(tr("%s: %d fights, waiting to start."), label(pcGauntletName()), count);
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
        ImGui::Text(tr("%s: fight %d of %d"), label(pcGauntletName()), current + 1, count);
        textLines(pcGauntletFightName(current));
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
    const uint8_t* save = gauntletSavePicker();
    int fights = save != nullptr && G.scanned && !G.bosses.empty()
                     ? pcGauntletSavedFights(G.bosses.data(), (int)G.bosses.size(), save) : 0;
    if (!G.scanned) {
        hint("Reading bosses from the discs...");
    } else if (G.bosses.empty()) {
        hint("No bosses found on the configured discs.");
    } else if (save != nullptr) {
        if (fights < 0) hint("The selected save has no usable party.");
        else if (fights == 0) hint("No bosses are available at this save's story progress.");
    }

    int recovery = pcGauntletRecoverySetting();
    int recoveryPicked = pick(N_("Recovery"), "##gauntlet_recovery", recoveryLabels, PC_GAUNTLET_RECOVERIES, recovery);
    if (recoveryPicked != recovery) pcGauntletSetRecovery(recovery = recoveryPicked);
    // Auto (xg-9rjj.3): the COM fights with the party (port/src/game/battle/com.c); its level and
    // whether its turns show are the battle modes' own settings.
    static const char* const fighters[2] = {N_("Player"), N_("COM")};
    static const char* const levels[3] = {N_("Easy"), N_("Normal"), N_("Hard")};
    static const char* const turns[2] = {N_("Act at once"), N_("Show its choices")};
    int com = pcGauntletAutoSetting() != 0;
    int comPicked = pick(N_("Party fights by"), "##gauntlet_auto", fighters, 2, com);
    if (comPicked != com) pcGauntletSetAuto(com = comPicked);
    if (com) {
        int level = pcArenaComLevelSetting();
        int levelPicked = pick(N_("COM level"), "##gauntlet_com_level", levels, 3, level);
        if (levelPicked != level) pcArenaSetComLevel(levelPicked);
        int show = pcArenaComShowSetting() != 0;
        int showPicked = pick(N_("COM turns"), "##gauntlet_com_show", turns, 2, show);
        if (showPicked != show) pcArenaSetComShow(showPicked);
    }
    timerOption();
    const char* why = nullptr;
    bool available = pcGauntletLaunchAvailable(&why) != 0;
    ImGui::BeginDisabled(!available || fights <= 0);
    if (ImGui::Button(tr("Start"))) {
        bool started = pcGauntletLaunch(G.bosses.data(), (int)G.bosses.size(), save) > 0;
        sfx::play(started ? sfx::CHOOSE : sfx::BUZZ);
        if (started) {
            captureBattleMenuOnRender();
            resumeGame();
        }
    }
    ImGui::EndDisabled();
    if (why) hint("%s", tr(why));
    if (G.scanned && G.discs != 0 && G.discs != 3) {
        hint("Only disc %d is configured. The boss list uses that disc.", G.discs == 1 ? 1 : 2);
    }
    if (com) hint("The COM fights with your party while you watch. Its clears are not kept as records.");
    bool cheats = false;
    for (int i = 0; i < PC_CHEAT_COUNT; i++) cheats = cheats || pcGameplayCheatSetting(i) != 0;
    if (cheats) hint("A cheat is on (F1 > Battles > Cheats): a clear is not kept as a record.");
    hint("When you leave the gauntlet, play resumes where you were.");
    hint("Between fights: Full restores HP, EP, Gear HP and fuel; None keeps them as the fight left them; "
         "25%% or 50%% of each maximum; Revive only brings a knocked-out member back at 10%% HP. Items used "
         "stay used for the run.");
    int last = pcGauntletLastResult();
    if (last >= 0) hint(last ? "The last run was cleared." : "The last run ended before its last fight.");
    records();
}

} // namespace menu
