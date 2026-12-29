#include "ui/arena_saves.h"
#include "ui/l10n.h"
#include "ui/menu.h"
#include "ui/options.h"
#include "ui/sfx.h"
#include "ui/skin.h"
#include "ui/test/arena_noheroes.h"

#include "imgui_internal.h"

extern "C" {
#include "card/card.h"
#include "card/saves.h"
}

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

constexpr uint8_t FirstSave = 0x11;
constexpr uint8_t SecondSave = 0x22;
constexpr uint8_t RefusedSave = 0x33;
constexpr uint8_t RefusalPattern = 0xee;
constexpr uint8_t CodePattern = 0x44;
constexpr uint8_t blocks[][CARD_BLOCK] = {{FirstSave}, {SecondSave}, {RefusedSave}};
constexpr int SaveCount = sizeof blocks / sizeof blocks[0];

// Negative indices leave the corresponding control alone for this draw.
struct Action {
    int save = -1;
    int member = -1;
};
Action action;
int comboIndex;
int memberIndex;
int cardReads;
int packCalls;
int refusedPacks;

void expect(bool condition, const char* step) {
    if (!condition) {
        std::fprintf(stderr, "ui_arena_partyoutputtest: %s\n", step);
        std::exit(1);
    }
}

void beginFrame() {
    ImGui::NewFrame();
    ImGui::Begin("Versus");
}

void endFrame() {
    ImGui::End();
    ImGui::EndFrame();
}

bool draw(int player, XgPartyRecord& out, Action next = {}) {
    action = next;
    memberIndex = 0;
    const bool ok = menu::arenaSavesPanel(player, &out, false);
    expect(action.save < 0 && action.member < 0, "the panel consumed the scripted action");
    return ok;
}

void expectParty(int player, Action next, uint8_t save, int leader, int second, const char* step) {
    // A fresh output on every successful draw also checks the cached-record path.
    XgPartyRecord actual{};
    XgPartyRecord expected;
    std::memset(&expected, save, sizeof expected);
    expected.m4_members[0] = leader;
    expected.m4_members[1] = second;
    expected.m4_members[2] = XG_PARTY_NONE;
    expect(draw(player, actual, next) && std::memcmp(&actual, &expected, sizeof actual) == 0, step);
}

} // namespace

void cardImagesInit() {}

int cardGameRegion() {
#ifdef VERSION_JP
    return 'J';
#else
    return 'U';
#endif
}

int cardGameSaves(CardGameSave* out, int max, int region) {
    expect(max >= SaveCount && region == cardGameRegion(), "the browser requests this region's saves");
    ++cardReads;
    for (int i = 0; i < SaveCount; ++i) {
        CardGameSave& save = out[i];
        save = {};
        save.card = i == 0 ? 0 : 1;
        save.block = i + 1;
        save.region = region;
        save.number = i + 1;
        save.disc = 1;
        save.joined = 0x7;
        save.party[0] = i;
        save.party[1] = save.party[2] = XG_PARTY_NONE;
    }
    return SaveCount;
}

const uint8_t* cardGameSaveBlock(const CardGameSave* save) {
    expect(save->block >= 1 && save->block <= SaveCount, "the browser reads a listed save block");
    return blocks[save->block - 1];
}

int xgPartyGameCodes(uint8_t* codes) {
    std::memset(codes, CodePattern, XG_PARTY_CODE_TABLE);
    return 1;
}

int xgPartyPack(XgPartyRecord* out, const uint8_t* block, const int* members, const uint8_t* codes, XgPartyWhy* why) {
    ++packCalls;
    expect(codes != nullptr && codes[0] == CodePattern, "the browser passes the loaded codes to the packer");
    if (block[0] == RefusedSave) {
        ++refusedPacks;
        std::memset(out, RefusalPattern, sizeof *out);
        *why = {XG_PARTY_BAD_SAVE, -1, "synthetic refusal"};
        return why->reason;
    }
    std::memset(out, block[0], sizeof *out);
    for (int i = 0; i < XG_PARTY_MEMBERS; ++i) out->m4_members[i] = members[i];
    return XG_PARTY_OK;
}

extern "C" void pcArenaLog(const char*, ...) {}

const char* l10nText(const char* english) {
    return english;
}

namespace menu {
void hint(const char*, ...) {}
void markBlock() {}
}

namespace menu::opt {
bool plain() { return true; }
bool row(const char*, const char*, int) { return true; }
}

namespace sfx {
void play(Sound) {}
}

namespace skin {
const ImVec4 textWarning(1, 1, 0, 1);

bool beginCombo(const char*, const char*, ImGuiComboFlags, float) {
    comboIndex = -1; // the ready-made heroes come before the saves
    return action.save >= 0;
}

bool comboItem(const char* label, bool) {
    ImGui::Selectable(label);
    if (comboIndex++ != action.save) return false;
    action.save = -1;
    return true;
}

void endCombo() {}

bool checkbox(const char* label, bool* on) {
    ImGui::Checkbox(label, on);
    if (memberIndex++ != action.member) return false;
    expect(!(ImGui::GetCurrentContext()->CurrentItemFlags & ImGuiItemFlags_Disabled),
           "the scripted member checkbox is enabled");
    action.member = -1;
    *on = !*on;
    return true;
}
} // namespace skin

int main() {
    constexpr int none = XG_PARTY_NONE;
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(1024, 768);
    expect(io.Fonts->Build(), "the headless font atlas builds");

    XgPartyRecord out, sentinel;
    std::memset(&sentinel, 0xa5, sizeof sentinel);
    out = sentinel;

    beginFrame();
    expect(!draw(1, out) && std::memcmp(&out, &sentinel, sizeof out) == 0,
           "a fresh panel leaves the caller's sentinel untouched");
    expect(packCalls == 0, "a fresh panel does not pack");
    endFrame();

    beginFrame();
    expectParty(1, {0}, FirstSave, 0, none, "player 1 gets the first save's default party");
    expectParty(2, {0}, FirstSave, 0, none, "player 2 can pick the same default party");
    expect(cardReads == 2, "each browser reads the cards on its own first draw");
    endFrame();

    beginFrame();
    expectParty(1, {-1, 2}, FirstSave, 0, 2, "player 1 appends a member");
    expectParty(2, {}, FirstSave, 0, none, "player 1's edit leaves player 2's party intact");
    endFrame();

    beginFrame();
    expectParty(1, {}, FirstSave, 0, 2, "player 1's edit survives the next frame");
    expectParty(2, {-1, 1}, FirstSave, 0, 1, "player 2 appends a different member to the same save");
    endFrame();

    beginFrame();
    expectParty(1, {}, FirstSave, 0, 2, "player 2's edit leaves player 1's party intact");
    expectParty(2, {1}, SecondSave, 1, none, "player 2 changes saves and gets its default party");
    endFrame();

    beginFrame();
    expectParty(1, {}, FirstSave, 0, 2, "player 2's save change leaves player 1's party intact");
    expect(draw(2, out, {-1, 0}) && out.m0_format == SecondSave &&
               out.m4_members[0] == 1 && out.m4_members[1] == 0,
           "player 2 can edit its new party on the next frame");
    expect(cardReads == 2, "consecutive draws do not rescan either browser");
    endFrame();
    const XgPartyRecord prior = out;

    beginFrame();
    expectParty(1, {1}, SecondSave, 1, none, "player 1 can change to player 2's save");
    expectParty(2, {}, SecondSave, 1, 0, "player 1's save change leaves player 2's edited party intact");
    endFrame();

    beginFrame();
    expectParty(1, {-1, 2}, SecondSave, 1, 2, "player 1 edits the second save's party");
    expect(!draw(2, out, {2}) && std::memcmp(&out, &prior, sizeof out) == 0,
           "switching to a refused save preserves all bytes of player 2's previous record");
    expect(refusedPacks == 1, "the pack double overwrote its record and returned a refusal");
    endFrame();

    // Reopening after a hidden frame rescans both browsers and repacks their own choices.
    beginFrame();
    endFrame();

    beginFrame();
    expectParty(1, {}, SecondSave, 1, 2, "player 2's refused save leaves player 1's party intact on reopening");
    expect(!draw(2, out) && std::memcmp(&out, &prior, sizeof out) == 0,
           "player 2's refused selection survives reopening and still preserves the prior record");
    expect(cardReads == 4 && refusedPacks == 2, "reopening rescans both browsers and retries the refused pack");
    endFrame();

    ImGui::DestroyContext();
    std::puts("ui_arena_partyoutputtest: ok");
}
