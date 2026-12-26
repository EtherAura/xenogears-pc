#ifndef PORT_UI_POINTER_H
#define PORT_UI_POINTER_H

#ifdef PLATFORM_PC
#include <SDL3/SDL.h>
#include "imgui_internal.h"
#include "imgui_impl_sdl3.h"
#include "skin.h"
#include "system/gamestack.h"

namespace uiPointer {

constexpr SDL_MouseID scriptId = static_cast<SDL_MouseID>(-3);

inline bool emulated(SDL_MouseID id) {
    return id == SDL_TOUCH_MOUSEID || id == scriptId;
}

inline bool accept(SDL_MouseID id, bool& emulatedMouse, bool mouseEnabled = skin::menuMouse()) {
    const bool isEmulated = emulated(id);
    if (!isEmulated && !mouseEnabled) return false;
    emulatedMouse = isEmulated;
    return true;
}

inline void processEvent(const SDL_Event& event, float pixelsPerUnit,
                         ImVec2& mouse, bool& emulatedMouse,
                         bool mouseEnabled = skin::menuMouse()) {
    switch (event.type) {
    case SDL_EVENT_MOUSE_MOTION: {
        if (!accept(event.motion.which, emulatedMouse, mouseEnabled)) return;
        // ImGui works in window pixels.
        SDL_Event motion = event;
        motion.motion.x *= pixelsPerUnit;
        motion.motion.y *= pixelsPerUnit;
        mouse = ImVec2(motion.motion.x, motion.motion.y);
        ImGui_ImplSDL3_ProcessEvent(&motion);
        return;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (!accept(event.button.which, emulatedMouse, mouseEnabled)) return;
        if (event.button.button == SDL_BUTTON_RIGHT) {
            // The right button goes back through the menu, as Esc.
            ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, event.type == SDL_EVENT_MOUSE_BUTTON_DOWN);
            return;
        }
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        if (!accept(event.wheel.which, emulatedMouse, mouseEnabled)) return;
        break;
    default:
        return;
    }
    ImGui_ImplSDL3_ProcessEvent(&event);
}

inline void discardQueuedMouse(ImVector<ImGuiInputEvent>& queue, int first) {
    for (int i = queue.Size - 1; i >= first; --i) {
        if (queue[i].Source == ImGuiInputSource_Mouse) queue.erase(&queue[i]);
    }
}

// A frame's backend step and its cursor, shown or hidden (newFrame). On Android SDL's cursor calls
// (SDLActivity.setCustomCursor, setSystemCursor: View.setPointerIcon) are binder calls, which pass a
// string to a native method; CheckJNI refused that string's reference on the game's stack on Android 13
// (debuggable builds, emulators) and aborted the app as the settings menu opened (xg-yqfnu): they run on
// the thread's own stack (system/gamestack.h gameStackForJava).
inline bool frameCursorVisible;

inline void cursorFrame(void) {
    ImGui_ImplSDL3_NewFrame(); // the cursor's shape (SDL_SetCursor)
    if (frameCursorVisible && !SDL_CursorVisible()) SDL_ShowCursor();
    if (!frameCursorVisible && SDL_CursorVisible()) SDL_HideCursor();
}

inline void newFrame(bool mouseEnabled, bool cursorVisible) {
    ImGuiContext& g = *ImGui::GetCurrentContext();
    if (cursorVisible) {
        g.IO.ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;
    } else {
        g.IO.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    }
    int first = g.InputEventsQueue.Size;
    frameCursorVisible = cursorVisible;
    gameStackForJava(cursorFrame);
    // SDL's backend can also poll the desktop pointer during NewFrame.
    // Keep the touch and script events already queued by the event pump.
    if (!mouseEnabled) discardQueuedMouse(g.InputEventsQueue, first);
}

inline void newFrame(bool mouseEnabled) {
    newFrame(mouseEnabled, skin::menuPointerVisible(mouseEnabled));
}

} // namespace uiPointer

#endif // PLATFORM_PC
#endif
