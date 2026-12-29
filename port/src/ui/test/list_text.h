// The words a draw list shows, read back from its letters' places in the font texture.
#ifndef PORT_UI_TEST_LIST_TEXT_H
#define PORT_UI_TEST_LIST_TEXT_H

#include "imgui_internal.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

struct TextRow {
    std::string text; // blanks between two words count, those at the ends don't
    float x, y;       // where its first letter's cell begins
    float right;      // and its last one's ends
    float height;     // of a letter's picture
    ImU32 color;
};

// No graphics device: the font's textures count as uploaded.
inline void finishTextures() {
    for (ImTextureData* tex : ImGui::GetIO().Fonts->TexList) {
        const bool gone = tex->Status == ImTextureStatus_WantDestroy || tex->Status == ImTextureStatus_Destroyed;
        tex->SetTexID(gone ? ImTextureID_Invalid : (ImTextureID)1);
        tex->SetStatus(gone ? ImTextureStatus_Destroyed : ImTextureStatus_OK);
    }
}

inline const ImFontGlyph* listGlyph(ImVec2 uv) {
    auto& bakes = ImGui::GetIO().Fonts->Builder->BakedPool;
    for (int i = 0; i < bakes.Size; i++)
        for (const ImFontGlyph& glyph : bakes[i].Glyphs)
            if (glyph.Visible && glyph.U0 == uv.x && glyph.V0 == uv.y) return &glyph;
    return nullptr;
}

// From the top. Four points a letter or filled rectangle, as ImGui makes them. A list whose letters made the texture
// grow has to be drawn a second time: their places are new.
inline std::vector<TextRow> listText(const ImDrawList& list) {
    std::vector<TextRow> rows;
    for (int i = 0; i + 3 < list.VtxBuffer.Size; i += 4) {
        const ImDrawVert& corner = list.VtxBuffer[i];
        const ImFontGlyph* glyph = listGlyph(corner.uv);
        if (glyph == nullptr) continue;
        const float scale = (list.VtxBuffer[i + 2].pos.x - corner.pos.x) / (glyph->X1 - glyph->X0);
        const float x = corner.pos.x - glyph->X0 * scale, y = corner.pos.y - glyph->Y0 * scale;
        if (rows.empty() || std::fabs(rows.back().y - y) > 1)
            rows.push_back({"", x, y, x, (glyph->Y1 - glyph->Y0) * scale, corner.col});
        TextRow& row = rows.back();
        if (x > row.right + 2 * scale) row.text += ' ';
        char letter[5];
        ImTextCharToUtf8(letter, glyph->Codepoint);
        row.text += letter;
        row.right = x + glyph->AdvanceX * scale;
    }
    std::stable_sort(rows.begin(), rows.end(), [](const TextRow& a, const TextRow& b) { return a.y < b.y; });
    return rows;
}

#endif
