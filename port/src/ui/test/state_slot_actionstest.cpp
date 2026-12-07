#include "ui/state_slot_actions.h"

#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <utility>
#include <vector>

using menu::NewStateSave;
using menu::StateDeletePrompt;
using menu::StateSlotAction;
using menu::StateSlotActions;
using menu::StateSlotAvailability;
using menu::UndoLastStateLoad;
using menu::UndoLastStateSave;

static void expect(bool condition, const char* step) {
    if (!condition) {
        std::fprintf(stderr, "ui_state_slot_actionstest: %s\n", step);
        std::exit(1);
    }
}

struct Fixture {
    int selected = 2;
    StateSlotActions frame{selected};
    StateDeletePrompt prompt = StateDeletePrompt::None;
    StateSlotAvailability slots[8]{};
    std::vector<std::pair<StateSlotAction, int>> requests;
    int originalSlot = 4;
    bool keptKnown = true;
    StateSlotAvailability kept{true, false};
    int undoRequests = 0;

    void choose(int slot) {
        frame.select(slot, [&](int id) { selected = id; });
    }

    StateSlotAvailability availability() const {
        return frame.availability([&](int slot) { return slots[slot]; });
    }

    bool activate(StateSlotAction action) {
        return frame.activate(action, availability(), prompt,
                              [&](int slot) { requests.emplace_back(StateSlotAction::Load, slot); },
                              [&](int slot) { requests.emplace_back(StateSlotAction::Save, slot); });
    }

    void answerDelete(bool yes) {
        frame.resolveDelete(yes, prompt, [&](int slot) { requests.emplace_back(StateSlotAction::Delete, slot); });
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

    fixture.choose(2);
    fixture.frame = StateSlotActions(fixture.selected);
    fixture.answerDelete(true);
    expect(fixture.requests.empty() && fixture.prompt == StateDeletePrompt::None,
           "a later selection and frame should not repeat the declined Delete");
}

static void checkNewSave(bool slot8Filled, int expectedSlot, const char* step, int slot8SavedAt = 108,
                         std::initializer_list<int> emptySlots = {}, int startSelected = 2) {
    Fixture fixture;
    expect(fixture.selected == 2 && fixture.requests.empty(), "New save should start at slot 2 without requests");
    fixture.selected = startSelected;
    constexpr int slotCount = 10;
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
    checkAvailability();
    checkDispatch(StateSlotAction::Load, "Load should request slot 7 exactly once");
    checkDispatch(StateSlotAction::Save, "Save should request slot 7 exactly once");
    checkDispatch(StateSlotAction::Delete, "confirming Delete should request slot 7 exactly once");
    checkDecline();
    checkNewSave(false, 8, "New save should request the empty slot 8 exactly once");
    checkNewSave(true, 4, "New save should request the oldest slot 4 exactly once");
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
