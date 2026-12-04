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
