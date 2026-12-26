#include "system/statefile.h"
#include "ui/state_slot_actions.h"

#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

using menu::NewStateSave;
using menu::StateDeletePrompt;
using menu::StateSlotAction;
using menu::StateSlotActions;
using menu::StateSlotAvailability;
using menu::StateSlotPreview;
using menu::UndoLastStateLoad;
using menu::UndoLastStateSave;

constexpr int slotCount = STATE_SLOTS;

static void expect(bool condition, const char* step) {
    if (!condition) {
        std::fprintf(stderr, "ui_state_slot_actionstest: %s\n", step);
        std::exit(1);
    }
}

struct Fixture {
    int selected = 2;
    StateSlotActions frame{selected};
    int selectCalls = 0;
    int cursor = 0;
    StateDeletePrompt prompt = StateDeletePrompt::None;
    int askedSlot = 0;
    StateSlotAvailability slots[slotCount + 1]{};
    std::vector<std::pair<StateSlotAction, int>> requests;
    int refreshes = 0;
    std::vector<int> deleteAnnouncements;
    int originalSlot = 4;
    bool keptKnown = true;
    StateSlotAvailability kept{true, false};
    int undoRequests = 0;

    void choose(int slot) {
        frame.select(slot, [&](int id) {
            ++selectCalls;
            selected = id;
        });
    }

    void previewGrid(int focused, bool navVisible, int hovered, bool mouseMoved) {
        StateSlotPreview preview(cursor);
        for (int slot = 1; slot <= slotCount; ++slot) {
            const bool nav = preview.recordCell(slot, slot == focused, navVisible, slot == hovered, mouseMoved);
            expect(nav == (slot == focused && navVisible), "only visible focus should draw the navigation pointer");
        }
        cursor = preview.nextCursor();
    }

    StateSlotAvailability availability() const {
        return frame.availability([&](int slot) { return slots[slot]; });
    }

    bool activate(StateSlotAction action) {
        return frame.activate(action, availability(), prompt, askedSlot,
                              [&](int slot) { requests.emplace_back(StateSlotAction::Load, slot); },
                              [&](int slot) { requests.emplace_back(StateSlotAction::Save, slot); });
    }

    std::string question() const {
        return menu::deleteQuestion(prompt, askedSlot, [](const char* english) { return english; });
    }

    void answerDelete(bool yes, int removeResult = 1) {
        frame.resolveDelete(yes, prompt, askedSlot, [&](int slot) {
            menu::deleteConfirmedSlot(
                slot,
                [&](int id) {
                    requests.emplace_back(StateSlotAction::Delete, id);
                    return removeResult;
                },
                [&] { ++refreshes; }, [&](int id) { deleteAnnouncements.push_back(id); });
        });
    }

    UndoLastStateSave undoLastSave() const {
        return UndoLastStateSave(originalSlot, keptKnown, kept.exists);
    }

    int activateUndoLastSave() {
        return undoLastSave().activate([&]() {
            ++undoRequests;
            return 4;
        });
    }

    bool undoLoadKnown = true;
    StateSlotAvailability undoLoad{true, true};
    int undoLoadRequests = 0;

    UndoLastStateLoad undoLastLoad() const {
        return UndoLastStateLoad(undoLoadKnown, undoLoad.exists, undoLoad.usable);
    }

    bool activateUndoLastLoad() {
        return undoLastLoad().activate([&]() { ++undoLoadRequests; });
    }
};

static void checkPreviewCursor() {
    Fixture fixture;
    fixture.previewGrid(3, true, 8, true);
    expect(fixture.cursor == 8, "moving hover should beat earlier navigation");
    fixture.previewGrid(8, true, 3, true);
    expect(fixture.cursor == 3, "moving hover should beat later navigation");
    fixture.previewGrid(7, true, 9, false);
    expect(fixture.cursor == 7, "stationary hover should yield to visible navigation");
    fixture.previewGrid(4, false, 4, false);
    expect(fixture.cursor == 7, "stationary hover with hidden navigation should keep the cursor");
    fixture.previewGrid(0, false, 0, false);
    expect(fixture.cursor == 7, "a frame without input should keep the cursor");
    fixture.previewGrid(5, true, 5, true);
    expect(fixture.cursor == 5, "moving over the focused cell should preview it and keep its pointer");
    expect(fixture.frame.selected() == 2 && fixture.selected == 2 && fixture.selectCalls == 0,
           "previewing slots should leave the F7/F8 selection alone without calling selectSlot");
    fixture.choose(5);
    expect(fixture.frame.selected() == 5 && fixture.selectCalls == 1,
           "choosing the previewed slot should select it once");
}

static void checkPreviewRows() {
    constexpr int columns = 5;
    StateSlotPreview endOfRow(5);
    endOfRow.recordCell(3, false, false, true, true);
    expect(endOfRow.shownInRow(0, columns) == 5 && endOfRow.shownInRow(1, columns) == 6,
           "both rows should use the previous cursor while collecting this frame's input");
    expect(endOfRow.shownInRow(1, 3) == 5, "the supplied column count should determine which row contains slot 5");
    const StateSlotPreview startOfRow(6);
    expect(startOfRow.shownInRow(0, columns) == 1 && startOfRow.shownInRow(1, columns) == 6,
           "slot 6 should belong to the second row");
    const StateSlotPreview initial(0);
    expect(initial.shownInRow(0, columns) == 1 && initial.shownInRow(1, columns) == 6,
           "without a cursor each row should describe its first slot");
}

static void checkAvailability() {
    Fixture fixture;
    const auto empty = fixture.availability();
    expect(!empty.allows(StateSlotAction::Load) && empty.allows(StateSlotAction::Save) &&
               !empty.allows(StateSlotAction::Delete),
           "an empty slot should expose Save only");
    expect(!fixture.activate(StateSlotAction::Load), "Load should be rejected for an empty slot");
    expect(!fixture.activate(StateSlotAction::Delete), "Delete should be rejected for an empty slot");
    expect(fixture.prompt == StateDeletePrompt::None, "disabled Delete should not open a prompt");

    fixture.slots[7] = {true, true};
    fixture.choose(7);
    const auto usable = fixture.availability();
    expect(usable.allows(StateSlotAction::Load) && usable.allows(StateSlotAction::Save) &&
               usable.allows(StateSlotAction::Delete),
           "an occupied usable slot should expose Load, Save and Delete");

    fixture.slots[7] = {true, false};
    const auto unusable = fixture.availability();
    expect(!unusable.allows(StateSlotAction::Load) && unusable.allows(StateSlotAction::Save) &&
               unusable.allows(StateSlotAction::Delete),
           "an occupied unusable slot should expose Save and Delete only");
    expect(!fixture.activate(StateSlotAction::Load), "Load should be rejected for an unusable slot");
    expect(fixture.requests.empty(), "disabled actions should make zero requests");
}

static void checkDispatch(StateSlotAction action, const char* step) {
    Fixture fixture;
    fixture.slots[7] = {true, true};
    fixture.choose(7);
    expect(fixture.selected == 7 && fixture.frame.selected() == 7, "choosing slot 7 should update both selections");
    expect(fixture.activate(action), "the chosen action should be available");
    if (action == StateSlotAction::Delete) {
        expect(fixture.prompt == StateDeletePrompt::Slot && fixture.requests.empty(),
               "Delete should wait for confirmation");
        fixture.frame = StateSlotActions(fixture.selected);
        fixture.answerDelete(true);
    }
    expect(fixture.prompt == StateDeletePrompt::None, "no confirmation should remain");
    expect(fixture.requests.size() == 1 && fixture.requests.front() == std::make_pair(action, 7), step);
}

static void checkManualSave(int chosen, StateSlotAvailability availability, const char* step) {
    Fixture fixture;
    for (int slot = 1; slot <= slotCount; ++slot) {
        fixture.slots[slot] = {true, true};
    }
    fixture.slots[3] = {false, false}; // New save would pick this first empty slot.
    fixture.slots[chosen] = availability;
    fixture.choose(chosen);
    expect(fixture.activate(StateSlotAction::Save), "manual Save should be available for the chosen slot");
    expect(fixture.requests.size() == 1 && fixture.requests.front() == std::make_pair(StateSlotAction::Save, chosen),
           step);
    expect(fixture.selected == chosen && fixture.frame.selected() == chosen,
           "manual Save should keep the chosen slot selected");
    expect(fixture.prompt == StateDeletePrompt::None, "manual Save should open no prompt");
}

static void checkDeleteResult(int removeResult) {
    Fixture fixture;
    fixture.slots[5] = {true, true};
    fixture.choose(5);
    expect(fixture.activate(StateSlotAction::Delete), "Delete should be available for slot 5");
    fixture.answerDelete(true, removeResult);
    expect(fixture.prompt == StateDeletePrompt::None, "confirming Delete should clear the prompt");
    expect(fixture.requests.size() == 1 && fixture.requests.front() == std::make_pair(StateSlotAction::Delete, 5),
           "confirming Delete should attempt removal of slot 5 exactly once");
    expect(fixture.refreshes == 1, "confirming Delete should refresh once even if removal fails");
    if (removeResult) {
        expect(fixture.deleteAnnouncements == std::vector<int>{5}, "successful Delete should announce slot 5 once");
    } else {
        expect(fixture.deleteAnnouncements.empty(), "failed Delete should not announce deletion");
    }
}

static void checkDecline() {
    Fixture fixture;
    fixture.slots[7] = {true, false};
    fixture.choose(7);
    expect(fixture.activate(StateSlotAction::Delete) && fixture.prompt == StateDeletePrompt::Slot,
           "an unusable state should still offer Delete confirmation");
    fixture.frame = StateSlotActions(fixture.selected);
    fixture.answerDelete(false);
    expect(fixture.requests.empty() && fixture.prompt == StateDeletePrompt::None,
           "declining Delete should clear the pending confirmation without a request");
    expect(fixture.refreshes == 0 && fixture.deleteAnnouncements.empty(),
           "declining Delete should neither refresh nor announce deletion");

    fixture.choose(2);
    fixture.frame = StateSlotActions(fixture.selected);
    fixture.answerDelete(true);
    expect(fixture.requests.empty() && fixture.prompt == StateDeletePrompt::None,
           "a later selection and frame should not repeat the declined Delete");
}

// F9 works while the question is open: the slot asked about stays the one
// Delete was chosen for, whatever is selected by the time of the answer.
static void checkDeleteKeepsAskedSlot() {
    Fixture fixture;
    fixture.slots[5] = {true, true};
    fixture.slots[6] = {true, true};
    fixture.choose(5);
    expect(fixture.activate(StateSlotAction::Delete), "Delete should be available for slot 5");
    fixture.selected = 6;
    fixture.frame = StateSlotActions(fixture.selected);
    fixture.answerDelete(true);
    expect(fixture.requests.size() == 1 && fixture.requests.front() == std::make_pair(StateSlotAction::Delete, 5),
           "Yes should delete slot 5, which was asked about, after the selection moved to slot 6");
    expect(fixture.prompt == StateDeletePrompt::None, "Yes should clear the prompt after the selection moved");
}

static void checkDeclineAfterSelectionMoved() {
    Fixture fixture;
    fixture.slots[5] = {true, true};
    fixture.slots[6] = {true, true};
    fixture.choose(5);
    expect(fixture.activate(StateSlotAction::Delete), "Delete should be available for slot 5");
    fixture.selected = 6;
    fixture.frame = StateSlotActions(fixture.selected);
    fixture.answerDelete(false);
    expect(fixture.requests.empty() && fixture.prompt == StateDeletePrompt::None,
           "No should clear the prompt without a request after the selection moved");

    expect(fixture.activate(StateSlotAction::Delete) && fixture.prompt == StateDeletePrompt::Slot,
           "Delete should be available for slot 6 after slot 5 was declined");
    expect(fixture.question() == "Delete the state in slot 6?", "the later question should be about slot 6");
    fixture.answerDelete(true);
    expect(fixture.requests.size() == 1 && fixture.requests.front() == std::make_pair(StateSlotAction::Delete, 6),
           "the later Yes should delete slot 6 only");
}

static void checkQuestionNamesAskedSlot() {
    Fixture fixture;
    fixture.slots[5] = {true, true};
    fixture.choose(5);
    expect(fixture.activate(StateSlotAction::Delete), "Delete should be available for slot 5");
    expect(fixture.question() == "Delete the state in slot 5?", "the question should name slot 5");
    fixture.selected = 6;
    fixture.frame = StateSlotActions(fixture.selected);
    expect(fixture.question() == "Delete the state in slot 5?",
           "the question should still name slot 5 after the selection moved to slot 6");
}

// Translations run longer than the English, in letters of two bytes and more.
static void checkQuestionIsWhole() {
    std::string letters;
    for (int i = 0; i < 200; ++i) {
        letters += "\xD0\x96";
    }
    const std::string others = menu::deleteQuestion(StateDeletePrompt::OtherVersions, 0,
                                                    [&](const char*) { return letters.c_str(); });
    expect(others.size() == 400 && others == letters, "the other versions' question should keep all 400 bytes");

    const std::string format = letters + " %d?";
    const std::string slot = menu::deleteQuestion(StateDeletePrompt::Slot, 10,
                                                  [&](const char*) { return format.c_str(); });
    expect(slot == letters + " 10?", "the slot's question should keep its whole translation around the number");

    const std::string percent = menu::deleteQuestion(StateDeletePrompt::OtherVersions, 0,
                                                     [](const char*) { return "100%% %d"; });
    expect(percent == "100%% %d", "the other versions' question should not be read as a format");
}

static void checkNewSave(bool slot8Filled, int expectedSlot, const char* step, int slot8SavedAt = 108,
                         std::initializer_list<int> emptySlots = {}, int startSelected = 2) {
    Fixture fixture;
    expect(fixture.selected == 2 && fixture.requests.empty(), "New save should start at slot 2 without requests");
    fixture.selected = startSelected;
    struct {
        bool filled;
        int savedAt;
    } slots[slotCount + 1]{};
    for (int slot = 1; slot <= slotCount; ++slot) {
        slots[slot] = {true, 100 + slot};
    }
    slots[4].savedAt = 10;
    slots[8] = {slot8Filled, slot8SavedAt};
    for (int slot : emptySlots) {
        slots[slot].filled = false;
    }

    const NewStateSave newSave(slotCount, [&](int slot) { return slots[slot].filled; },
                              [&](int slot) { return slots[slot].savedAt; });
    expect(newSave.destination() == expectedSlot, step);
    std::vector<std::pair<char, int>> calls;
    newSave.activate(
        [&](int slot) {
            calls.emplace_back('L', slot);
            fixture.selected = slot;
        },
        [&](int slot) {
            calls.emplace_back('S', slot);
            expect(fixture.selected == slot, "New save should select the destination before requesting Save");
            expect(fixture.selected == expectedSlot, step);
            fixture.requests.emplace_back(StateSlotAction::Save, slot);
        });
    expect(calls.size() == 2 && calls[0] == std::make_pair('L', expectedSlot) &&
               calls[1] == std::make_pair('S', expectedSlot),
           "New save should select its destination once, then save it once");
    expect(fixture.selected == expectedSlot, "New save should leave its destination selected");
    expect(fixture.requests.size() == 1 &&
               fixture.requests.front() == std::make_pair(StateSlotAction::Save, expectedSlot),
           step);
}

static void checkUndoLastSave() {
    Fixture fixture;
    expect(fixture.undoLastSave().available(), "a known existing kept state should offer Undo even if unusable");
    fixture.slots[7] = {true, true};
    fixture.choose(7);
    expect(fixture.undoLastSave().available(), "changing the selection should leave Undo available");
    expect(fixture.activateUndoLastSave() == 4, "Undo should forward the callback result");
    expect(fixture.undoRequests == 1, "Undo should invoke the callback exactly once");
    expect(fixture.selected == 7 && fixture.frame.selected() == 7, "Undo should leave slot 7 selected");
    expect(fixture.requests.empty(), "Undo should make zero ordinary slot requests");
}

static void checkDisabledUndoLastSave(int originalSlot, bool known, bool exists, const char* step) {
    Fixture fixture;
    fixture.originalSlot = originalSlot;
    fixture.keptKnown = known;
    fixture.kept.exists = exists;
    expect(!fixture.undoLastSave().available(), step);
    fixture.activateUndoLastSave();
    expect(fixture.undoRequests == 0 && fixture.requests.empty(), "disabled Undo should make zero requests");
}

// Every combination of known, exists and usable: only all three offer Undo
// the last load (a known, existing but unusable state stays disabled, unlike
// Last save).
static void checkUndoLastLoad() {
    for (int bits = 0; bits < 8; ++bits) {
        const bool known = (bits & 1) != 0;
        const bool exists = (bits & 2) != 0;
        const bool usable = (bits & 4) != 0;
        const bool enabled = known && exists && usable;
        Fixture fixture;
        fixture.undoLoadKnown = known;
        fixture.undoLoad = {exists, usable};
        fixture.slots[7] = {true, true};
        fixture.choose(7);
        expect(fixture.undoLastLoad().available() == enabled,
               enabled ? "a known existing usable state should offer Undo the last load"
                       : "Undo the last load should require known, existing and usable");
        expect(fixture.activateUndoLastLoad() == enabled,
               enabled ? "enabled Undo the last load should report its request"
                       : "disabled Undo the last load should report no request");
        expect(fixture.undoLoadRequests == (enabled ? 1 : 0),
               enabled ? "Undo the last load should request the undo load exactly once"
                       : "disabled Undo the last load should make zero requests");
        expect(fixture.requests.empty(), "Undo the last load should make zero ordinary Load/Save/Delete requests");
        expect(fixture.prompt == StateDeletePrompt::None, "Undo the last load should open no prompt");
        expect(fixture.selected == 7 && fixture.frame.selected() == 7, "Undo the last load should leave slot 7 selected");
    }
    Fixture fixture;
    fixture.undoLoad = {true, false};
    expect(!fixture.undoLastLoad().available(), "a known existing unusable state should not offer Undo the last load");
    expect(fixture.undoLastSave().available(), "the same unusable kept state should still offer Undo the last save");
}

int main() {
    checkPreviewCursor();
    checkPreviewRows();
    checkAvailability();
    checkDispatch(StateSlotAction::Load, "Load should request slot 7 exactly once");
    checkDispatch(StateSlotAction::Save, "Save should request slot 7 exactly once");
    checkDispatch(StateSlotAction::Delete, "confirming Delete should request slot 7 exactly once");
    checkManualSave(slotCount, {false, false}, "manual Save should request the last empty slot exactly once");
    checkManualSave(1, {true, false}, "manual Save should request occupied unusable slot 1 exactly once");
    checkDeleteResult(1);
    checkDeleteResult(0);
    checkDecline();
    checkDeleteKeepsAskedSlot();
    checkDeclineAfterSelectionMoved();
    checkQuestionNamesAskedSlot();
    checkQuestionIsWhole();
    checkNewSave(false, 8, "New save should request the empty slot 8 exactly once");
    checkNewSave(true, 4, "New save should request the oldest slot 4 exactly once");
    checkNewSave(true, slotCount, "New save should use the final free slot before replacing a state", 108, {slotCount});
    checkNewSave(true, 4, "New save should request the lower-numbered tied slot 4 exactly once", 10);
    // Slots 3 and 9 empty, slot 4 the oldest, slot 9 selected: the first empty
    // slot wins over the last empty one, the selected one and the oldest one.
    checkNewSave(true, 3, "New save should request the first empty slot 3, not 9 or 4, exactly once", 108, {3, 9}, 9);
    checkUndoLastSave();
    checkDisabledUndoLastSave(0, true, true, "Undo should require an original slot");
    checkDisabledUndoLastSave(4, false, true, "Undo should require known metadata");
    checkDisabledUndoLastSave(4, true, false, "Undo should require an existing kept state");
    checkUndoLastLoad();
    std::puts("ui_state_slot_actionstest: ok");
}
