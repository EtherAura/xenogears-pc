/* The textures an ImGui context's renderer gives back at its end.
 *
 * ImGui makes a context's list of textures at the end of each of its frames. The menu and the
 * extras are two contexts with one font atlas, and the context that made the atlas frees a texture
 * it has replaced (the atlas grew). The other one's list still names that texture until its next
 * frame, and at the game's end there is none. So the list is made anew, from what there is, before
 * the renderer's end reads it. */
#pragma once

#include "imgui_internal.h"

namespace menu {

inline void refreshTextureList(ImGuiContext* ctx) {
    ImVector<ImTextureData*>& list = ctx->PlatformIO.Textures;
    list.resize(0);
    for (ImFontAtlas* atlas : ctx->FontAtlases) {
        for (ImTextureData* tex : atlas->TexList) {
            tex->RefCount = (unsigned short)atlas->RefCount; // as at the end of a frame: 1 is this context's alone
            list.push_back(tex);
        }
    }
    for (ImTextureData* tex : ctx->UserTextures) list.push_back(tex);
}

} // namespace menu
