// The question at the start after a crash, and the window "Report a problem" that it is a part of (ui/report.cpp): the
// buttons with a pad, a mouse, a finger and the keyboard, what each opens and when, that a second press does nothing in
// a view just shown, and that a crash whose report was made is not asked about again. The menu's look, the ZIP, the
// browser and the file manager are stand-ins that note what they are asked for; the settings are real, in the scratch
// folder that comes as the argument.
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

#include "imgui.h"
#include "imgui_internal.h"
#include "qrcodegen.h"
#include "ui/l10n.h"
#include "ui/menu.h"
#include "ui/options.h"
#include "ui/reportfiles.h"
#include "ui/sfx.h"
#include "ui/skin.h"
#include "ui/wrapped.h"

extern "C" {
#include "system/crashlog.h"
#include "system/openurl.h"
#include "system/settings.h"
#include "update/update_check.h"
}

static int checks, failures;
#include "test/check.h"

// ---- what the window is given, and what it asked for ----

static menu::ReportCrash crash;
static bool lastCrashed = true, browser, disk; // whether a browser opens, and the ZIP can be written
static UpdateStatus update;
static std::vector<std::string> asked; // "zip", "folder <path>", "page <address>", "back", "buzz", in their order
static std::string words;              // the window's text, of the last frame

static const char CRASH[] = "xenogears: the game crashed: SIGSEGV (a bad memory access) at address 0x18\n"
                            "    2026.12.24.0 (tarball), US, the Enhanced engine, Linux\n"
                            "    showing: battle, field 112\n"
                            "    #00 pc 00000000001a2b3c  xenogears\n"
                            "xenogears: the end of the crash\n";
static const char CRASH_ID[] = "2026.12.24.0 xenogears+0x1a2b3c";
static const char RELEASE[] = "https://example.com/the-release";

int crashLogLastCrashed(void) { return lastCrashed; }
const char* crashLogFile(void) { return "/saves/last-crash.log"; }
const UpdateStatus* updateStatus(void) { return &update; }
int openFolder(const char* path) { asked.push_back(std::string("folder ") + path); return 1; }
int openWebAddress(const char* address) { asked.push_back(std::string("page ") + address); return browser; }

const char* l10nText(const char* english) { return english; }
void wrappedText(const char* fmt, ...) {
    char text[1000];
    va_list args;
    va_start(args, fmt);
    SDL_vsnprintf(text, sizeof text, fmt, args);
    va_end(args);
    menu::textLines(text);
}

namespace skin {
const ImVec4 textDimmed, textGood, textWarning, textError;
float unit() { return 2; }
bool checkbox(const char* label, bool* v) { return ImGui::Checkbox(label, v); }
void frameWindow(bool) {}
}

namespace sfx {
void play(Sound sound) { asked.push_back(sound == BACK ? "back" : sound == BUZZ ? "buzz" : "another sound"); }
}

namespace menu {
void nextModal() {
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(display.x / 2, display.y / 2), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
}
void modalStyleEnd() {}
void textLines(const char* text) {
    ImGui::TextWrapped("%s", text);
    words += std::string(text) + "\n";
}
void hint(const char*, ...) {}

ReportCrash reportCrash() { return crash; }
ReportFacts reportFacts(const std::string& crashLog, std::string& crashId) {
    ReportFacts facts;
    readCrash(crashLog, facts, crashId);
    return facts;
}
std::string reportSave(bool logs, const std::string& crashLog) {
    asked.push_back(std::string("zip") + (logs ? ", the log" : "") + (crashLog.empty() ? "" : ", the crash"));
    if (disk) return "/saves/reports/report.zip";
    SDL_SetError("the disk is full");
    return "";
}

namespace opt {
bool indexing() { return false; }
bool row(const char*, const char*, int, const char*) { return true; }
}
}

// ---- the player ----

static bool frame() {
    words.clear();
    ImGui::NewFrame();
    const bool closed = menu::drawCrashQuestion();
    ImGui::EndFrame();
    return closed;
}

// Frames in which the window stays open.
static void frames(int count) {
    for (int i = 0; i < count; i++) EXPECT(!frame());
}

// More than half a second: a new view takes the cursor, and what is to open opens.
static void wait() {
    frames(35);
}

static void seconds(float time) {
    ImGui::GetIO().DeltaTime = time;
    EXPECT(!frame());
    ImGui::GetIO().DeltaTime = 1 / 60.0f;
}

// Whether the window closed.
static bool press(ImGuiKey key) {
    ImGui::GetIO().AddKeyEvent(key, true);
    const bool closed = frame();
    ImGui::GetIO().AddKeyEvent(key, false);
    if (!closed) wait();
    return closed;
}

// Twice as fast as a player can: the second press comes when the first one's view is new.
static void pressTwice(ImGuiKey key) {
    for (bool down : {true, false, true, false}) {
        ImGui::GetIO().AddKeyEvent(key, down);
        frames(3);
    }
    wait();
}

static void click(ImVec2 at) {
    ImGui::GetIO().AddMousePosEvent(at.x, at.y);
    for (bool down : {true, false}) {
        frames(1);
        ImGui::GetIO().AddMouseButtonEvent(0, down);
    }
    frames(1);
}

// The middle of the button that has the cursor.
static ImVec2 cursorAt() {
    ImGuiWindow* question = ImGui::FindWindowByName("##crash-question");
    return ImGui::WindowRectRelToAbs(question, question->NavRectRel[ImGuiNavLayer_Main]).GetCenter();
}

static bool says(const char* text) {
    return words.find(text) != std::string::npos;
}

static bool crashReported() {
    const char* reported = settingsGet("crash_reported");
    return reported != nullptr && std::strcmp(reported, CRASH_ID) == 0;
}

static void focusIs(const char* button) {
    const ImGuiContext& g = *ImGui::GetCurrentContext();
    ImGuiWindow* question = ImGui::FindWindowByName("##crash-question");
    EXPECTF(question && g.NavWindow == question && g.NavId == question->GetID(button), "%s", button);
}

// What was asked for since the last look.
static void askedIs(const std::vector<std::string>& expected) {
    std::string got;
    for (const std::string& one : asked) got += "\n  " + one;
    EXPECTF(asked == expected, "%s", got.c_str());
    asked.clear();
}

static ImGuiIO& startContext() {
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(1280, 800);
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    unsigned char* pixels;
    int width, height;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    ImGui::SetNavCursorVisible(true); // as the menu does when it opens
    asked.clear();
    browser = disk = true;
    return io;
}

static ImGuiIO& openQuestion() {
    ImGuiIO& io = startContext();
    menu::crashQuestionOpened();
    wait();
    focusIs("Make a report");
    return io;
}

static void finish(const std::vector<std::string>& expected) {
    askedIs(expected);
    ImGui::DestroyContext();
}

// ---- the checks ----

static void whenToAsk() {
    crash = {};
    EXPECT(!menu::crashQuestionWanted()); // none, or more than two weeks old
    crash = {CRASH, "yesterday"};
    EXPECT(menu::crashQuestionWanted());
    settingsSet("crash_reported", CRASH_ID);
    EXPECT(!menu::crashQuestionWanted());
    settingsSet("crash_reported", "2026.12.23.0 xenogears+0x1a2b3c"); // the same place in another version
    EXPECT(menu::crashQuestionWanted());
    settingsUnset("crash_reported");

    // Not after a crash in the question itself: every start could end there. After the question, though.
    const std::string opened = "xenogears: a message\nui: crash question open (vblank 0); the game is paused\n";
    crash.log = opened + CRASH;
    EXPECT(!menu::crashQuestionWanted());
    crash.log = opened + "ui: crash question closed; the game goes on\n" + CRASH;
    EXPECT(menu::crashQuestionWanted());
    crash.log = CRASH;
}

// "Not now" in every way there is, and that it opens nothing. In: the button's place.
static void notNow() {
    openQuestion();
    press(ImGuiKey_GamepadDpadRight);
    focusIs("Open the folder");
    press(ImGuiKey_GamepadDpadRight);
    focusIs("Not now");
    const ImVec2 button = cursorAt();
    EXPECT(press(ImGuiKey_GamepadFaceDown));
    finish({"back"});

    // SDL gives a finger's tap as the left mouse button with the touchscreen as its source.
    for (ImGuiMouseSource source : {ImGuiMouseSource_Mouse, ImGuiMouseSource_TouchScreen}) {
        ImGuiIO& io = openQuestion();
        io.AddMouseSourceEvent(source);
        io.AddMousePosEvent(button.x, button.y);
        EXPECT(!frame());
        io.AddMouseButtonEvent(0, true);
        EXPECT(!frame());
        io.AddMouseButtonEvent(0, false);
        EXPECT(frame());
        finish({"back"});
    }

    for (ImGuiKey back : {ImGuiKey_Escape, ImGuiKey_GamepadFaceRight}) {
        openQuestion();
        EXPECT(press(back));
        finish({"back"});
    }
}

// The question's other buttons: the folder of the crash's log, and a newer version's page, once per press and not
// again for three seconds.
static void folderAndRelease() {
    SDL_strlcpy(update.available, "2026.12.25.0", sizeof update.available);
    SDL_strlcpy(update.availablePage, RELEASE, sizeof update.availablePage);
    openQuestion();
    press(ImGuiKey_GamepadDpadRight);
    focusIs("Open the release page");
    press(ImGuiKey_GamepadFaceDown);
    press(ImGuiKey_GamepadFaceDown);
    askedIs({std::string("page ") + RELEASE});
    seconds(3);
    press(ImGuiKey_GamepadFaceDown);
    askedIs({std::string("page ") + RELEASE});
    press(ImGuiKey_GamepadDpadRight);
    focusIs("Open the folder");
    press(ImGuiKey_GamepadFaceDown);
    finish({"folder /saves"});
    update = {};
}

// From the question to the form and back into the game.
static void report() {
    openQuestion();
    press(ImGuiKey_GamepadFaceDown);
    focusIs("Save and open the form");
    press(ImGuiKey_Escape); // Cancel: the question again
    focusIs("Make a report");
    askedIs({"back"});
    press(ImGuiKey_GamepadFaceDown);
    EXPECT(!crashReported());
    // Save and open the form: the ZIP now, a frame to show its path, its folder, and a frame later the form in front.
    ImGui::GetIO().AddKeyEvent(ImGuiKey_GamepadFaceDown, true);
    EXPECT(!frame());
    ImGui::GetIO().AddKeyEvent(ImGuiKey_GamepadFaceDown, false);
    EXPECT(asked.size() == 1 && asked[0] == "zip, the log, the crash");
    frames(1); // the window shows the ZIP's path before the system is asked
    EXPECT(asked.size() == 1);
    frames(1); // its folder first, no form yet
    EXPECT(asked.size() == 2 && asked[1] == "folder /saves/reports");
    frames(1); // a frame later the form
    EXPECT(asked.size() == 3);
    wait();
    focusIs("Open the form");
    const std::string form = asked.empty() ? "" : asked.back();
    EXPECT(form.rfind(std::string("page ") + menu::REPORT_FORM, 0) == 0 && form.find("xenogears%2B0x1a2b3c") != std::string::npos);
    asked.clear();
    EXPECT(says("sign in") && says("1. In the form, write what happened")); // the crash is its title
    EXPECT(crashReported() && !menu::crashQuestionWanted());

    press(ImGuiKey_GamepadFaceDown); // too soon: the browser is on its way
    askedIs({});
    seconds(3);
    press(ImGuiKey_GamepadFaceDown);
    askedIs({form});
    EXPECT(press(ImGuiKey_Escape));
    finish({"back"});
    settingsUnset("crash_reported");
}

// A second press, or a click, that comes when the view is new does nothing: the player has not read it yet.
static void tooSoon() {
    openQuestion();
    const ImVec2 report = cursorAt();
    pressTwice(ImGuiKey_GamepadFaceDown);
    askedIs({}); // no ZIP yet: the view says what is in it, and what is public
    const ImVec2 save = cursorAt();
    press(ImGuiKey_GamepadDpadRight);
    focusIs("Save only");
    pressTwice(ImGuiKey_GamepadFaceDown);
    askedIs({"zip, the log, the crash"}); // and no form
    finish({});

    openQuestion();
    click(report);
    frames(6); // the window has its new size
    click(save);
    askedIs({});
    wait();
    click(save);
    wait();
    EXPECT(asked.size() == 3 && asked[0] == "zip, the log, the crash");
    asked.clear();
    finish({});
    settingsUnset("crash_reported");
}

// What the player takes out stays out: up from the first button are the crash's box and the log's.
static void boxes() {
    openQuestion();
    press(ImGuiKey_GamepadFaceDown);
    press(ImGuiKey_GamepadDpadUp);
    focusIs("This is about the crash of yesterday");
    press(ImGuiKey_GamepadFaceDown);
    press(ImGuiKey_GamepadDpadDown);
    press(ImGuiKey_GamepadFaceDown);
    EXPECT(asked.size() == 3 && asked[0] == "zip, the log" && asked[2].find("0x1a2b3c") == std::string::npos);
    EXPECT(says("add a title") && !crashReported());
    asked.clear();
    finish({});

    openQuestion();
    press(ImGuiKey_GamepadFaceDown);
    press(ImGuiKey_GamepadDpadUp);
    press(ImGuiKey_GamepadDpadUp);
    focusIs("Add the game's log");
    press(ImGuiKey_GamepadFaceDown);
    press(ImGuiKey_GamepadDpadDown);
    press(ImGuiKey_GamepadDpadDown);
    press(ImGuiKey_GamepadFaceDown);
    EXPECT(asked.size() == 3 && asked[0] == "zip, the crash");
    asked.clear();
    finish({});
    settingsUnset("crash_reported");
}

// No ZIP, as on a full disk or in a run without a save folder: the window says why, and the form opens all the same.
static void withoutZip() {
    openQuestion();
    disk = false;
    press(ImGuiKey_GamepadFaceDown);
    press(ImGuiKey_GamepadFaceDown);
    focusIs("Open the form");
    EXPECT(asked.size() == 2 && asked[1].rfind("page ", 0) == 0);
    EXPECT(says("Could not save the ZIP: the disk is full") && says("A report without the ZIP helps too."));
    asked.clear();
    finish({});
    settingsUnset("crash_reported");
}

// "Save only": a ZIP and nothing opened, so the crash is asked about again.
static void saveOnly() {
    openQuestion();
    press(ImGuiKey_GamepadFaceDown);
    press(ImGuiKey_GamepadDpadRight);
    focusIs("Save only");
    press(ImGuiKey_GamepadFaceDown);
    focusIs("Open the form");
    askedIs({"zip, the log, the crash"});
    EXPECT(menu::crashQuestionWanted());
    EXPECT(press(ImGuiKey_Escape));
    finish({"back"});
}

// Where no browser opens, and in a Steam Deck's game mode, the window goes on to the ways without one.
static void withoutBrowser() {
    openQuestion();
    browser = false;
    press(ImGuiKey_GamepadFaceDown);
    press(ImGuiKey_GamepadFaceDown);
    focusIs("Copy the address###copy");
    EXPECT(ImGui::FindWindowByName("##crash-question")->DrawList->VtxBuffer.Size > 4 * 1000); // the QR code's squares
    EXPECT(asked.size() == 4 && asked.back() == "buzz");
    EXPECT(says("sign in"));
    asked.clear();
    EXPECT(!crashReported()); // the player has no form yet
    press(ImGuiKey_GamepadFaceDown);
    EXPECT(crashReported());
    press(ImGuiKey_Escape); // Back: to the steps
    focusIs("Open the form");
    EXPECT(press(ImGuiKey_Escape));
    finish({"back", "back"});
    settingsUnset("crash_reported");

    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "GAMESCOPE_WAYLAND_DISPLAY", "gamescope-0", true);
    openQuestion();
    press(ImGuiKey_GamepadFaceDown);
    press(ImGuiKey_GamepadFaceDown);
    focusIs("Copy the address###copy");
    EXPECT(asked.size() == 2 && asked[0] == "zip, the log, the crash" && asked[1].rfind("page ", 0) == 0); // no folder
    asked.clear();
    finish({});
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "GAMESCOPE_WAYLAND_DISPLAY");
    settingsUnset("crash_reported");
}

// The longest address made for the QR code goes into one of the size that the window keeps room for.
static void longestCode() {
    std::string address(menu::REPORT_QR_LIMIT, 'a');
    uint8_t work[qrcodegen_BUFFER_LEN_FOR_VERSION(menu::REPORT_QR_VERSION)], code[sizeof work];
    const auto encoded = [&] {
        return qrcodegen_encodeText(address.c_str(), work, code, qrcodegen_Ecc_LOW, 1, menu::REPORT_QR_VERSION,
                                    qrcodegen_Mask_AUTO, true);
    };
    EXPECT(encoded() && qrcodegen_getSize(code) == 97);
    address += 'a';
    EXPECT(!encoded());
}

// F1's row, with the window as a popup. The cursor starts on its first button, Make a report.
static void menuFrames(int frames) {
    for (int i = 0; i < frames; i++) {
        ImGui::NewFrame();
        ImGui::Begin("menu");
        menu::reportRows();
        ImGui::End();
        ImGui::EndFrame();
    }
}

static void menuPress() {
    ImGui::GetIO().AddKeyEvent(ImGuiKey_GamepadFaceDown, true);
    menuFrames(1);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_GamepadFaceDown, false);
    menuFrames(35);
}

// What a report made in F1 has in its ZIP when the player changes nothing.
static std::string menuZip() {
    startContext();
    menuFrames(3);
    menuPress();
    menuPress(); // Save and open the form
    ImGui::DestroyContext();
    return asked.empty() ? "" : asked[0];
}

static void inTheMenu() {
    EXPECT(menuZip() == "zip, the log, the crash" && crashReported());
    EXPECT(menuZip() == "zip, the log"); // the crash's report was made just now: this one is about something else
    settingsUnset("crash_reported");
    lastCrashed = false;
    EXPECT(menuZip() == "zip, the log"); // an older crash
    lastCrashed = true;

    // ImGui keeps a popup open while the menu is closed: gone when the menu opens again, as it would block the commands.
    startContext();
    menuFrames(3);
    menuPress();
    const ImVector<ImGuiPopupData>& popups = ImGui::GetCurrentContext()->OpenPopupStack;
    EXPECT(popups.Size == 1);
    menu::reportOpened();
    EXPECT(popups.Size == 0);
    finish({});
}

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    const std::string settings = std::string(argv[1]) + "/settings.ini";
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_SETTINGS", settings.c_str(), true);
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "GAMESCOPE_WAYLAND_DISPLAY");
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy"); // for the clipboard, a program's own there
    CHECK(SDL_Init(SDL_INIT_VIDEO));

    whenToAsk();
    notNow();
    folderAndRelease();
    report();
    tooSoon();
    boxes();
    saveOnly();
    withoutZip();
    withoutBrowser();
    longestCode();
    inTheMenu();

    SDL_Quit();
    std::printf("crash question: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
