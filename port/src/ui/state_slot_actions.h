#pragma once

#ifdef PLATFORM_PC

namespace menu {

enum class StateSlotAction { Load, Save, Delete };
enum class StateDeletePrompt { None, Slot, OtherVersions };

struct StateSlotAvailability {
    bool exists;
    bool usable;

    bool allows(StateSlotAction action) const {
        switch (action) {
        case StateSlotAction::Load: return exists && usable;
        case StateSlotAction::Save: return true;
        case StateSlotAction::Delete: return exists;
        }
        return false;
    }
};

class NewStateSave {
public:
    // The first empty slot wins. With a full grid, equal timestamps keep
    // the lower-numbered slot.
    template <typename Filled, typename SavedAt>
    NewStateSave(int slotCount, Filled filled, SavedAt savedAt) : destination_(1) {
        for (int slot = 1; slot <= slotCount; ++slot) {
            if (!filled(slot)) {
                destination_ = slot;
                return;
            }
            if (savedAt(slot) < savedAt(destination_)) destination_ = slot;
        }
    }

    int destination() const { return destination_; }

    template <typename SelectSlot, typename Save>
    void activate(SelectSlot selectSlot, Save save) const {
        selectSlot(destination_);
        save(destination_);
    }

private:
    int destination_;
};

class UndoLastStateSave {
public:
    UndoLastStateSave(int originalSlot, bool known, bool exists)
        : available_(originalSlot != 0 && known && exists) {}

    bool available() const { return available_; }

    template <typename Undo>
    int activate(Undo undo) const {
        return available() ? undo() : 0;
    }

private:
    bool available_;
};

// Unlike Last save, Last load needs a state that can load: a known,
// existing but unusable kept state leaves it disabled.
class UndoLastStateLoad {
public:
    UndoLastStateLoad(bool known, bool exists, bool usable) : available_(known && exists && usable) {}

    bool available() const { return available_; }

    template <typename Load>
    bool activate(Load load) const {
        if (!available()) return false;
        load();
        return true;
    }

private:
    bool available_;
};

// The selection is read at the start of each page frame. Choosing a cell
// also updates it for the popup drawn later in that same frame.
class StateSlotActions {
public:
    explicit StateSlotActions(int selected) : selected_(selected) {}

    int selected() const { return selected_; }

    template <typename SelectSlot>
    void select(int slot, SelectSlot selectSlot) {
        selectSlot(slot);
        selected_ = slot;
    }

    template <typename SlotInfo>
    StateSlotAvailability availability(SlotInfo slotInfo) const {
        return slotInfo(selected_);
    }

    template <typename Load, typename Save>
    bool activate(StateSlotAction action, StateSlotAvailability availability, StateDeletePrompt& prompt,
                  Load load, Save save) const {
        if (!availability.allows(action)) return false;
        switch (action) {
        case StateSlotAction::Load: load(selected_); break;
        case StateSlotAction::Save: save(selected_); break;
        case StateSlotAction::Delete: prompt = StateDeletePrompt::Slot; break;
        }
        return true;
    }

    template <typename Request>
    void resolveDelete(bool yes, StateDeletePrompt& prompt, Request request) const {
        if (prompt != StateDeletePrompt::Slot) return;
        if (yes) request(selected_);
        prompt = StateDeletePrompt::None;
    }

private:
    int selected_;
};

} // namespace menu

#endif // PLATFORM_PC
