// "Report a problem" (F1 > System): a ZIP of what a bug report needs, saved beside settings.ini (reportfiles.h), and
// the report form in the browser, with the facts the game knows filled in (reportform.h). The player writes what
// happened, adds the ZIP and sends the form: the game sends nothing by itself.
//
// One window, a view at a time:
//   QUESTION   at the start after a crash, before the game (ui.h uiAskCrash): a report, or not now
//   ASK        what will happen, what goes into the ZIP, and that a report is public
//   STEPS      where the ZIP is, and what is left to do in the form
//   ELSEWHERE  the form without a browser here: a QR code for a phone, and an address short enough to type. The
//              system never says whether a page opened, so this is always one press away
//
// On Android the app shows its report on a screen of its own (CrashReportActivity.java), and the row opens that.

#include <stdio.h>

#include <algorithm>
#include <string>

#include "imgui.h"
#include "l10n.h"
#include "menu.h"
#include "options.h"
#include "reportfiles.h"

#ifdef __ANDROID__

#include "diagnostics.h"

extern "C" {
#include "system/android.h"
#include "system/netplay.h"
}

namespace menu {

void reportRows() {
    const char* const about =
        N_("Shows the app's report, with Copy, Share and the report form. GitHub asks for a free account.");
    if (!opt::row("Bug report", nullptr, opt::SIMPLE, about)) return;
    ImGui::BeginDisabled(netplayActive()); // a match ends when the player comes back from another screen
    if (ImGui::Button(tr("Make a report")) && !opt::indexing()) {
        // The screen shows the log's last lines: report.txt's go in there, but for the timings at its end.
        std::string facts = diagnosticsReport(), noCrash;
        facts.resize(std::min(facts.size(), facts.find("\nrecent_timing_samples=")));
        fprintf(stderr, "%s\n", facts.c_str());
        const std::string address = reportAddress(reportFacts("", noCrash), REPORT_LIMIT);
        androidActivityActionText("reportProblem", address.c_str());
    }
    ImGui::EndDisabled();
    hint(about);
}

} // namespace menu

#else

#include <SDL3/SDL.h>
#include <math.h>
#include <string.h>

#include "imgui_internal.h" // the popup left open when the menu closed (reportOpened)
#include "qrcodegen.h"
#include "sfx.h"
#include "skin.h"
#include "wrapped.h"

extern "C" {
#include "system/crashlog.h"
#include "system/openurl.h"
#include "system/settings.h"
#ifdef XG_UPDATER
#include "update/update_check.h"
#endif
}

namespace menu {

namespace {

enum View { QUESTION, ASK, STEPS, ELSEWHERE };

constexpr double REST = 3;     // seconds (pageButton)
constexpr double UNREAD = 0.5; // seconds (drawReport)

struct {
    View view;
    double shown;           // when it was drawn first, by ImGui's clock; -1 before that
    bool question;          // the window began with QUESTION: Cancel goes back there
    bool fresh;             // the view is new: the cursor goes to its first button
    bool logs, aboutCrash;  // the checkboxes
    ReportCrash crash;
    std::string crashId;    // what crashed (readCrash)
    std::string address;    // the form's, filled in
    uint8_t code[qrcodegen_BUFFER_LEN_FOR_VERSION(REPORT_QR_VERSION)]; // and as a QR code, with fewer facts
    std::string zip, why;   // where the ZIP is, or why there is none
    int opening;            // frames until the form opens (openNext)
    double formOpened, releaseOpened; // when, by ImGui's clock; -REST before the first time
    bool noBrowser, copied;
} r;
double listOpened = -REST;  // the page of the reports so far, and whether that failed
bool listFailed;

// The menu's text in a colour (its gold, its red): an N_() string.
void colouredLines(const ImVec4& colour, const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, colour);
    textLines(text);
    ImGui::PopStyleColor();
}

// The next button on this line if it fits, else on the next (as sections.cpp's).
void sameLineFor(const char* label) {
    float w = ImGui::CalcTextSize(tr(label), NULL, true).x + ImGui::GetStyle().FramePadding.x * 2;
    ImGui::SameLine();
    if (ImGui::GetContentRegionAvail().x < w) ImGui::NewLine();
}

// Text with a path or an address in it: its lines are cut after a slash.
void pathLines(const std::string& text) {
    const float room = ImGui::GetContentRegionAvail().x;
    std::string line;
    for (size_t from = 0, to; from < text.size(); from = to) {
        to = std::min(text.find_first_of("/\\", from), text.size() - 1) + 1;
        const std::string part = text.substr(from, to - from);
        if (!line.empty() && ImGui::CalcTextSize((line + part).c_str()).x > room) {
            wrappedText("%s", line.c_str());
            line.clear();
        }
        line += part;
    }
    wrappedText("%s", line.c_str());
}

// A button that opens a page (label: an N_() string) rests for three seconds after each use: a browser takes its time,
// and a second press would open the page once more. Dimmed and not disabled: the cursor stays on it.
bool pageButton(const char* label, double lastOpened) {
    const bool rests = ImGui::GetTime() - lastOpened < REST;
    if (rests) ImGui::PushStyleColor(ImGuiCol_Text, skin::textDimmed);
    const bool pressed = ImGui::Button(tr(label));
    if (rests) ImGui::PopStyleColor();
    return pressed && !rests;
}

// A Steam Deck's game mode: no desktop, so no file manager to show a folder, and a browser that is hard to type in.
bool gameMode() {
    return SDL_getenv("GAMESCOPE_WAYLAND_DISPLAY") != nullptr;
}

void show(View view) {
    r.view = view;
    r.shown = -1;
    r.fresh = true;
    r.copied = false;
}

bool unread() {
    return ImGui::GetTime() - r.shown < UNREAD;
}

// Before a view's first button: the cursor goes there when the view is new.
void cursorHere() {
    if (!r.fresh || unread()) return;
    ImGui::SetKeyboardFocusHere();
    r.fresh = false;
}

bool cancelled() {
    return ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false);
}

// Whether a log ends in a crash that no report was made of yet (reportMade).
bool unreported(const std::string& log) {
    ReportFacts crash;
    std::string id;
    if (!readCrash(log, crash, id)) return false;
    const char* reported = settingsGet("crash_reported");
    return id.empty() || reported == nullptr || id != reported;
}

// The player has the form: a crash that it is about counts as reported.
void reportMade() {
    if (r.crashId.empty()) return;
    settingsDescribe("crash_reported", "crash_reported: the last crash that a report was made of (its version and "
                                       "place); the same one is not asked about at the next start");
    settingsSet("crash_reported", r.crashId.c_str());
    settingsSave();
}

void openReport() {
    r = {};
    r.logs = true;
    r.crash = reportCrash();
    r.aboutCrash = crashLogLastCrashed() && unreported(r.crash.log);
    r.formOpened = r.releaseOpened = -REST;
    show(ASK);
}

void openForm() {
    r.formOpened = ImGui::GetTime();
    r.noBrowser = openWebAddress(r.address.c_str()) == 0;
    if (r.noBrowser) {
        sfx::play(sfx::BUZZ);
        show(ELSEWHERE);
    } else {
        reportMade();
    }
}

// Once the window says where the ZIP is: its folder, and a frame later the form, which is to be in front of it. The
// system can take seconds over either.
void openNext() {
    if (r.opening == 0) return;
    r.opening--;
    if (r.opening == 1 && !r.zip.empty() && !gameMode()) openFolder(folderOf(r.zip).c_str());
    if (r.opening == 0) openForm();
}

// The ZIP, then what the player does with it; form: the form opens too.
void saveReport(bool form) {
    const std::string crashLog = r.aboutCrash ? r.crash.log : "";
    const ReportFacts facts = reportFacts(crashLog, r.crashId);
    r.address = reportAddress(facts, REPORT_LIMIT);
    uint8_t work[sizeof r.code];
    qrcodegen_encodeText(reportAddress(facts, REPORT_QR_LIMIT).c_str(), work, r.code, qrcodegen_Ecc_LOW, 1,
                         REPORT_QR_VERSION, qrcodegen_Mask_AUTO, true);
    r.zip = reportSave(r.logs, crashLog);
    if (r.zip.empty()) r.why = SDL_GetError();
    fprintf(stderr, "report: %s%s\n", r.zip.empty() ? "no ZIP: " : "saved ", (r.zip.empty() ? r.why : r.zip).c_str());
    if (form) {
        r.opening = 3;
        r.formOpened = ImGui::GetTime(); // its button rests from now on
    }
    show(form && gameMode() ? ELSEWHERE : STEPS);
}

// The views: each is false when the window is to close.

bool drawQuestion() {
    textLines("The last run ended in a crash. Make a report?");
#ifdef XG_UPDATER
    const UpdateStatus* update = updateStatus(); // what an earlier check found
    if (update->available[0] != '\0') {
        ImGui::PushStyleColor(ImGuiCol_Text, skin::textGood);
        wrappedText(tr("Version %s is out and may already fix it."), update->available);
        ImGui::PopStyleColor();
    }
#endif
    ImGui::Spacing();
    cursorHere();
    if (ImGui::Button(tr("Make a report"))) show(ASK);
#ifdef XG_UPDATER
    if (update->available[0] != '\0') {
        sameLineFor("Open the release page");
        if (pageButton(N_("Open the release page"), r.releaseOpened)) {
            r.releaseOpened = ImGui::GetTime();
            openWebAddress(update->availablePage);
        }
    }
#endif
    sameLineFor("Open the folder");
    if (ImGui::Button(tr("Open the folder"))) openFolder(folderOf(crashLogFile()).c_str());
    sameLineFor("Not now");
    const bool notNow = ImGui::Button(tr("Not now")) || cancelled();
    if (notNow) sfx::play(sfx::BACK);
    textLines("Not now: last-crash.log stays in the save folder, and F1, System, Report a problem makes the report later.");
    return !notNow;
}

bool drawAsk() {
    textLines("The game saves a ZIP and opens the report form on GitHub in your browser. There you write what happened, add "
              "the ZIP and send the form.");
    ImGui::Spacing();
    textLines("In the ZIP: the version, your system, the graphics chip and its driver, the disc's release, the settings you "
              "changed, where you are in the game, some numbers about this run, and recent timings if the performance "
              "overlay or log is on. No saves and nothing from the disc.");
    ImGui::Spacing();
    skin::checkbox(tr("Add the game's log"), &r.logs);
    textLines("The log can name the files you opened. Their folders show as *. Look through it before you send it.");
    if (!r.crash.log.empty()) {
        char label[200];
        snprintf(label, sizeof label, tr("This is about the crash of %s"), r.crash.when.c_str());
        skin::checkbox(label, &r.aboutCrash);
    }
    ImGui::Spacing();
    colouredLines(skin::textWarning, N_("The form is public. A file is public as soon as you add it, before you send the "
                                        "form."));
    ImGui::Spacing();
    cursorHere();
    if (ImGui::Button(tr("Save and open the form"))) saveReport(true);
    sameLineFor("Save only");
    if (ImGui::Button(tr("Save only"))) saveReport(false);
    sameLineFor("Cancel");
    if (ImGui::Button(tr("Cancel")) || cancelled()) {
        sfx::play(sfx::BACK);
        if (!r.question) return false;
        show(QUESTION);
    }
    return true;
}

// Where the ZIP is, or why there is none.
void savedLine() {
    if (!r.zip.empty()) {
        char saved[4200];
        snprintf(saved, sizeof saved, tr("Saved: %s"), r.zip.c_str());
        pathLines(saved);
    } else if (!r.why.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, skin::textError);
        wrappedText(tr("Could not save the ZIP: %s"), r.why.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::Spacing();
}

void openFolderButton() {
    if (r.zip.empty()) return;
    if (ImGui::Button(tr("Open the folder"))) openFolder(folderOf(r.zip).c_str());
}

const char* const SIGN_IN = N_("If GitHub asks you to sign in, do that first. An account is free.");

bool drawSteps() {
    savedLine();
    textLines(SIGN_IN);
    if (r.why.empty()) {
        // A crash is the form's title already (reportform.h readCrash).
        textLines(r.aboutCrash ? N_("1. In the form, write what happened and what you did before it.")
                               : N_("1. In the form, add a title and write what happened and what you did before it."));
        textLines("2. Drag the ZIP from its folder into the form's Files box, or choose it there.");
        textLines("3. Send the form.");
    } else {
        textLines("A report without the ZIP helps too.");
    }
    if (r.formOpened >= 0) textLines("No form in sight? It may have opened behind the game (Alt+Tab).");
    ImGui::Spacing();
    cursorHere();
    if (pageButton(N_("Open the form"), r.formOpened)) openForm();
    if (!r.zip.empty()) sameLineFor("Open the folder");
    openFolderButton();
    sameLineFor("No browser here?");
    if (ImGui::Button(tr("No browser here?"))) show(ELSEWHERE);
    sameLineFor("Close");
    const bool close = ImGui::Button(tr("Close")) || cancelled();
    if (close) sfx::play(sfx::BACK);
    return !close;
}

// The QR code, as large as half the window's width and the screen's height let it be: black on white with the white
// edge that phones look for, each square as many whole pixels as the others.
void drawCode() {
    const int size = qrcodegen_getSize(r.code), edge = 4, squares = size + 2 * edge;
    const float height = ImGui::GetIO().DisplaySize.y - 16 * skin::unit() - 2 * ImGui::GetCurrentWindow()->WindowPadding.y;
    const float square = std::max(1.0f, floorf(std::min(ImGui::GetContentRegionAvail().x / 2, height) / squares));
    ImVec2 at = ImGui::GetCursorScreenPos();
    at = ImVec2(floorf(at.x), floorf(at.y));
    const ImVec2 all(squares * square, squares * square);
    ImDrawList* list = ImGui::GetWindowDrawList();
    list->AddRectFilled(at, ImVec2(at.x + all.x, at.y + all.y), IM_COL32_WHITE);
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            if (!qrcodegen_getModule(r.code, x, y)) continue;
            const ImVec2 corner(at.x + (edge + x) * square, at.y + (edge + y) * square);
            list->AddRectFilled(corner, ImVec2(corner.x + square, corner.y + square), IM_COL32_BLACK);
        }
    }
    ImGui::Dummy(all);
}

bool drawElsewhere() {
    drawCode();
    ImGui::SameLine(0, 18 * skin::unit()); // the menu's cursor stands there, beside a button
    ImGui::BeginGroup();
    if (r.noBrowser) colouredLines(skin::textError, N_("No browser could be opened."));
    textLines("Scan this with a phone, or type the address.");
    pathLines(REPORT_FORM_TO_TYPE);
    ImGui::Spacing();
    savedLine();
    if (gameMode() || r.noBrowser) textLines(SIGN_IN); // the first view the player gets to read after the ZIP
    if (gameMode()) textLines("In the Steam Deck's game mode, add the ZIP from desktop mode.");
    textLines("A report without the ZIP helps too.");
    ImGui::Spacing();
    cursorHere();
    if (ImGui::Button(r.copied ? tr("Copied###copy") : tr("Copy the address###copy"))) {
        r.copied = SDL_SetClipboardText(r.address.c_str());
        if (r.copied) reportMade();
    }
    if (!r.zip.empty()) sameLineFor("Open the folder");
    openFolderButton();
    sameLineFor("Back");
    if (ImGui::Button(tr("Back")) || cancelled()) {
        sfx::play(sfx::BACK);
        show(STEPS);
    }
    sameLineFor("Close");
    const bool close = ImGui::Button(tr("Close"));
    if (close) sfx::play(sfx::BACK);
    ImGui::EndGroup();
    return !close;
}

bool drawView() {
    switch (r.view) {
    case QUESTION: return drawQuestion();
    case ASK: return drawAsk();
    case STEPS: return drawSteps();
    default: return drawElsewhere();
    }
}

// The window's contents: false when it is to close. A view's buttons do nothing for its first half second: what comes
// then is a second press of the button before, or a double click, and the player has not read the new view yet.
bool drawReport() {
    openNext();
    if (r.shown < 0) r.shown = ImGui::GetTime();
    ImGui::PushStyleVar(ImGuiStyleVar_DisabledAlpha, 1); // they look as ever
    ImGui::BeginDisabled(unread());
    const bool stays = drawView();
    ImGui::EndDisabled();
    ImGui::PopStyleVar();
    return stays;
}

// The game's message box (menu.h nextModal), wider: all of it shows at once also where a language is long, and beside
// the QR code.
void nextWindow() {
    const float u = skin::unit();
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const float w = std::min((r.view == ELSEWHERE ? 600 : 440) * u, display.x - 24 * u);
    nextModal();
    ImGui::SetNextWindowSizeConstraints(ImVec2(w, 0), ImVec2(w, display.y - 16 * u));
}

constexpr char POPUP[] = "##report";
constexpr ImGuiWindowFlags BOX = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                 ImGuiWindowFlags_NoTitleBar;

} // namespace

// ---- the question at the start (ui.h uiAskCrash) ------------------------------------------------

bool crashQuestionWanted() {
    const std::string log = reportCrash().log; // "": more than two weeks old, or gone
    // Not when the last run crashed in this very question (menu.cpp's run writes both lines): every start could end there.
    const size_t opened = log.rfind("\nui: crash question open ");
    if (opened != std::string::npos && log.find("\nui: crash question closed", opened) == std::string::npos) return false;
    return unreported(log);
}

void crashQuestionOpened() {
    openReport();
    r.question = true;
    show(QUESTION);
}

// A window of its own and not a popup, for the reason drawUpdateQuestion gives (updates.cpp).
bool drawCrashQuestion() {
    if (r.shown < 0) ImGui::SetNextWindowFocus();
    nextWindow();
    ImGui::Begin("##crash-question", nullptr, BOX | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse);
    modalStyleEnd();
    skin::frameWindow(true);
    const bool done = !drawReport();
    ImGui::End();
    return done;
}

// ---- System > Report a problem (sections.cpp) ---------------------------------------------------

void reportOpened() {
    // ImGui keeps a popup open while the menu is closed; not drawn over the commands, it would block them.
    const auto& popups = GImGui->OpenPopupStack;
    for (int i = 0; i < popups.Size; i++) {
        const ImGuiWindow* box = popups[i].Window;
        if (box != nullptr && strcmp(box->Name, POPUP) == 0) {
            ImGui::ClosePopupToLevel(i, true);
            break;
        }
    }
}

void reportRows() {
    const char* const about =
        N_("Saves a ZIP and opens the report form on GitHub in your browser. The version, the engine, your system, the "
           "graphics chip, the disc's release, the settings you changed and, after a crash, where it happened are filled "
           "in. You write what happened and send it yourself. GitHub asks for a free account.");
    if (!opt::row("Bug report", nullptr, opt::SIMPLE, about)) return;
    if (ImGui::Button(tr("Make a report")) && !opt::indexing()) {
        openReport();
        ImGui::OpenPopup(POPUP);
    }
    sameLineFor("See the reports so far");
    if (pageButton(N_("See the reports so far"), listOpened) && !opt::indexing()) {
        listFailed = openWebAddress(REPORTS_SO_FAR) == 0;
        listOpened = ImGui::GetTime();
    }
    if (listFailed) colouredLines(skin::textError, N_("No browser could be opened."));
    nextWindow();
    const bool open = ImGui::BeginPopupModal(POPUP, NULL, BOX);
    modalStyleEnd();
    if (open) {
        skin::frameWindow(true);
        if (!drawReport()) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    hint(about);
}

} // namespace menu

#endif
