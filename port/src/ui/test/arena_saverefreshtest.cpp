#include "ui/arena_saves.h"
#include "ui/l10n.h"
#include "ui/menu.h"
#include "ui/options.h"
#include "ui/sfx.h"
#include "ui/skin.h"
#include "ui/test/arena_noheroes.h"

#include "imgui.h"

extern "C" {
#include "card/card.h"
#include "card/saves.h"
}

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

constexpr int none = XG_PARTY_NONE;
constexpr int first = 0, second = 1;
constexpr int blockNumber = 3;
uint8_t blocks[2][CARD_BLOCK] = {{0x11}, {0x22}};
int leaders[] = {0, 1};
int listing[] = {first, second};
int listed = 2;
int scans;

// Script the skin controls as in arena_partyoutputtest. The refresh button
// belongs to ImGui directly and receives mouse events.
int chooseSave = -1;
int toggleMember = -1;
int comboIndex;
int memberIndex;
ImVec2 refreshButton;

void expect(bool condition, const char* step) {
    if (!condition) {
        std::fprintf(stderr, "ui_arena_saverefreshtest: %s\n", step);
        std::exit(1);
    }
}

void beginFrame() {
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(20, 20));
    ImGui::SetNextWindowSize(ImVec2(800, 600));
    ImGui::Begin("Arena");
}

void endFrame() {
    ImGui::End();
    ImGui::EndFrame();
}

void skipPickerFrame() {
    beginFrame();
    endFrame();
}

bool drawParty(XgPartyRecord& party) {
    memberIndex = 0;
    const bool ok = menu::arenaSavesPanel(1, &party, false);
    const ImVec2 start = ImGui::GetItemRectMin();
    const ImVec2 size = ImGui::GetItemRectSize();
    refreshButton = ImVec2(start.x + size.x / 2, start.y + size.y / 2);
    expect(chooseSave < 0 && toggleMember < 0, "the party panel consumes the scripted action");
    return ok;
}

void expectParty(int card, int leader, int follower, const char* step) {
    XgPartyRecord party{};
    expect(drawParty(party) &&
               party.m0_format == blocks[card][0] &&
               party.m4_members[0] == leader && party.m4_members[1] == follower &&
               party.m4_members[2] == none,
           step);
}

void expectNoParty(const char* step) {
    XgPartyRecord party{};
    expect(!drawParty(party) && memberIndex == 0, step);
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
    expect(max >= listed && region == cardGameRegion(), "the picker requests this region's saves");
    ++scans;
    for (int i = 0; i < listed; ++i) {
        auto& save = out[i];
        save = {};
        save.card = listing[i];
        save.block = blockNumber;
        save.region = region;
        save.number = 1;
        save.disc = 1;
        save.joined = 0x7;
        save.party[0] = leaders[save.card];
        save.party[1] = save.party[2] = none;
    }
    return listed;
}

const uint8_t* cardGameSaveBlock(const CardGameSave* save) {
    expect((save->card == first || save->card == second) && save->block == blockNumber,
           "the picker reads a listed card and block");
    return blocks[save->card];
}

int xgPartyGameCodes(uint8_t*) { return 0; }

int xgPartyPack(XgPartyRecord* out, const uint8_t* block, const int* members, const uint8_t*, XgPartyWhy*) {
    out->m0_format = block[0];
    for (int i = 0; i < XG_PARTY_MEMBERS; ++i) out->m4_members[i] = members[i];
    return XG_PARTY_OK;
}

extern "C" void pcArenaLog(const char*, ...) {}

const char* l10nText(const char* english) { return english; }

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

bool beginCombo(const char* id, const char*, ImGuiComboFlags, float) {
    // In a party's list the ready-made heroes come before the saves.
    comboIndex = std::strcmp(id, "##arenasavelist") == 0 ? -1 : 0;
    return chooseSave >= 0;
}

bool comboItem(const char* label, bool) {
    ImGui::Selectable(label);
    if (comboIndex++ != chooseSave) return false;
    chooseSave = -1;
    return true;
}

void endCombo() {}

bool checkbox(const char* label, bool* on) {
    ImGui::Checkbox(label, on);
    if (memberIndex++ != toggleMember) return false;
    toggleMember = -1;
    *on = !*on;
    return true;
}
} // namespace skin

int main() {
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(1024, 768);
    expect(io.Fonts->Build(), "the headless font atlas builds");

    beginFrame();
    expectNoParty("first show has no party selection");
    expect(scans == 1, "first party show scans the cards once");
    endFrame();

    beginFrame();
    chooseSave = 0;
    toggleMember = 2;
    expectParty(first, 0, 2, "the first save has a custom follower");
    expect(scans == 1, "a contiguous party frame does not scan");
    endFrame();

    listing[0] = second;
    listing[1] = first;
    beginFrame();
    expectParty(first, 0, 2, "contiguous frames keep the cached listing and custom party");
    expect(scans == 1, "changing the card listing does not trigger a scan by itself");
    endFrame();

    io.AddMousePosEvent(refreshButton.x, refreshButton.y);
    io.AddMouseButtonEvent(0, true);
    beginFrame();
    expectParty(first, 0, 2, "the custom party survives pressing the refresh button");
    expect(scans == 1, "pressing the button does not scan before release");
    endFrame();

    io.AddMouseButtonEvent(0, false);
    beginFrame();
    expectParty(first, 0, 2, "the refresh frame still returns the party drawn before the click");
    expect(scans == 2, "the explicit refresh scans exactly once");
    endFrame();

    beginFrame();
    expectParty(first, 0, 2, "after reordering, the unchanged save retains its custom party at index 1");
    expect(scans == 2, "the frame after explicit refresh does not scan again");
    endFrame();

    // Replace the selected save in place, with a difference at the end of the block.
    blocks[first][CARD_BLOCK - 1] = 0x33;
    leaders[first] = 1;
    skipPickerFrame();
    beginFrame();
    expectNoParty("reopening clears the party when the same card and block have different bytes");
    expect(scans == 3, "reopening the party panel after a skipped frame scans once");
    endFrame();

    beginFrame();
    expectNoParty("the replacement remains unselected on the next frame");
    expect(scans == 3, "the frame after reopening does not scan again");
    endFrame();

    beginFrame();
    chooseSave = 1;
    expectParty(first, 1, none, "picking the replacement starts with its own default party");
    endFrame();

    listed = 1;
    skipPickerFrame();
    beginFrame();
    expectNoParty("reopening clears the party when the selected save disappears");
    expect(scans == 4, "reopening after removal scans once");
    endFrame();

    beginFrame();
    chooseSave = 0;
    expectParty(second, 1, none, "picking the remaining save starts with its own default party");
    expect(scans == 4, "contiguous party picks use the cached listing");
    endFrame();

    beginFrame();
    expect(menu::gauntletPartyPicker().save == nullptr, "gauntlet first show starts unselected");
    expect(scans == 5, "gauntlet first show scans once");
    endFrame();

    beginFrame();
    chooseSave = 0;
    const uint8_t* block = menu::gauntletPartyPicker().save;
    expect(chooseSave < 0 && block != nullptr && std::memcmp(block, blocks[second], CARD_BLOCK) == 0,
           "gauntlet returns the selected save's copied bytes");
    expect(scans == 5, "a contiguous gauntlet frame does not scan");
    endFrame();

    blocks[second][CARD_BLOCK - 1] = 0x44;
    skipPickerFrame();
    beginFrame();
    expect(menu::gauntletPartyPicker().save == nullptr, "reopening gauntlet clears an in-place replacement");
    expect(scans == 6, "reopening gauntlet scans once");
    endFrame();

    ImGui::DestroyContext();
    std::puts("ui_arena_saverefreshtest: ok");
}
