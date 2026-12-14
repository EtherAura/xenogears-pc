// Perspective input must invert the visible geometry; scissored text must
// stay inside a tilted pane. Run under ASan/UBSan as well as the host build.
#include "ui/motion.h"
#include "imgui_internal.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

static int checks;
static void require(bool good) { ++checks; if (!good) { std::fprintf(stderr, "motion check %d failed\n", checks); std::abort(); } }
static void motionCallback(const ImDrawList*, const ImDrawCmd*) {}

int main() {
    ImGui::CreateContext();
    // The game advances one pose per vblank. Missed redraws and long
    // dwell times must neither extend nor restart a turn.
    for (uint64_t period : {16666667, 16715000, 20000000}) {
        for (bool leaving : {false, true}) {
            const unsigned count = leaving ? 22 : 33;
            const uint64_t duration = period * count;
            for (unsigned i = 0; i <= count; ++i)
                require(menuMotion::frameAt(i * period, period, leaving) == i);
            require(menuMotion::frameAt(7 * period + period / 2, period, leaving) > 7.49);
            require(menuMotion::frameAt(7 * period + period / 2, period, leaving) <= 7.5);
            require(menuMotion::frameAt(duration - 1, period, leaving) < count);
            require(menuMotion::frameAt(duration, period, leaving) == count);
            require(menuMotion::frameAt(UINT64_MAX, period, leaving) == count);
        }
    }
    // A fractional pose also drives the pointer and the final turn to rest.
    auto mid = menuMotion::opening(ImVec2(0,0), 1, 7.5);
    ImVec2 point(32, 45), recovered;
    require(mid.depth == 1688 && mid.inverse(mid.project(point), &recovered));
    require(std::fabs(recovered.x-point.x) < .01f && std::fabs(recovered.y-point.y) < .01f);
    auto settling = menuMotion::opening(ImVec2(0,0), 1, 32.5);
    require(settling.depth == 512 && std::fabs(settling.sine - std::sin(-6.28318530718f / 64)) < 1e-5f);
    require(menuMotion::leaving(ImVec2(0,0), 1, 7.5).depth == 992);
    for (float unit : {1.0f, 1.25f, 2.0f, 7.0f}) {
        ImVec2 center(240*unit, 160*unit);
        for (unsigned frame = 0; frame <= 40; frame++) {
            auto v = menuMotion::opening(center, unit, frame);
            for (float x : {-200.0f, 0.0f, 200.0f}) for (float y : {-140.0f, 0.0f, 140.0f}) {
                ImVec2 p(center.x + x*unit, center.y + y*unit), q;
                require(v.inverse(v.project(p), &q));
                require(std::fabs(q.x-p.x) < .02f && std::fabs(q.y-p.y) < .02f);
            }
            ImDrawList dl(ImGui::GetDrawListSharedData());
            dl._ResetForNewFrame(); dl.Flags = ImDrawListFlags_None;
            dl.PushClipRect(ImVec2(center.x-80*unit,center.y-60*unit), ImVec2(center.x+80*unit,center.y+60*unit));
            dl.AddRectFilled(ImVec2(center.x-200*unit,center.y-140*unit),ImVec2(center.x+200*unit,center.y+140*unit),IM_COL32_WHITE);
            menuMotion::drawList(&dl,v);
            require(dl.IdxBuffer.Size > 0);
            for (const auto& p : dl.VtxBuffer) {
                ImVec2 q; require(v.inverse(p.pos,&q));
                require(q.x >= center.x-80*unit-.02f && q.x <= center.x+80*unit+.02f &&
                        q.y >= center.y-60*unit-.02f && q.y <= center.y+60*unit+.02f);
            }
        }
        auto v = menuMotion::expanding(center, ImVec2(300*unit,200*unit),unit,12);
        ImVec2 p(10*unit,20*unit), q; require(v.inverse(v.project(p),&q));
        require(std::fabs(q.x-p.x)<.02f && std::fabs(q.y-p.y)<.02f);
    }
    // updateMenuTransforms: frame 0 of a sub-menu's coming in is at z 0x800,
    // not turned; frame 32 at z 0x200 turned 0xF80; frame 33 at rest. The
    // going shows frames 0 (at rest) to 21 (ry -0x7E0, z 0x740).
    auto first = menuMotion::opening(ImVec2(0,0), 1, 0);
    require(first.depth == 2048 && first.sine == 0 && first.cosine == 1);
    auto last = menuMotion::opening(ImVec2(0,0), 1, 32);
    require(last.depth == 512 && std::fabs(last.sine - std::sin(0xF80 * 6.28318530718f / 4096)) < 1e-5f);
    auto rest = menuMotion::opening(ImVec2(0,0), 1, menuMotion::OPENING_FRAMES);
    require(menuMotion::OPENING_FRAMES == 33 && rest.depth == 512 && rest.sine == 0);
    require(menuMotion::leaving(ImVec2(0,0), 1, 0).depth == 512 && menuMotion::leaving(ImVec2(0,0), 1, 0).sine == 0);
    auto exit = menuMotion::leaving(ImVec2(0,0), 1, menuMotion::LEAVING_FRAMES - 1);
    require(menuMotion::LEAVING_FRAMES == 22 && exit.depth == 0x740);
    for (unsigned frame = 0; frame <= menuMotion::LEAVING_FRAMES; frame++) {
        ImDrawList dl(ImGui::GetDrawListSharedData()); dl._ResetForNewFrame();
        dl.PushClipRect(ImVec2(-200,-140), ImVec2(200,140));
        dl.AddRectFilled(ImVec2(-200,-140), ImVec2(200,140), IM_COL32_WHITE);
        menuMotion::drawList(&dl,menuMotion::leaving(ImVec2(0,0),1,frame),true);
        for (const auto& v : dl.VtxBuffer) require(std::isfinite(v.pos.x) && std::isfinite(v.pos.y));
    }
    for (float unit : {1.0f, 2.0f}) {
        const ImVec2 center(240 * unit, 160 * unit);
        const auto view = menuMotion::leaving(center, unit, 12);
        const auto point = [&](float x, float y) {
            return ImVec2(center.x + x * unit, center.y + y * unit);
        };
        const auto projectYaw = [&](ImVec2 p) {
            const float dx = p.x - center.x, dy = p.y - center.y;
            const float k = view.focal / (view.depth - dx * view.sine);
            return ImVec2(center.x + dx * view.cosine * k, center.y + dy * k);
        };
        const auto near = [](float a, float b) { return std::fabs(a - b) < .002f; };

        const auto drawTriangle = [&](ImDrawList& dl, bool yaw) {
            dl._ResetForNewFrame();
            dl.Flags = ImDrawListFlags_None;
            dl.PushClipRect(point(-80, -65), point(100, 85));
            dl.AddTriangleFilled(point(-140, -40), point(60, -40), point(60, 60), IM_COL32_WHITE);
            menuMotion::drawList(&dl, view, yaw);
        };
        ImDrawList yaw(ImGui::GetDrawListSharedData());
        drawTriangle(yaw, true);

        // The left clip edge intersects the horizontal edge at y = -40
        // and the diagonal 30% of the way from the outside vertex at y = -10.
        const ImVec2 clipped[] = {point(-80, -40), point(-80, -10), point(60, -40), point(60, 60)};
        require(yaw.VtxBuffer.Size == 4);
        for (ImVec2 p : clipped) {
            const ImVec2 expected = projectYaw(p);
            bool found = false;
            for (const auto& v : yaw.VtxBuffer)
                found |= near(v.pos.x, expected.x) && near(v.pos.y, expected.y);
            require(found);
        }

        require(yaw.CmdBuffer.Size == 1 && yaw.CmdBuffer[0].ElemCount == 6);
        const ImVec2 corners[] = {projectYaw(point(-80, -65)), projectYaw(point(100, -65)),
                                  projectYaw(point(100, 85)), projectYaw(point(-80, 85))};
        ImVec4 bounds(corners[0].x, corners[0].y, corners[0].x, corners[0].y);
        for (ImVec2 p : corners) {
            bounds.x = std::min(bounds.x, p.x);
            bounds.y = std::min(bounds.y, p.y);
            bounds.z = std::max(bounds.z, p.x);
            bounds.w = std::max(bounds.w, p.y);
        }
        const ImVec4 clip = yaw.CmdBuffer[0].ClipRect;
        require(near(clip.x, bounds.x) && near(clip.y, bounds.y) &&
                near(clip.z, bounds.z) && near(clip.w, bounds.w));

        ImDrawList pitch(ImGui::GetDrawListSharedData());
        drawTriangle(pitch, false);
        require(pitch.VtxBuffer.Size == yaw.VtxBuffer.Size);
        bool differs = false;
        for (int i = 0; i < yaw.VtxBuffer.Size; ++i) {
            const ImVec2 a = yaw.VtxBuffer[i].pos, b = pitch.VtxBuffer[i].pos;
            differs |= !near(a.x, b.x) || !near(a.y, b.y);
        }
        require(differs);
    }
    // A large command after clipping can exceed 16-bit indices: preserve
    // texture/callback order and split it into commands with vertex offsets.
    {
        constexpr ImTextureID firstTexture = 1;
        constexpr ImTextureID secondTexture = 2;
        // ImGui shares vertices within a quad. Motion emits each triangle
        // separately, so this fits one source command but needs an output split.
        constexpr unsigned firstRects = 12000;
        constexpr unsigned secondRects = 1;
        constexpr unsigned indicesPerRect = 6;
        ImDrawList dl(ImGui::GetDrawListSharedData());
        dl._ResetForNewFrame();
        dl.Flags = ImDrawListFlags_AllowVtxOffset;
        dl.PushClipRect(ImVec2(0,0),ImVec2(100,100));
        dl.PushTexture(firstTexture);
        for (unsigned i = 0; i < firstRects; ++i)
            dl.AddRectFilled(ImVec2(1,1),ImVec2(99,99),IM_COL32_WHITE);
        require(dl.CmdBuffer.Size == 1 && dl.CmdBuffer[0].ElemCount == firstRects * indicesPerRect);
        dl.AddCallback(motionCallback);
        dl.PopTexture();
        dl.PushTexture(secondTexture);
        for (unsigned i = 0; i < secondRects; ++i)
            dl.AddRectFilled(ImVec2(1,1),ImVec2(99,99),IM_COL32_WHITE);

        menuMotion::drawList(&dl,menuMotion::opening(ImVec2(50,50),1,40));
        const unsigned indexBufferSize = unsigned(dl.IdxBuffer.Size);
        unsigned firstCommands = 0, callbacks = 0;
        unsigned firstIndices = 0, secondIndices = 0;
        for (const auto& cmd : dl.CmdBuffer) {
            require(cmd.IdxOffset <= indexBufferSize &&
                    cmd.ElemCount <= indexBufferSize - cmd.IdxOffset);
            if (cmd.UserCallback) {
                require(cmd.UserCallback == motionCallback && cmd.ElemCount == 0);
                require(callbacks == 0 && firstCommands >= 2);
                ++callbacks;
            } else {
                require(cmd.ElemCount > 0);
                const ImTextureID texture = cmd.GetTexID();
                if (texture == firstTexture) {
                    require(callbacks == 0);
                    ++firstCommands;
                    firstIndices += cmd.ElemCount;
                } else {
                    require(texture == secondTexture && callbacks == 1);
                    secondIndices += cmd.ElemCount;
                }
            }
            for (unsigned i=0;i<cmd.ElemCount;i++)
                require(cmd.VtxOffset + dl.IdxBuffer[cmd.IdxOffset+i] < unsigned(dl.VtxBuffer.Size));
        }
        require(callbacks == 1);
        require(firstIndices == firstRects * indicesPerRect);
        require(secondIndices == secondRects * indicesPerRect);
        require(firstIndices + secondIndices == indexBufferSize);
    }
    ImGui::DestroyContext();
    std::printf("menu motion: %d checks passed\n",checks);
}
