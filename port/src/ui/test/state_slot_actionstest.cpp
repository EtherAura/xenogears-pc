#include "ui/state_slot_actions.h"

#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

using menu::NewStateSave;
using menu::StateDeletePrompt;
using menu::StateSlotAction;
using menu::StateSlotActions;
using menu::StateSlotAvailability;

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

static void checkNewSave(bool slot8Filled, int expectedSlot, const char* step) {
    Fixture fixture;
    constexpr int slotCount = 10;
    struct {
        bool filled;
        int savedAt;
    } slots[slotCount + 1]{};
    for (int slot = 1; slot <= slotCount; ++slot) {
        slots[slot] = {true, 100 + slot};
    }
    slots[4].savedAt = 10;
    if (!slot8Filled) slots[8] = {false, 0};

    const NewStateSave newSave(slotCount, [&](int slot) { return slots[slot].filled; },
                              [&](int slot) { return slots[slot].savedAt; });
    expect(newSave.destination() == expectedSlot, step);
    newSave.activate([&](int slot) { fixture.selected = slot; }, [&](int slot) {
        expect(fixture.selected == slot, "New save should select the destination before requesting Save");
        fixture.requests.emplace_back(StateSlotAction::Save, slot);
    });
    expect(fixture.requests.size() == 1 &&
               fixture.requests.front() == std::make_pair(StateSlotAction::Save, expectedSlot),
           step);
}

int main() {
    checkAvailability();
    checkDispatch(StateSlotAction::Load, "Load should request slot 7 exactly once");
    checkDispatch(StateSlotAction::Save, "Save should request slot 7 exactly once");
    checkDispatch(StateSlotAction::Delete, "confirming Delete should request slot 7 exactly once");
    checkDecline();
    checkNewSave(false, 8, "New save should request the empty slot 8 exactly once");
    checkNewSave(true, 4, "New save should request the oldest slot 4 exactly once");
    std::puts("ui_state_slot_actionstest: ok");
}
