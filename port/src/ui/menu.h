// The settings menu's internals (port/src/ui): menu.cpp runs it (the loop,
// input, the Vulkan side, the script), sections.cpp draws its sections,
// skin.cpp and assets.cpp give it the game's look, dim.cpp darkens the
// picture behind it, sfx.cpp plays its sounds.

#ifndef PORT_UI_MENU_H
#define PORT_UI_MENU_H

#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <string>
#include <vector>

#include "imgui_internal.h"
#include "system/touch.h"

namespace menu {

// F1 may have received the releases while Extras was closed. Keep mouse
// and focus events, but don't let a queued press undo the key reset.
inline void resetExtrasKeys(ImGuiContext& context) {
    auto& queue = context.InputEventsQueue;
    for (int i = queue.Size - 1; i >= 0; --i) {
        if (queue[i].Type == ImGuiInputEventType_Key) queue.erase(&queue[i]);
    }
    context.IO.ClearInputKeys();
}

// Shared by the menu loops and their CPU fixtures.
inline void feedNavButton(ImGuiIO& io, ImGuiKey key, bool down, bool& wasDown, bool quiet, bool swapped) {
    if (down != wasDown && !quiet && !(swapped && down)) {
        io.AddKeyEvent(key, down);
    }
    wasDown = down;
}

inline void setFrameTiming(ImGuiIO& io, float vblank) {
    // One vblank a frame, whatever the clock did. The game's held direction
    // repeats at age 32, then every 4 vblanks (src/main/pad.c). ImGui scales
    // its navigation delay by 0.72 and its navigation repeat rate by 0.8.
    io.DeltaTime = vblank;
    io.KeyRepeatDelay = 31.5f * vblank / 0.72f;
    io.KeyRepeatRate = 4.0f * vblank / 0.80f;
}

// The sections (Search finds a row in any of them). The commands' arc lists them in this order
// before a game runs; in one, Saves comes first (menu.cpp arcOrder).
enum Section {
    DISPLAY,
    AUDIO,
    CONTROLS,
    GAMEPLAY,
    LANGUAGE,
    PACKS,
    SAVES,
    SYSTEM,
    EXTRAS,
    SEARCH,
    PRESETS,
    SECTION_COUNT
};
extern const char* const sectionNames[SECTION_COUNT];

// sections.cpp
// The menu opened: read what may have changed since. keepPlace: it opens where it was left
// (menu_reopen), the section's open submenu too.
void sectionsOpened(bool keepPlace = false);
void drawSection(int section);   // inside the content pane
bool simpleSettings();
// What is in a section, for full help on the section list (menu.cpp readingFrame): how many of its
// rows differ from their defaults, and a line for each of its categories (options.h previewPage), its
// filled save slots, its memory cards or the preset in use.
struct PreviewLine {
    std::string name, value{}; // value "": none (a list, a text)
    bool changed = false;    // the value in purple
    int count = 0;           // the value is "2 changed": the number alone where that does not fit
    bool indent = false;     // under the line before it (what one of a drop-down's values does: HelpPage)
};
struct SectionPreview {
    int changed = 0;
    std::vector<PreviewLine> lines;
};
const SectionPreview& sectionPreview(int section);
// The full page of the help (menu.cpp readingFrame): "Quality > Resolution", and what there is to say of it.
struct HelpPage {
    std::string page, name; // name "": the page alone
    std::vector<PreviewLine> lines;
    bool changed = false;   // the option differs from its default: it can be put back from here
};
enum class ArenaPart { Battling, Versus, Minigames };
void arenaSection(ArenaPart part, void (*resumeGame)());
void arenaFallback(void (*resumeGame)());
void captureBattleMenuOnRender();
void arenaFinishMenuFrame();
// The running game's party against one battle, by its config's bytes (the Bestiary's Fight button); gears:
// the members with a Gear start in it. The page shatters into it as the versus page does. True when it
// started, resumeGame called; else the refusal's sound alone.
bool arenaStartFight(const unsigned char (&config)[0x20], bool gears, int music, void (*resumeGame)());
void gauntletSection(void (*resumeGame)());
void openExtrasNext(const char* target); // at the next vblank, as if chosen in the menu (heropage.cpp)
// The pre-game / setup screen (ui.h uiDiscSetup): pages on the commands' arc,
// plus Settings (opens the full menu before launch), Start and Quit.
enum SetupSection { SETUP_DISCS, SETUP_BIOS, SETUP_PRESETS, SETUP_SECTIONS };
enum { WIZARD_STEPS = 2, WIZARD_LANGUAGE = WIZARD_STEPS, WIZARD_ACCESSIBILITY, WIZARD_CONTROLS,
       WIZARD_ACHIEVEMENTS, WIZARD_PAGES };
inline int wizardParent(int page) { return page == WIZARD_ACHIEVEMENTS ? 1 : 0; }
extern const char* const setupSectionNames[SETUP_SECTIONS];
extern const char* const wizardStepNames[WIZARD_PAGES];
void discSetupOpened(const char* region, bool noDisc, bool startupMenu);
bool setupWizardChoosingMode();
void backToWizardStep(int page);
void drawSetupSection(int section, bool wizard); // inside the content pane
void drawSetupModals();          // root-level setup modals (No BIOS)
bool setupStart();               // Start: true when the images are valid and saved (and the BIOS settled)
void openPreGameSettings();      // open full Settings from the setup wizard/menu
// Before the first start nothing is in the drive and the menu has ImGui's
// plain look: the game's own (its font, frames and sounds) is read from this
// image at the next frame's start, tried once an image (skin.h init).
void gameLookFrom(const char* image);
bool discSetupNoDisc();          // true while no disc image is open yet
bool discSetupCommand(const char* command, const char* argument);
bool discSetupAccepted();
bool discSetupReleaseSwitch(char* folder, unsigned long size); // closed for the other release's disc
const char* discSetupChosen();   // without a disc open: the starting image chosen
bool capturing();                // waiting for a key or button to bind (Esc and B are taken)
bool captureEvent(const SDL_Event* e); // while capturing: every input event; true when used
void sectionsVulkan(void* physical, void* getInstanceProcAddr, void* instance); // sysinfo.h's device and driver

// menu.cpp
float scale();                   // window pixels per game pixel (sizes are in game pixels times this)
void bindingsReset();           // bindings were put back: a key or button held now is no press of what it means from here on
void followCursor();            // the page's layout changed under the cursor: scroll to it as after a move
void scrollAtOnce();            // where the page is scrolled to this frame, it is in the next, without a glide
// touchpad.cpp: the touch pad (system/touch.h) over the game, w x h the target in pixels.
void touchpadDraw(ImDrawList* d, float w, float h);
// pwsubs.cpp: Perfect Works Build's movie subtitles (cd/pwsubs.h) over the movie's picture (its display area
// in the target: x, y, width, height); whether one shows now.
bool pwSubsShown(const int* picture);
void pwSubsDraw(ImDrawList* d, const int* picture);
void markBlock();                // an option's block starts here (at the cursor): scrolling shows it whole
void markEnd();                  // a page's table ends here: nothing below it claims the last row's help
// The row a block is of (options.cpp), as the full page of the help finds it again (options.h readHelp): where
// it is, its label, its keys and the part of its group. A category's entry in its page's list has its group alone.
struct HelpRow {
    int section = SECTION_COUNT; // (of no row: a text, a slot, a button)
    std::string submenu, group, label, keys, part;
};
void markRow(const HelpRow& row); // the block just begun is this row's
void markPagingRow();            // a selectable row inside a shared settings layout block
void markGroupBlock();           // markBlock() at a group's heading: L2/R2 and Ctrl+Up/Down jump to it
SDL_Window* window();
// Soft-keyboard / IME input mode requested by an active text input widget
// (Android / SDL3). Default keeps normal text entry; Username disables
// autocorrect and auto-capitalization; Password uses a hidden password keyboard
// with suggestions, autocorrect, and capitalization disabled so keyboards never
// learn or display credentials.
enum class TextInputKind { Default, Username, Password };
void requestTextInputKind(TextInputKind kind);
inline void fillTextInputProperties(SDL_PropertiesID props, TextInputKind kind,
                                    bool androidInputType =
#ifdef __ANDROID__
                                        true
#else
                                        false
#endif
) {
    if (props == 0 || kind == TextInputKind::Default) return;
    const bool password = kind == TextInputKind::Password;
    SDL_SetNumberProperty(props, SDL_PROP_TEXTINPUT_TYPE_NUMBER,
                          password ? SDL_TEXTINPUT_TYPE_TEXT_PASSWORD_HIDDEN : SDL_TEXTINPUT_TYPE_TEXT_USERNAME);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTINPUT_CAPITALIZATION_NUMBER, SDL_CAPITALIZE_NONE);
    SDL_SetBooleanProperty(props, SDL_PROP_TEXTINPUT_AUTOCORRECT_BOOLEAN, false);
    SDL_SetBooleanProperty(props, SDL_PROP_TEXTINPUT_MULTILINE_BOOLEAN, false);
    if (androidInputType) {
        // Android InputType: TYPE_CLASS_TEXT | TYPE_TEXT_FLAG_NO_SUGGESTIONS, plus
        // TYPE_TEXT_VARIATION_PASSWORD for password fields.
        constexpr Sint64 kAndroidTypeClassText = 0x00000001;
        constexpr Sint64 kAndroidTypeTextVariationPassword = 0x00000080;
        constexpr Sint64 kAndroidTypeTextFlagNoSuggestions = 0x00080000;
        SDL_SetNumberProperty(props, SDL_PROP_TEXTINPUT_ANDROID_INPUTTYPE_NUMBER,
                              kAndroidTypeClassText | kAndroidTypeTextFlagNoSuggestions |
                                  (password ? kAndroidTypeTextVariationPassword : 0));
    }
}
void closeMenu();                // leave the menu at the end of this frame
// The question before the engine restarts (menu.cpp engineBox), once no other box is open: "Restart now" does it,
// "Later" (Esc and B too) keeps the choice for the next launch. Only over a running game, which a restart loses,
// and never in an online session; nothing when that engine runs already or is not there.
enum class EngineAsk {
    BUTTON, // chosen on a button that names the restart
    PRESET, // a preset changed the engine: the cursor starts on Later, as its Apply was just pressed
    SWITCH, // the effects' Engine row: nothing is chosen yet, so it has Cancel too, which Esc and B then mean
};
void askEngineRestart(int engine, EngineAsk by);
// This frame the cursor was put on the section's first control (the section just opened from the
// arc, or stepped to): a page may put it on a control of its own instead.
bool enteredSection();
// menu_reopen: the menu opens where it was left earlier in this run (else on the commands' arc).
bool menuReopen();
void setMenuReopen(bool on);
// menu_preview: show the section description beside the list (menu.cpp drawPreview).
bool menuPreview();
void setMenuPreview(bool on);
bool padHeld(const char* button); // a PS1 button ("select", "square", "confirm"...) held: its keys, gamepads, touch pad
bool padKeyBound(SDL_Scancode key); // bound to any PS1 button in Controls (pad.c keyBound)
// Effective labels ("T, R2", "Tab, Select+R2", "") for a GameControl pair; yieldToGame drops keys pad.c yields to the game.
std::string controlKeysText(const char* keySetting, const char* buttonSetting, const char* defaultKey,
                            unsigned defaultButton, bool yieldToGame = false);
// The dialogue backlog (backlog.cpp; system/backlog.h): the menu opened as
// it (uiRequestBacklog), and each of its frames: true to close.
void backlogOpened();
bool drawBacklog();
// Two languages at once (secondtext.cpp; system/secondtext.h): the menu opened
// as the line on the screen in the second language (uiRequestSecondText).
// Begin: false when there is nothing to show, and nothing opens. Each frame:
// true to close, once its key and button are up.
bool secondTextBegin();
bool drawSecondText();
void secondTextEnd(); // after the last one, whatever closed it
bool keyIsHeld(int scancode); // a key held now, from the window's events
void showSetupSection(int section); // the setup screen: that page, the cursor in it
// A setting's line under its control: the environment overrides it (XG_<KEY>),
// or a note in the hint colour.
void overrideNote(const char* key);
void hint(const char* fmt, ...) IM_FMTARGS(1);
// Text wrapped to the space left, its lines 16 game pixels apart as the
// game's (ImGui's own wrapped text has them a font height, 13, apart).
void textLines(const char* text);
// Wrap `text` into lines fitting `width`, joining them with '\n' into `out`.
void wrapText(const char* text, float width, char* out, size_t size);
// A file or folder path (or `none` in disabled grey), starting at the column's
// left edge on every line and wrapping at / or \ where one fits.
void pathText(const char* path, const char* none);
// Collect markBlock()/hint() calls from a settings pane, then draw the help
// for the row under the cursor using the game's scrolling message box.
class OptionHelp {
public:
    void begin();
    std::string finish();
    const HelpRow& row() const { return at; } // the row under the cursor
    void reset() { selected = 0; maxScroll = 0; pageScroll = 0; at = {}; }
    bool draw(const std::string& text, ImVec2 min, ImVec2 max, float unit, float rightStick);
    float overflow() const { return maxScroll; }

private:
    friend void markBlock();
    friend void markEnd();
    friend void markRow(const HelpRow&);
    friend void hint(const char*, ...);
    struct Block { float y; std::string text; HelpRow row; };
    std::vector<Block> rows;
    ImGuiWindow* window = nullptr;
    size_t selected = 0;
    float pageScroll = 0; // the pane's, when finish() last chose a row
    HelpRow at;
    std::string previousText;
    float scroll = 0, maxScroll = 0;
    int autoWait = 0;
    bool manual = false;
};
// What resets the row the cursor is on, for the way of playing in use (the
// PS1 Start button's glyph or key, and Delete): the descriptions say it.
const char* resetKeysText();
// A folder to type or pick (Browse: the menu's own browser, which offers the
// system's dialog too) and a `use` button (N_() text, or nullptr): true when
// the folder is to be used (the button, a pick, Enter). tag: the field's own
// number for the browser's answer (sections.cpp's fields use 21-908).
bool folderPicker(const char* id, char* buf, size_t size, int tag, const char* use);
// sections.cpp: a path field's text made whole before it is used or saved.
void makeWhole(char* buf, size_t size);
// shaders.cpp: the Display section's shader preset rows (options.h rows).
void shaderPresetRows();
void shadersOpened(); // the menu opened: the shader folder is read again when its rows next show
void movieShaderRows();
std::string shaderInUseName(); // Off without one
// The picture alone, the menu stepped aside (shaders.cpp's "See the picture"): no
// panel and no dim; each frame shaderLookFrame() draws its bar instead, until it
// returns false. lookAvailable: a game picture is behind the menu (not the setup screen).
void lookAtPicture();
bool lookAvailable();
bool gameRunning(); // also true at the title, false in Settings opened before starting a game
bool takeDebugMenuReturn(); // the Extras hub restores the cursor to Debug menu after Cancel
bool shaderLookFrame();
// movies.cpp: the Packs section's movie pack row, and the row of how Discovery writes its PNGs.
void moviePackRows();
void discoveryPngRow();
// packs.cpp: a pack by its settings key (texture_pack, sprite_packs, ...). Its folder: the one beside the
// executable, the one it is looked for in now (settings.ini's, else that one; "" while the pack is off), and the
// one its field shows (while it is off, the one On looks in).
std::string packDefaultFolder(const char* key);
std::string packFolder(const char* key);
std::string packFieldFolder(const char* key);
bool packUse(const char* key, const char* folder); // "" for the default, false leaves the pack alone
const char* packTaker(const char* key, const char* folder); // whose folder that is: key's, or beetle_pack's
void packSwitch(const char* key, bool on);         // off keeps the folder for on
void packReload(const char* key);
int packReloads();                                 // how often a pack was read again: what is kept of one is old
bool packUnused(const char* key);                  // found, and no kind of picture comes from it (beetle_pack: not all)
bool packFor(int kind, int appearance);            // a choice of Display > Textures and art has a pack to show (or needs none)
void packUseForAll(const char* key);               // every kind it has pictures for comes from it
bool packKeeps(const char* key);                   // that kind of picture's setting ("texture_style_hud"): a pack draws it now
void packStatus(const char* key);                  // hint lines: found or not, and why it does not show
// gametext.cpp: the game's text, for Language & text: its language, then a source for each kind of text and where
// translations come from.
void gameTextLanguageRow();
void gameTextRows();
// gametext.cpp: the names as the player spells them (system/gametext.h "names"): a preset, then each name.
void nameRows();
// name_entry.cpp: a name's own spelling written on a screen drawn as the game's name entry (the menu stepped
// aside: menu.cpp showNameEntry), opened from its row; each of its frames, false once it is done (the spelling
// kept and chosen, or left as it was).
void nameEntryOpen(int name);
bool nameEntryFrame();
void showNameEntry();
// The legend's label of a PS1 button ("confirm", "cancel"...) for the way of playing in use (its glyph on a
// controller, its key on a keyboard), whether that way is a controller, and input tracking for other loops (Extras).
const char* menuButtonLegend(const char* button);
bool menuUsesPad();
void stepVirtualPad(unsigned long frame);
void noteInput(const SDL_Event* e, bool mouseEnabled);
// The touch pad's Select/Start top edge in window pixels (or DisplaySize.y when no pad is shown).
float touchPadFloor();
// The active description scrollbar's ImGuiID (for touch-drag protection in loops sharing OptionHelp).
ImGuiID descScrollActiveId();
// gametext.cpp, for the setup wizard: the Game text language row with the other
// release looked for beside `startingImage` (nothing is in the drive yet), the
// translations `found` in the disc folder by name (chosen: saved and used), and
// Another translation... (`*entering`: the wizard shows the fields for its
// images); and a translation's images saved as `name` and chosen as the game's
// text (false, and why in `message`, when a disc does not read as its number).
struct FoundTranslation { std::string name, paths[2]; }; // found in the setup's disc folder
void gameTextLanguageRow(const char* startingImage, const std::vector<FoundTranslation>& found, bool* entering);
bool gameTextUseTranslation(const char* name, const char* disc1, const char* disc2, char* message, size_t size);
// gametext.cpp: the movies' Subtitles row (the port's caption tracks, a text
// pack's, or a saved translation's movies whose subtitles are in the picture:
// cd/movievideo.h) and the Japanese translation track's caption language.
void subtitleTrackRow();
std::string subtitlesInUse(); // the row's words
void captionLanguageRow(bool wizard = false); // wizard: the setup wizard's (no setting keys)
// updates.cpp (a build with the updater, XG_UPDATER): its rows in System > Engine and updates, and
// the question before the game (ui.h uiAskUpdates): its opening, and each of its
// frames (true to close).
void updatesRows();
void updateQuestionOpened();
bool drawUpdateQuestion();
// report.cpp: System's Report a problem group; the menu opened: no window of an earlier visit; and the question at the
// start after a crash (ui.h uiAskCrash): whether to ask it (not again for a crash whose report was made), its opening,
// each of its frames (true to close).
void reportRows();
void reportOpened();
bool crashQuestionWanted();
void crashQuestionOpened();
bool drawCrashQuestion();
// ImGui Vulkan descriptor pool capacity: font atlas, save-state thumbnails,
// dialogue backlog, and up to kAchievementsMaxBadgeTextures badges with headroom.
constexpr uint32_t kUiVulkanDescriptorPoolSize = 320;
constexpr size_t kAchievementsMaxBadgeTextures = 256;

// achievements.cpp: System's Achievements group, progress list, badge cache, and overlays.
void achievementsRows(bool compact = false);
void achievementsMenuOpened();
void achievementsMenuClosed();
void achievementsVulkanShutdown();
bool achievementsOverlayActive();
bool achievementsOverlayReady(bool menuOpen);
void achievementsOverlayDraw(ImDrawList* dl, int w, int h, const int picture[4], int below,
                             const TouchControl* controls, int count);
#if !defined(XG_TEST_HOOKS) || XG_TEST_HOOKS
void achievementsSetClockForTest(uint64_t (*fn)());
void achievementsResetUiForTest();
void achievementsOpenSignInForTest();
bool achievementsSignInOpenForTest();
bool achievementsPasswordEmptyForTest();
void achievementsOpenListForTest();
bool achievementsListOpenForTest();
int achievementsToastQueueCountForTest();
bool achievementsHasProgressForTest();
int achievementsChallengeCountForTest();
int achievementsBadgeTextureCountForTest();
bool achievementsBadgeHasTextureForTest(const char* key);
#endif
// sections.cpp: the question when the game waits for the other disc and no image of it was
// found (cd.h cdSwapTakeMissing): its opening, and each of its frames (true to close).
void discQuestionOpened();
bool drawDiscQuestion();
// states.cpp: the Save states rows in Saves (system/savestate.h).
void statesSection();
void statesOpened(); // the menu opened: no box, question or line of an earlier visit, the slots read again
void statePromptOpened();
bool drawStatePrompt();
const char* statesDeviceKindName(uint32_t kind);
bool statesAnyConfirmKeyDown();
ImVec2 statesModalButtonSize(float u);
// The filled slots for the section list, the newest first, each with its place, or every slot while none is
// filled: false while some are still to be read (some a frame, their files; `lines` stay as they were).
bool statesPreview(std::vector<PreviewLine>& lines);
// A modal popup on the game's message box (game mode) or in the middle:
// call right before its BeginPopupModal, then modalStyleEnd() after its
// EndPopup (or after the Begin when it is not open); and skin::frameWindow(true)
// right after the Begin, so it opens as the game's message box does.
void nextModal();
void modalStyleEnd();
// Ask once, with the given action and Cancel, as for Restart game and Quit.
bool askBox(const char* id, bool* ask, const char* question, const char* choice, bool pad);
// One-time prompt on the first real mouse click/wheel while menu_mouse is unset:
// returns 1 on "Use the mouse", 0 on "Keep it off", -1 on cancel (Esc/B), -2 while idle/open.
int drawMouseAskPopup(bool& ask, bool& open, bool pad, bool opensAnimation);
// Equal-width buttons for a dialogue/modal: side by side at the widest button's width when they
// all fit in the modal's width, else stacked one under another at the modal's width. Returns the
// clicked button's index, or -1.
struct DialogButton {
    const char* label;
    bool disabled = false;
    bool defaultFocus = false;
};
inline int dialogButtons(std::initializer_list<DialogButton> buttons) {
    const float avail = ImGui::GetIO().DisplaySize.x > 0.0f ? ImGui::GetContentRegionAvail().x : 0.0f;
    if (avail <= 0.0f) {
        int clicked = -1, i = 0;
        for (const DialogButton& b : buttons) {
            if (i > 0) ImGui::SameLine();
            if (b.disabled) ImGui::BeginDisabled(true);
            if (ImGui::Button(b.label)) clicked = i;
            if (b.defaultFocus) ImGui::SetItemDefaultFocus();
            if (b.disabled) ImGui::EndDisabled();
            ++i;
        }
        return clicked;
    }
    const ImGuiStyle& style = ImGui::GetStyle();
    const float gap = style.ItemSpacing.x;
    const int n = (int)buttons.size();
    float maxW = 0.0f;
    for (const DialogButton& b : buttons) {
        const char* end = ImGui::FindRenderedTextEnd(b.label);
        maxW = std::max(maxW, std::ceil(ImGui::CalcTextSize(b.label, end).x) + style.FramePadding.x * 2.0f);
    }
    const bool fit = n <= 1 || (maxW * (float)n + gap * (float)(n - 1) <= avail);
    const float w = fit ? std::min(maxW, avail) : avail;
    int clicked = -1, i = 0;
    for (const DialogButton& b : buttons) {
        if (i > 0 && fit) ImGui::SameLine(0.0f, gap);
        if (b.disabled) ImGui::BeginDisabled(true);
        if (ImGui::Button(b.label, ImVec2(w, 0.0f))) clicked = i;
        if (b.defaultFocus) ImGui::SetItemDefaultFocus();
        if (b.disabled) ImGui::EndDisabled();
        ++i;
    }
    return clicked;
}
// A table row's least height: a line of the game's lists (13 of text, 16 apart).
constexpr float ROW = 16;

} // namespace menu

#endif
