#pragma once

#ifdef PLATFORM_PC

#include <stdio.h>

#include <string>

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

template <typename Remove, typename Refresh, typename Announce>
void deleteConfirmedSlot(int slot, Remove remove, Refresh refresh, Announce announce) {
    if (remove(slot)) announce(slot);
    refresh();
}

// The delete question's text, whole however long its translation is. Only the
// slot's question is a format; `tr` is named for tools/l10n.py, which extracts
// the literals passed to it.
template <typename Translate>
std::string deleteQuestion(StateDeletePrompt prompt, int askedSlot, Translate tr) {
    if (prompt == StateDeletePrompt::OtherVersions) {
        return tr("Delete every state that only another version can load? Your other states are kept.");
    }
    const char* const format = tr("Delete the state in slot %d?");
    const int length = snprintf(nullptr, 0, format, askedSlot);
    if (length < 0) return format;
    std::string text((size_t)length + 1, '\0'); // snprintf ends it with a NUL
    snprintf(&text[0], text.size(), format, askedSlot);
    text.pop_back();
    return text;
}

// Draw each row's details from the previous frame while collecting this
// frame's cursor candidates independently of the F7/F8 selection.
class StateSlotPreview {
public:
    explicit StateSlotPreview(int cursor) : previous_(cursor) {}

    // Return whether to draw the navigation pointer, even when the mouse wins.
    bool recordCell(int slot, bool focused, bool navVisible, bool hovered, bool mouseMoved) {
        const bool nav = focused && navVisible;
        if (hovered && mouseMoved) mouse_ = slot;
        else if (nav) nav_ = slot;
        return nav;
    }

    int nextCursor() const {
        if (mouse_ != 0) return mouse_;
        if (nav_ != 0) return nav_;
        return previous_;
    }

    int shownInRow(int row, int columns) const {
        return previous_ >= 1 && (previous_ - 1) / columns == row ? previous_ : row * columns + 1;
    }

private:
    int previous_;
    int mouse_ = 0;
    int nav_ = 0;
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

    // Delete only asks: the caller keeps the prompt and the slot it is about
    // until the answer, as F9 can move the selection meanwhile.
    template <typename Load, typename Save>
    bool activate(StateSlotAction action, StateSlotAvailability availability, StateDeletePrompt& prompt,
                  int& askedSlot, Load load, Save save) const {
        if (!availability.allows(action)) return false;
        switch (action) {
        case StateSlotAction::Load: load(selected_); break;
        case StateSlotAction::Save: save(selected_); break;
        case StateSlotAction::Delete:
            prompt = StateDeletePrompt::Slot;
            askedSlot = selected_;
            break;
        }
        return true;
    }

    // Static: the answer is for the slot asked about, never the selected one.
    template <typename Request>
    static void resolveDelete(bool yes, StateDeletePrompt& prompt, int& askedSlot, Request request) {
        if (prompt != StateDeletePrompt::Slot) return;
        if (yes) request(askedSlot);
        prompt = StateDeletePrompt::None;
        askedSlot = 0;
    }

private:
    int selected_;
};

} // namespace menu

#endif // PLATFORM_PC
