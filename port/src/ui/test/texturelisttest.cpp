// A context's texture list at the game's end (texture_list.h): the menu and the extras share one
// font atlas, which grows while only the one that made it draws. The other one's list must not name
// the texture that was freed. Either may be the first: the game can start in the extras (--extras).
#include "ui/texture_list.h"

#undef NDEBUG // Keep these assertions active in Release builds.
#include <cassert>
#include <cstdio>

static ImGuiContext* context(ImFontAtlas* shared) {
    ImGuiContext* ctx = ImGui::CreateContext(shared);
    ImGui::SetCurrentContext(ctx);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(320, 240);
    io.DeltaTime = 1.0f / 60.0f;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    return ctx;
}

// A frame, and what a renderer does with its textures (imgui_impl_vulkan.cpp).
static void frame(ImGuiContext* ctx) {
    ImGui::SetCurrentContext(ctx);
    ImGui::NewFrame();
    ImGui::Render();
    for (ImTextureData* tex : ImGui::GetPlatformIO().Textures) {
        if (tex->Status == ImTextureStatus_WantCreate) tex->SetTexID((ImTextureID)(tex->UniqueID + 1));
        if (tex->Status == ImTextureStatus_WantCreate || tex->Status == ImTextureStatus_WantUpdates)
            tex->SetStatus(ImTextureStatus_OK);
        if (tex->Status == ImTextureStatus_WantDestroy && tex->UnusedFrames >= 2) {
            tex->SetTexID(ImTextureID_Invalid);
            tex->SetStatus(ImTextureStatus_Destroyed);
        }
    }
}

static bool names(const ImVector<ImTextureData*>& list, const ImTextureData* tex) {
    for (const ImTextureData* t : list)
        if (t == tex) return true;
    return false;
}

int main() {
    ImGuiContext* owner = context(nullptr);
    ImFontAtlas* atlas = ImGui::GetIO().Fonts;
    frame(owner);
    ImGuiContext* second = context(atlas);
    ImTextureData own;
    own.Create(ImTextureFormat_RGBA32, 8, 8);
    ImGui::RegisterUserTexture(&own);
    frame(owner);
    frame(second);
    const ImTextureData* first = atlas->TexData;
    const ImVector<ImTextureData*>& list = second->PlatformIO.Textures;
    assert(names(list, first) && names(list, &own));

    // The second one is closed; the first goes on and the atlas grows.
    ImGui::SetCurrentContext(owner);
    ImFontAtlasRect rect;
    for (int i = 0; i < 64 && atlas->TexData == first; i++) atlas->AddCustomRect(200, 100, &rect);
    assert(atlas->TexData != first);
    for (int i = 0; i < 8; i++) frame(owner);
    assert(!names(atlas->TexList, first)); // freed
    assert(names(list, first));            // and still in the list: what crashed at the game's end

    menu::refreshTextureList(second);
    assert(!names(list, first));
    assert(names(list, atlas->TexData) && names(list, &own));
    assert(list.Size == atlas->TexList.Size + 1);
    assert(atlas->TexData->RefCount == 2); // the other one's as well: not this one's to destroy

    // The atlas grows in the second one's frame: the owner's list has yet to name the new texture.
    ImGui::SetCurrentContext(second);
    const ImTextureData* grown = atlas->TexData;
    for (int i = 0; i < 64 && atlas->TexData == grown; i++) atlas->AddCustomRect(200, 100, &rect);
    frame(second);
    assert(!names(owner->PlatformIO.Textures, atlas->TexData));
    menu::refreshTextureList(owner);
    assert(names(owner->PlatformIO.Textures, atlas->TexData));

    // A context with an atlas of its own (no extras, or no menu) keeps it to destroy.
    ImGuiContext* alone = context(nullptr);
    frame(alone);
    menu::refreshTextureList(alone);
    assert(alone->PlatformIO.Textures.Size == 1 && alone->PlatformIO.Textures[0]->RefCount == 1);

    printf("texturelisttest: ok\n");
    return 0;
}
