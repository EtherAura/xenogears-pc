// System > Achievements (port/src/system/achievements.h):
//   - F1 > System > Achievements settings, sign-in modal, account/disc status
//   - Achievements progress list modal grouped by bucket with lazy badge cache
//   - Non-blocking gameplay unlock toast queue, progress/challenge indicators,
//     and connection notices
//
// Neutral naming rule: the service's name appears ONLY in the sign-in,
// account, disc-set, and privacy texts explaining whose account/password is
// requested. Unlock notices, indicators, and the achievements list use neutral
// player-facing text and our own menu skin (no external logos).

#ifndef _WIN32
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#endif

#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

#include "imgui.h"
#include "imgui_internal.h"
#include "l10n.h"
#include "menu.h"
#include "options.h"
#include "sfx.h"
#include "skin.h"
#include "wrapped.h"

extern "C" {
#include "gpu/pngfast.h"
#include "system/achievements.h"
#include "system/touch.h"
#include "ui/ui.h"

void presentNotice(const char* fmt, ...) __attribute__((weak));
void presentAchievementsUntil(uint64_t untilMs) __attribute__((weak));
int cdSwapOtherNumber(void) __attribute__((weak));
}

namespace menu {

namespace {

constexpr uint64_t kUnlockToastMs = 5000;
constexpr uint64_t kCompletedToastMs = 6000;
constexpr uint64_t kToastFadeOutMs = 350;
constexpr uint64_t kToastGapMs = 150;
constexpr size_t kMaxToastQueue = 16;
constexpr size_t kMaxChallenges = 6;
constexpr size_t kMaxBadgeTextures = kAchievementsMaxBadgeTextures;
static_assert(kAchievementsMaxBadgeTextures + 64 <= kUiVulkanDescriptorPoolSize,
              "ImGui Vulkan descriptor pool must cover badge textures plus UI headroom");

char userBuf[128];
char passBuf[128];
bool openSignInPopup;
bool signInOpenNow;
bool setupSignInPending;
bool openListPopup;
bool listOpenNow;
bool eventHandlerInstalled;

uint64_t (*clockOverride)() = nullptr;

uint64_t nowMs() {
    return clockOverride != nullptr ? clockOverride() : SDL_GetTicks();
}

void scrubBytes(void* p, size_t n) {
    volatile unsigned char* s = static_cast<volatile unsigned char*>(p);
    for (size_t i = 0; i < n; i++) s[i] = 0;
}

void colouredText(const ImVec4& colour, const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, colour);
    wrappedText("%s", text);
    ImGui::PopStyleColor();
}

void sameLineFor(const char* label) {
    float w = ImGui::CalcTextSize(tr(label), nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2;
    ImGui::SameLine();
    if (ImGui::GetContentRegionAvail().x < w) ImGui::NewLine();
}

const char* errorMessageFor(AchievementsResult err) {
    switch (err) {
    case ACHIEVEMENTS_ERR_INVALID_CREDS:
        return N_("RetroAchievements did not accept this user name and password.");
    case ACHIEVEMENTS_ERR_EXPIRED_TOKEN:
        return N_("Your sign-in has expired. Sign in again under F1, System, Achievements.");
    case ACHIEVEMENTS_ERR_ACCESS_DENIED:
        return N_("Access to this RetroAchievements account was denied.");
    case ACHIEVEMENTS_ERR_OFFLINE:
        return N_("No connection to RetroAchievements: achievements are off until the game connects.");
    case ACHIEVEMENTS_ERR_NO_GAME:
        return N_("RetroAchievements has no achievements for this disc. Start from the original US discs to earn "
                  "them; you can keep your language under Language.");
    default:
        return N_("Could not sign in to RetroAchievements.");
    }
}

/* ---- Badge PNG decoding and ImGui texture cache ---- */

struct BadgeTex {
    ImTextureData* tex = nullptr;
    bool failed = false;
};

std::unordered_map<std::string, BadgeTex> badgeTextures;

uint8_t* decodeBadgePng(const uint8_t* data, size_t size, int* outW, int* outH) {
    if (data == nullptr || size < 33 || !pngBytesChunksFit(data, size)) return nullptr;
    int other = 0;
    uint8_t* px = pngDecodeStored(data, size, outW, outH, 256, 256u * 256u, &other);
    if (px != nullptr) return px;
    if (!other) return nullptr;
#if SDL_VERSION_ATLEAST(3, 4, 0)
    SDL_IOStream* io = SDL_IOFromConstMem(data, size);
    if (io == nullptr) return nullptr;
    SDL_Surface* src = SDL_LoadPNG_IO(io, true);
    if (src == nullptr) return nullptr;
    if (src->w <= 0 || src->h <= 0 || src->w > 256 || src->h > 256) {
        SDL_DestroySurface(src);
        return nullptr;
    }
    SDL_Surface* rgba = SDL_ConvertSurface(src, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(src);
    if (rgba == nullptr) return nullptr;
    size_t bytes = (size_t)rgba->w * (size_t)rgba->h * 4u;
    px = static_cast<uint8_t*>(malloc(bytes));
    if (px != nullptr) {
        for (int y = 0; y < rgba->h; y++) {
            memcpy(px + (size_t)y * (size_t)rgba->w * 4u,
                   static_cast<const uint8_t*>(rgba->pixels) + (size_t)y * (size_t)rgba->pitch,
                   (size_t)rgba->w * 4u);
        }
        *outW = rgba->w;
        *outH = rgba->h;
    }
    SDL_DestroySurface(rgba);
    return px;
#else
    return nullptr;
#endif
}

ImTextureData* badgeTextureFor(const std::string& key, const std::string& url, bool allowFetch) {
    if (key.empty() || !achievementsBadgeKeyValid(key.c_str())) return nullptr;
    auto it = badgeTextures.find(key);
    if (it != badgeTextures.end()) {
        return it->second.failed ? nullptr : it->second.tex;
    }
    if (badgeTextures.size() >= kMaxBadgeTextures || GImGui == nullptr) {
        return nullptr;
    }
    uint8_t* png = nullptr;
    size_t pngSize = 0;
    AchievementsBadgeState st =
        achievementsBadgeFetch(key.c_str(), allowFetch && !url.empty() ? url.c_str() : nullptr, &png, &pngSize);
    if (st == ACHIEVEMENTS_BADGE_FAILED) {
        free(png);
        if (badgeTextures.size() < kMaxBadgeTextures) badgeTextures[key].failed = true;
        return nullptr;
    }
    if (st != ACHIEVEMENTS_BADGE_READY || png == nullptr || pngSize == 0) {
        free(png);
        return nullptr;
    }
    int w = 0, h = 0;
    uint8_t* rgba = decodeBadgePng(png, pngSize, &w, &h);
    free(png);
    if (rgba == nullptr || w <= 0 || h <= 0) {
        free(rgba);
        achievementsBadgeMarkFailed(key.c_str());
        if (badgeTextures.size() < kMaxBadgeTextures) badgeTextures[key].failed = true;
        return nullptr;
    }
    if (badgeTextures.size() >= kMaxBadgeTextures || GImGui == nullptr) {
        free(rgba);
        return nullptr;
    }
    ImTextureData* tex = IM_NEW(ImTextureData)();
    tex->Create(ImTextureFormat_RGBA32, w, h);
    memcpy(tex->GetPixels(), rgba, (size_t)w * (size_t)h * 4u);
    free(rgba);
    tex->SetStatus(ImTextureStatus_WantCreate);
    ImGui::RegisterUserTexture(tex);
    badgeTextures[key].tex = tex;
    return tex;
}

void drawPixelRect(ImDrawList* dl, float x, float y, float w, float h, ImU32 col) {
    if (w <= 0.0f || h <= 0.0f) return;
    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + h), col);
}

void drawBadgeThumb(ImDrawList* dl, ImVec2 min, ImVec2 max, float u, ImTextureData* tex, bool unlocked) {
    float g = std::max(1.0f, floorf(u));
    float x0 = floorf(min.x / g) * g;
    float y0 = floorf(min.y / g) * g;
    float x1 = floorf(max.x / g) * g;
    float y1 = floorf(max.y / g) * g;
    if (x1 - x0 < 6.0f * g) x1 = x0 + 6.0f * g;
    if (y1 - y0 < 6.0f * g) y1 = y0 + 6.0f * g;

    // PS1 metallic bevel frame on the game's pixel grid (matching skin.cpp's bevelled frames).
    const ImU32 outer = IM_COL32(20, 20, 28, 255);
    const ImU32 topCol = unlocked ? IM_COL32(236, 220, 132, 255) : IM_COL32(204, 204, 218, 255);
    const ImU32 leftCol = unlocked ? IM_COL32(212, 194, 108, 255) : IM_COL32(184, 184, 202, 255);
    const ImU32 rightCol = unlocked ? IM_COL32(138, 122, 60, 255) : IM_COL32(112, 112, 134, 255);
    const ImU32 bottomCol = unlocked ? IM_COL32(114, 100, 48, 255) : IM_COL32(96, 96, 118, 255);
    const ImU32 well = IM_COL32(24, 24, 34, 232);

    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), outer);
    drawPixelRect(dl, x0 + g, y0 + g, x1 - x0 - 2.0f * g, g, topCol);
    drawPixelRect(dl, x0 + g, y0 + g, g, y1 - y0 - 2.0f * g, leftCol);
    drawPixelRect(dl, x1 - 2.0f * g, y0 + 2.0f * g, g, y1 - y0 - 3.0f * g, rightCol);
    drawPixelRect(dl, x0 + 2.0f * g, y1 - 2.0f * g, x1 - x0 - 3.0f * g, g, bottomCol);

    ImVec2 iMin(x0 + 2.0f * g, y0 + 2.0f * g);
    ImVec2 iMax(x1 - 2.0f * g, y1 - 2.0f * g);
    dl->AddRectFilled(iMin, iMax, well);

    if (tex != nullptr) {
        ImTextureRef ref;
        ref._TexData = tex;
        dl->AddImage(ref, iMin, iMax, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE);
    } else {
        // Pixel-art geometric emblem locked to the game's pixel grid (no external logo).
        int cols = std::max(4, (int)roundf((iMax.x - iMin.x) / g));
        int rows = std::max(4, (int)roundf((iMax.y - iMin.y) / g));
        int cx = cols / 2;
        int cy = rows / 2;
        int rad = std::max(2, std::min(cols, rows) / 3);
        const ImU32 outlineCol = unlocked ? IM_COL32(52, 40, 14, 255) : IM_COL32(16, 16, 24, 255);
        const ImU32 fillCol = unlocked ? IM_COL32(236, 204, 88, 255) : IM_COL32(142, 142, 166, 220);
        const ImU32 hiCol = unlocked ? IM_COL32(255, 244, 176, 255) : IM_COL32(188, 188, 208, 235);
        for (int dy = -rad - 1; dy <= rad + 1; dy++) {
            for (int dx = -rad - 1; dx <= rad + 1; dx++) {
                int dist = abs(dx) + abs(dy);
                int px = cx + dx, py = cy + dy;
                if (px < 0 || px >= cols || py < 0 || py >= rows) continue;
                ImU32 col = 0;
                if (unlocked) {
                    if (dist == rad + 1) col = outlineCol;
                    else if (dist <= rad) col = (dx <= 0 && dy <= 0 && dist >= rad - 1) ? hiCol : fillCol;
                } else {
                    if (dist == rad + 1 || dist == rad - 1) col = outlineCol;
                    else if (dist == rad) col = (dx <= 0 && dy <= 0) ? hiCol : fillCol;
                }
                if (col != 0) {
                    drawPixelRect(dl, iMin.x + px * g, iMin.y + py * g, g, g, col);
                }
            }
        }
    }
}

void drawGameProgressBar(ImDrawList* dl, float x, float y, float w, float h, float u, float frac) {
    float g = std::max(1.0f, floorf(u));
    float x0 = floorf(x / g) * g;
    float y0 = floorf(y / g) * g;
    float bw = std::max(6.0f * g, floorf(w / g) * g);
    float bh = std::max(5.0f * g, floorf(h / g) * g);
    float x1 = x0 + bw;
    float y1 = y0 + bh;

    // Recessed PS1 gauge on the game's pixel grid: dark outer outline, bevelled recess, game-colour fill.
    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(20, 20, 28, 255));
    drawPixelRect(dl, x0 + g, y0 + g, bw - 2.0f * g, g, IM_COL32(52, 52, 68, 235));
    drawPixelRect(dl, x0 + g, y0 + g, g, bh - 2.0f * g, IM_COL32(52, 52, 68, 235));
    drawPixelRect(dl, x1 - 2.0f * g, y0 + 2.0f * g, g, bh - 3.0f * g, IM_COL32(168, 168, 190, 210));
    drawPixelRect(dl, x0 + 2.0f * g, y1 - 2.0f * g, bw - 3.0f * g, g, IM_COL32(168, 168, 190, 210));

    float ix0 = x0 + 2.0f * g;
    float iy0 = y0 + 2.0f * g;
    float iw = std::max(g, bw - 4.0f * g);
    float ih = std::max(g, bh - 4.0f * g);
    drawPixelRect(dl, ix0, iy0, iw, ih, IM_COL32(18, 18, 26, 235));

    float clamped = std::clamp(frac, 0.0f, 1.0f);
    if (clamped > 0.0f) {
        float fw = std::max(g, floorf(iw * clamped / g) * g);
        if (fw > iw) fw = iw;
        ImU32 mainCol = clamped >= 0.999f ? ImGui::GetColorU32(skin::textGood) : IM_COL32(236, 200, 32, 255);
        ImU32 hiCol = clamped >= 0.999f ? IM_COL32(160, 255, 160, 255) : IM_COL32(255, 244, 148, 255);
        drawPixelRect(dl, ix0, iy0, fw, ih, mainCol);
        if (ih >= 2.0f * g) {
            drawPixelRect(dl, ix0, iy0, fw, g, hiCol);
        }
    }
}

/* ---- Overlay state: unlock toast queue, progress & challenge indicators ---- */

enum class ToastKind { Unlocked, GameCompleted, Notice };

struct ToastItem {
    ToastKind kind = ToastKind::Unlocked;
    uint32_t id = 0;
    uint32_t points = 0;
    std::string title;
    std::string subtitle;
    std::string badgeKey;
    std::string badgeUrl;
    uint64_t durationMs = kUnlockToastMs;
    uint64_t startedMs = 0;
    uint64_t endMs = 0;
    uint64_t pausedLeft = 0;
    bool active = false;
};

struct ProgressIndicator {
    bool active = false;
    uint32_t id = 0;
    std::string title;
    std::string progress;
    float percent = 0.0f;
    std::string badgeKey;
    std::string badgeUrl;
};

struct ChallengeIndicator {
    uint32_t id = 0;
    std::string title;
    std::string badgeKey;
    std::string badgeUrl;
};

struct OverlayState {
    ToastItem current;
    std::deque<ToastItem> queue;
    uint64_t nextToastAfterMs = 0;
    ProgressIndicator progress;
    std::vector<ChallengeIndicator> challenges;
    bool disconnected = false;
    bool listDirty = true;
} OV;

void updateKeepAlive() {
    if (presentAchievementsUntil == nullptr) return;
    if (OV.progress.active || !OV.challenges.empty() || !OV.queue.empty()) {
        presentAchievementsUntil(UINT64_MAX);
    } else if (OV.current.active) {
        presentAchievementsUntil(OV.current.pausedLeft > 0 ? UINT64_MAX : OV.current.endMs);
    } else {
        presentAchievementsUntil(0);
    }
}

void removeChallenge(uint32_t id) {
    if (id == 0) {
        OV.challenges.clear();
        return;
    }
    OV.challenges.erase(
        std::remove_if(OV.challenges.begin(), OV.challenges.end(),
                       [id](const ChallengeIndicator& c) { return c.id == id; }),
        OV.challenges.end());
}

void onAchievementEvent(const AchievementsEvent* ev, void*) {
    if (ev == nullptr) return;
    switch (ev->type) {
    case ACHIEVEMENTS_EVENT_NOTICE: {
        // Keep service text in the overlay and list, out of the notice log.
        ToastItem t;
        t.kind = ToastKind::Notice;
        t.title = ev->title != nullptr ? ev->title : "";
        t.subtitle = ev->description != nullptr ? ev->description : "";
        if (OV.queue.size() < kMaxToastQueue) OV.queue.push_back(std::move(t));
        OV.listDirty = true;
        updateKeepAlive();
        break;
    }
    case ACHIEVEMENTS_EVENT_UNLOCKED: {
        ToastItem t;
        t.kind = ToastKind::Unlocked;
        t.id = ev->id;
        t.points = ev->points;
        t.title = (ev->title != nullptr && ev->title[0] != '\0') ? ev->title : tr("Achievement unlocked");
        if (ev->badgeName != nullptr && ev->badgeName[0] != '\0') {
            t.badgeKey = ev->badgeName;
            if (ev->badgeUrl != nullptr) t.badgeUrl = ev->badgeUrl;
            if (achievementsBadgeKeyValid(t.badgeKey.c_str()) && !t.badgeUrl.empty()) {
                (void)achievementsBadgeFetch(t.badgeKey.c_str(), t.badgeUrl.c_str(), nullptr, nullptr);
            }
        }
        t.durationMs = kUnlockToastMs;
        if (OV.queue.size() < kMaxToastQueue) OV.queue.push_back(std::move(t));
        removeChallenge(ev->id);
        OV.listDirty = true;
        updateKeepAlive();
        break;
    }
    case ACHIEVEMENTS_EVENT_GAME_COMPLETED: {
        ToastItem t;
        t.kind = ToastKind::GameCompleted;
        t.title = tr("All achievements unlocked");
        AchievementsSummary sum;
        if (achievementsSummary(&sum) && sum.coreTotal > 0) {
            char sub[128];
            snprintf(sub, sizeof sub, tr("%d of %d unlocked (casual)"), (int)sum.unlocked, (int)sum.coreTotal);
            t.subtitle = sub;
        } else {
            t.subtitle = tr("Casual mode");
        }
        t.durationMs = kCompletedToastMs;
        if (OV.queue.size() < kMaxToastQueue) OV.queue.push_back(std::move(t));
        OV.listDirty = true;
        updateKeepAlive();
        break;
    }
    case ACHIEVEMENTS_EVENT_PROGRESS_SHOW:
    case ACHIEVEMENTS_EVENT_PROGRESS_UPDATE: {
        OV.progress.active = true;
        OV.progress.id = ev->id;
        OV.progress.title = ev->title != nullptr ? ev->title : "";
        OV.progress.progress = ev->progress != nullptr ? ev->progress : "";
        OV.progress.percent = std::clamp(ev->progressPercent, 0.0f, 100.0f);
        OV.progress.badgeKey = ev->badgeName != nullptr ? ev->badgeName : "";
        OV.progress.badgeUrl = ev->badgeUrl != nullptr ? ev->badgeUrl : "";
        if (!OV.progress.badgeKey.empty() && !OV.progress.badgeUrl.empty() &&
            achievementsBadgeKeyValid(OV.progress.badgeKey.c_str())) {
            (void)achievementsBadgeFetch(OV.progress.badgeKey.c_str(), OV.progress.badgeUrl.c_str(), nullptr, nullptr);
        }
        updateKeepAlive();
        break;
    }
    case ACHIEVEMENTS_EVENT_PROGRESS_HIDE:
        OV.progress = {};
        updateKeepAlive();
        break;
    case ACHIEVEMENTS_EVENT_CHALLENGE_SHOW: {
        ChallengeIndicator item;
        item.id = ev->id;
        item.title = ev->title != nullptr ? ev->title : "";
        item.badgeKey = ev->badgeName != nullptr ? ev->badgeName : "";
        item.badgeUrl = ev->badgeUrl != nullptr ? ev->badgeUrl : "";
        if (!item.badgeKey.empty() && !item.badgeUrl.empty() && achievementsBadgeKeyValid(item.badgeKey.c_str())) {
            (void)achievementsBadgeFetch(item.badgeKey.c_str(), item.badgeUrl.c_str(), nullptr, nullptr);
        }
        bool updated = false;
        for (ChallengeIndicator& c : OV.challenges) {
            if (c.id == item.id) {
                c = item;
                updated = true;
                break;
            }
        }
        if (!updated && OV.challenges.size() < kMaxChallenges) OV.challenges.push_back(std::move(item));
        updateKeepAlive();
        break;
    }
    case ACHIEVEMENTS_EVENT_CHALLENGE_HIDE:
        removeChallenge(ev->id);
        updateKeepAlive();
        break;
    case ACHIEVEMENTS_EVENT_DISCONNECTED:
        if (!OV.disconnected) {
            OV.disconnected = true;
            if (presentNotice != nullptr) {
                presentNotice(N_("Connection lost: achievements are kept and sent later."));
            }
        }
        OV.listDirty = true;
        break;
    case ACHIEVEMENTS_EVENT_RECONNECTED:
        OV.disconnected = false;
        if (presentNotice != nullptr) {
            presentNotice(N_("Connected again: pending achievements sent."));
        }
        OV.listDirty = true;
        break;
    case ACHIEVEMENTS_EVENT_SERVER_ERROR:
        if (presentNotice != nullptr) {
            presentNotice(N_("Could not sync an achievement with the server."));
        }
        break;
    default:
        break;
    }
}

void ensureEventHandler() {
    if (!eventHandlerInstalled) {
        eventHandlerInstalled = true;
        achievementsSetEventHandler(onAchievementEvent, nullptr);
    }
}

bool advanceToasts(bool menuOpen) {
    uint64_t now = nowMs();
    if (menuOpen) {
        if (OV.current.active && OV.current.pausedLeft == 0) {
            OV.current.pausedLeft = now < OV.current.endMs ? (OV.current.endMs - now) : 1;
            updateKeepAlive();
        }
        return false;
    }
    if (OV.current.active && OV.current.pausedLeft > 0) {
        OV.current.endMs = now + OV.current.pausedLeft;
        OV.current.startedMs = OV.current.endMs > OV.current.durationMs ? (OV.current.endMs - OV.current.durationMs) : 0;
        OV.current.pausedLeft = 0;
        updateKeepAlive();
    }
    if (OV.current.active && now >= OV.current.endMs) {
        OV.current = {};
        OV.nextToastAfterMs = now + kToastGapMs;
        updateKeepAlive();
    }
    if (!OV.current.active && !OV.queue.empty() && now >= OV.nextToastAfterMs) {
        OV.current = std::move(OV.queue.front());
        OV.queue.pop_front();
        OV.current.active = true;
        OV.current.startedMs = now;
        OV.current.endMs = now + OV.current.durationMs;
        OV.current.pausedLeft = 0;
        if (OV.current.kind != ToastKind::Notice) {
            sfx::opened();
            sfx::play(sfx::CHOOSE);
        }
        updateKeepAlive();
    }
    return OV.current.active || OV.progress.active || !OV.challenges.empty();
}

/* ---- Geometry helper: keep overlay boxes inside visible picture & off touch controls ---- */

bool overlapsTouch(float x0, float y0, float x1, float y1, const TouchControl* controls, int count, float& outTop,
                   float& outBottom) {
    for (int i = 0; i < count; i++) {
        const TouchControl& c = controls[i];
        float cx0 = c.x - c.w * 0.5f, cx1 = c.x + c.w * 0.5f;
        float cy0 = c.y - c.h * 0.5f, cy1 = c.y + c.h * 0.5f;
        if (x1 < cx0 || x0 > cx1 || y1 < cy0 || y0 > cy1) continue;
        outTop = cy0;
        outBottom = cy1;
        return true;
    }
    return false;
}

void fadeVertices(ImDrawList* dl, int firstVertex, float opacity) {
    if (opacity >= 0.999f) return;
    for (int i = firstVertex; i < dl->VtxBuffer.Size; i++) {
        ImDrawVert& v = dl->VtxBuffer[i];
        int alpha = int(((v.col >> IM_COL32_A_SHIFT) & 0xFFu) * opacity + 0.5f);
        v.col = (v.col & ~IM_COL32_A_MASK) | (ImU32(alpha) << IM_COL32_A_SHIFT);
    }
}

void drawToastOverlay(ImDrawList* dl, ImFont* font, float u, float picL, float picT, float picR, float picB,
                      const TouchControl* controls, int count) {
    if (!OV.current.active) return;
    uint64_t now = nowMs();
    if (now >= OV.current.endMs) return;
    uint64_t elapsed = now >= OV.current.startedMs ? (now - OV.current.startedMs) : 0;
    uint64_t left = OV.current.endMs - now;

    const float headerSize = 14.0f * std::max(1.0f, floorf(u * 3.0f / 4.0f));
    const float titleSize = 14.0f * u;
    const float subSize = headerSize;
    const float padX = 10.0f * u;
    const float padY = 8.0f * u;
    const bool notice = OV.current.kind == ToastKind::Notice;
    const float badgeSz = notice ? 0.0f : 32.0f * u;
    const float gap = notice ? 0.0f : 8.0f * u;
    const float glow = 8.0f * u;

    const char* headerText;
    const char* titleText = OV.current.title.c_str();
    char subBuf[128] = "";
    if (notice) {
        headerText = OV.current.title.c_str();
        titleText = OV.current.subtitle.c_str();
    } else if (OV.current.kind == ToastKind::GameCompleted) {
        headerText = tr("All achievements unlocked");
        snprintf(subBuf, sizeof subBuf, "%s", OV.current.subtitle.c_str());
    } else {
        headerText = tr("Achievement unlocked");
        if (OV.current.points > 0) {
            snprintf(subBuf, sizeof subBuf, tr("%u pts (casual)"), (unsigned)OV.current.points);
        } else {
            snprintf(subBuf, sizeof subBuf, "%s", tr("Casual mode"));
        }
    }

    const float maxBoxW = std::max(120.0f * u, std::min(252.0f * u, (picR - picL) - (glow + 8.0f * u) * 2.0f));
    const float maxTextW = std::max(60.0f * u, maxBoxW - padX * 2.0f - badgeSz - gap);

    ImVec2 hdrDim = font->CalcTextSizeA(headerSize, FLT_MAX, maxTextW, headerText);
    ImVec2 titleDim = font->CalcTextSizeA(titleSize, FLT_MAX, maxTextW, titleText);
    if (notice) {
        titleDim.y = std::min(titleDim.y, titleSize * 4.0f);
    } else if (titleDim.y > titleSize * 2.3f) {
        titleDim.y = titleSize * 2.2f;
    }
    ImVec2 subDim = notice ? ImVec2(0, 0) : font->CalcTextSizeA(subSize, FLT_MAX, maxTextW, subBuf);

    float textW = std::min(maxTextW, std::max({hdrDim.x, titleDim.x, subDim.x}));
    float textH = hdrDim.y + titleDim.y + subDim.y + 6.0f * u;

    float boxW = ceilf((padX * 2.0f + badgeSz + gap + textW) / u) * u;
    boxW = std::min(boxW, ceilf(maxBoxW / u) * u);
    float boxH = ceilf((padY * 2.0f + std::max(badgeSz, textH)) / u) * u;

    // Anchor at top-right of visible picture (clear of top-left presentNotice & performance panel).
    float x = floorf((picR - glow - 6.0f * u - boxW) / u) * u;
    if (x < picL + glow) x = floorf((picL + glow) / u) * u;
    float y = floorf((picT + glow + 6.0f * u) / u) * u;

    for (int pass = 0; pass < 8; pass++) {
        float ct = 0, cb = 0;
        if (!overlapsTouch(x - glow, y - glow, x + boxW + glow, y + boxH + glow, controls, count, ct, cb)) break;
        y = ceilf((cb + glow + 4.0f * u) / u) * u;
    }
    if (y + boxH + glow > picB) {
        y = floorf((picB - glow - boxH) / u) * u;
    }
    if (y < picT + glow) y = floorf((picT + glow) / u) * u;

    // Signature Xenogears box expansion (32 game px per 1/60 s), plus smooth fade-out.
    const float whole = std::max(boxW, boxH);
    const float frameIdx = floorf(float(elapsed) * 60.0f / 1000.0f);
    const float openSteps = ceilf(whole / (32.0f * u));
    const float k = (frameIdx + 1.0f) * 32.0f * u;
    const bool showContents = frameIdx >= openSteps + 1.0f;
    const float opacity = left < kToastFadeOutMs ? std::max(0.0f, float(left) / float(kToastFadeOutMs)) : 1.0f;

    ImVec2 boxMin(x, y);
    ImVec2 boxMax(x + boxW, y + boxH);
    ImVec2 a = boxMin, b = boxMax;
    if (k < boxW || k < boxH) {
        ImVec2 c(x + boxW * 0.5f, y + boxH * 0.5f);
        float hw = floorf(std::min(boxW, k) * 0.5f / u) * u;
        float hh = floorf(std::min(boxH, k) * 0.5f / u) * u;
        a = ImVec2(floorf(c.x / u) * u - hw, floorf(c.y / u) * u - hh);
        b = ImVec2(a.x + hw * 2.0f, a.y + hh * 2.0f);
    }

    int firstVtx = dl->VtxBuffer.Size;
    skin::box(dl, a, b);
    if (showContents) {
        ImVec2 badgeMin(x + padX, y + floorf((boxH - badgeSz) * 0.5f / u) * u);
        ImVec2 badgeMax(badgeMin.x + badgeSz, badgeMin.y + badgeSz);
        if (!notice) {
            ImTextureData* tex = badgeTextureFor(OV.current.badgeKey, OV.current.badgeUrl, true);
            drawBadgeThumb(dl, badgeMin, badgeMax, u, tex, true);
        }

        float tx = floorf((badgeMax.x + gap) / u) * u;
        float ty = floorf((y + padY) / u) * u;
        float wrapW = std::max(32.0f * u, boxMax.x - padX - tx);
        dl->AddText(font, headerSize, ImVec2(tx, ty), ImGui::GetColorU32(skin::textWarning), headerText, nullptr,
                    wrapW);
        ty = floorf((ty + hdrDim.y + u) / u) * u;
        dl->PushClipRect(ImVec2(tx, ty), ImVec2(boxMax.x - padX, ty + titleDim.y + u), true);
        dl->AddText(font, titleSize, ImVec2(tx, ty), IM_COL32_WHITE, titleText, nullptr, wrapW);
        dl->PopClipRect();
        ty = floorf((ty + titleDim.y + 2.0f * u) / u) * u;
        dl->AddText(font, subSize, ImVec2(tx, ty), IM_COL32_WHITE, subBuf, nullptr, wrapW);
    }
    fadeVertices(dl, firstVtx, opacity);
}

void drawBottomIndicators(ImDrawList* dl, ImFont* font, float u, float picL, float picT, float picR, float picB,
                          const TouchControl* controls, int count) {
    const float glow = 8.0f * u;
    float rightEdge = floorf((picR - glow - 6.0f * u) / u) * u;
    float bottomEdge = floorf((picB - glow - 6.0f * u) / u) * u;

    if (OV.progress.active) {
        const float badgeSz = 22.0f * u;
        const float padX = 7.0f * u, padY = 5.0f * u, gap = 6.0f * u;
        const float fontSize = 14.0f * std::max(1.0f, floorf(u * 3.0f / 4.0f));
        const float barH = 6.0f * u;
        const char* prog = OV.progress.progress.empty() ? "0%" : OV.progress.progress.c_str();
        ImVec2 pDim = font->CalcTextSizeA(fontSize, FLT_MAX, 120.0f * u, prog);
        float textColW = std::max(48.0f * u, pDim.x);
        float boxW = ceilf((padX * 2.0f + badgeSz + gap + textColW) / u) * u;
        float boxH = ceilf((padY * 2.0f + std::max(badgeSz, pDim.y + barH + 3.0f * u)) / u) * u;

        float x = std::max(picL + glow, floorf((rightEdge - boxW) / u) * u);
        float y = floorf((bottomEdge - boxH) / u) * u;
        for (int pass = 0; pass < 8; pass++) {
            float ct = 0, cb = 0;
            if (!overlapsTouch(x - glow, y - glow, x + boxW + glow, y + boxH + glow, controls, count, ct, cb)) break;
            y = floorf((ct - glow - 4.0f * u - boxH) / u) * u;
        }
        if (y >= picT + glow) {
            skin::box(dl, ImVec2(x, y), ImVec2(x + boxW, y + boxH));
            ImVec2 bMin(x + padX, y + floorf((boxH - badgeSz) * 0.5f / u) * u);
            ImVec2 bMax(bMin.x + badgeSz, bMin.y + badgeSz);
            ImTextureData* tex = badgeTextureFor(OV.progress.badgeKey, OV.progress.badgeUrl, true);
            drawBadgeThumb(dl, bMin, bMax, u, tex, false);

            float tx = floorf((bMax.x + gap) / u) * u;
            float ty = floorf((y + padY) / u) * u;
            dl->AddText(font, fontSize, ImVec2(tx, ty), IM_COL32_WHITE, prog);
            float barY = floorf((ty + pDim.y + 2.0f * u) / u) * u;
            float frac = std::clamp(OV.progress.percent / 100.0f, 0.0f, 1.0f);
            drawGameProgressBar(dl, tx, barY, textColW, barH, u, frac);
            bottomEdge = y - glow * 2.0f - 4.0f * u;
        }
    }

    if (!OV.challenges.empty()) {
        const float badgeSz = 22.0f * u;
        const float pad = 5.0f * u;
        const float gap = 4.0f * u;
        const int n = (int)OV.challenges.size();
        float boxW = ceilf((pad * 2.0f + n * badgeSz + (n - 1) * gap) / u) * u;
        float boxH = ceilf((pad * 2.0f + badgeSz) / u) * u;
        float x = std::max(picL + glow, floorf((rightEdge - boxW) / u) * u);
        float y = floorf((bottomEdge - boxH) / u) * u;
        for (int pass = 0; pass < 8; pass++) {
            float ct = 0, cb = 0;
            if (!overlapsTouch(x - glow, y - glow, x + boxW + glow, y + boxH + glow, controls, count, ct, cb)) break;
            y = floorf((ct - glow - 4.0f * u - boxH) / u) * u;
        }
        if (y >= picT + glow) {
            skin::box(dl, ImVec2(x, y), ImVec2(x + boxW, y + boxH));
            for (int i = 0; i < n; i++) {
                const ChallengeIndicator& ch = OV.challenges[i];
                ImVec2 bMin(x + pad + i * (badgeSz + gap), y + pad);
                ImVec2 bMax(bMin.x + badgeSz, bMin.y + badgeSz);
                ImTextureData* tex = badgeTextureFor(ch.badgeKey, ch.badgeUrl, true);
                drawBadgeThumb(dl, bMin, bMax, u, tex, true);
            }
        }
    }
}

/* ---- Achievements list modal (F1 > System > Achievements > View achievements) ---- */

struct ListCache {
    std::vector<AchievementsEntry> entries;
    int lastRefreshFrame = -1000;
    uint32_t lastUnlocked = 0;
    int lastPending = -1;
} LC;

enum class DisplayBucket { Unsynced = 0, InProgress = 1, Unlocked = 2, Locked = 3, Unsupported = 4, Count = 5 };

DisplayBucket classifyEntry(const AchievementsEntry& e) {
    if (e.bucket == ACHIEVEMENTS_BUCKET_UNSYNCED) return DisplayBucket::Unsynced;
    if (e.bucket == ACHIEVEMENTS_BUCKET_UNSUPPORTED) return DisplayBucket::Unsupported;
    if (e.bucket == ACHIEVEMENTS_BUCKET_UNLOCKED || e.bucket == ACHIEVEMENTS_BUCKET_RECENT || e.unlocked != 0) {
        return DisplayBucket::Unlocked;
    }
    if (e.bucket == ACHIEVEMENTS_BUCKET_CHALLENGE || e.bucket == ACHIEVEMENTS_BUCKET_ALMOST ||
        (e.measuredProgress[0] != '\0' && e.measuredPercent > 0.0f)) {
        return DisplayBucket::InProgress;
    }
    return DisplayBucket::Locked;
}

const char* bucketHeading(DisplayBucket b) {
    switch (b) {
    case DisplayBucket::Unsynced:
        return N_("Unsynced");
    case DisplayBucket::InProgress:
        return N_("In progress");
    case DisplayBucket::Unlocked:
        return N_("Unlocked");
    case DisplayBucket::Locked:
        return N_("Locked");
    case DisplayBucket::Unsupported:
        return N_("Not supported");
    default:
        return N_("Locked");
    }
}

void formatUnlockDate(int64_t ts, char* out, size_t cap) {
    if (out == nullptr || cap == 0) return;
    out[0] = '\0';
    if (ts <= 0) return;
    time_t t = (time_t)ts;
    struct tm localTm;
    memset(&localTm, 0, sizeof localTm);
#ifdef _WIN32
    if (localtime_s(&localTm, &t) != 0) return;
#else
    if (localtime_r(&t, &localTm) == nullptr) return;
#endif
    strftime(out, cap, "%Y-%m-%d %H:%M", &localTm);
}

void refreshListCache(const AchievementsSummary& sum, int pendingUnlocks, bool force) {
    int frame = ImGui::GetFrameCount();
    if (!force && !OV.listDirty && sum.unlocked == LC.lastUnlocked && pendingUnlocks == LC.lastPending &&
        frame - LC.lastRefreshFrame < 30) {
        return;
    }
    LC.entries.clear();
    AchievementsEntry* raw = nullptr;
    int count = achievementsList(&raw);
    if (count > 0 && raw != nullptr) {
        LC.entries.assign(raw, raw + count);
    }
    achievementsFreeList(raw);
    LC.lastRefreshFrame = frame;
    LC.lastUnlocked = sum.unlocked;
    LC.lastPending = pendingUnlocks;
    OV.listDirty = false;
}

bool beginSignInModal() {
    float u = skin::unit();
    if (u <= 0.0f) u = 1.0f;
    nextModal();
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const float maxW = std::max(80.0f, display.x - 16.0f * u);
    const float w = std::min(360.0f * u, std::max(160.0f * u, std::min(maxW, display.x - 24.0f * u)));
    const float maxH = std::max(80.0f, display.y - 16.0f * u);
    // Keep the sign-in form above the Android on-screen keyboard in landscape so
    // the password field and Sign in button stay visible while typing.
    SDL_Window* win = menu::window();
    bool keyboardUp = win != nullptr && SDL_ScreenKeyboardShown(win);
#ifdef __ANDROID__
    keyboardUp = keyboardUp || ImGui::GetIO().WantTextInput;
#endif
    if (keyboardUp) {
        ImGui::SetNextWindowPos(ImVec2(display.x * 0.5f, std::max(8.0f * u, display.y * 0.06f)), ImGuiCond_Always,
                                ImVec2(0.5f, 0.0f));
    }
    ImGui::SetNextWindowSizeConstraints(ImVec2(w, 0.0f), ImVec2(w, maxH));
    bool open = ImGui::BeginPopupModal("##achievements-signin", nullptr,
                                       ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                           ImGuiWindowFlags_NoTitleBar);
    modalStyleEnd();
    if (open) {
        skin::frameWindow(true);
        skin::focusWindow();
    }
    return open;
}

void drawSignInModal(bool busy, bool inSetup) {
    if (openSignInPopup) {
        ImGui::OpenPopup("##achievements-signin");
        openSignInPopup = false;
    }
    bool open = beginSignInModal();
    signInOpenNow = open;
    if (!open) return;

    float u = skin::unit();
    if (u <= 0.0f) u = 1.0f;

    textLines("Sign in to RetroAchievements");
    ImGui::Spacing();

    // Starting immediately can hand off to a different engine. Give the
    // sign-in a chance to save the key before leaving, with Cancel available.
    if (setupSignInPending) {
        if (busy) {
            textLines("Signing in...");
            if (ImGui::Button(tr("Cancel##ach")) || ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
                achievementsShutdown();
                sfx::play(sfx::BACK);
            } else {
                ImGui::EndPopup();
                return;
            }
        }
        setupSignInPending = signInOpenNow = false;
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }

    auto styledInput = [&](const char* id, char* buf, size_t cap, ImGuiInputTextFlags flags,
                           menu::TextInputKind kind) {
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, std::max(1.0f, floorf(u)));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.0f, 0.0f, 0.04f, 0.42f));
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0.0f, 0.0f, 0.06f, 0.52f));
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(0.0f, 0.0f, 0.08f, 0.62f));
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.75f, 0.75f, 0.85f, 0.55f));
        ImGui::SetNextItemWidth(-1.0f);
        bool enter = ImGui::InputText(id, buf, cap, flags);
        if (ImGui::IsItemActive()) menu::requestTextInputKind(kind);
        ImGui::PopStyleColor(4);
        ImGui::PopStyleVar();
        return enter;
    };

    ImGui::TextUnformatted(tr("User name"));
    if (ImGui::IsWindowAppearing()) ImGui::SetItemDefaultFocus();
    bool userEnter = styledInput("##ach_user", userBuf, sizeof userBuf, ImGuiInputTextFlags_EnterReturnsTrue,
                                 menu::TextInputKind::Username);

    ImGui::Spacing();
    ImGui::TextUnformatted(tr("Password"));
    if (userEnter && passBuf[0] == '\0') ImGui::SetKeyboardFocusHere();
    bool passEnter = styledInput("##ach_pass", passBuf, sizeof passBuf,
                                 ImGuiInputTextFlags_Password | ImGuiInputTextFlags_EnterReturnsTrue,
                                 menu::TextInputKind::Password);

    ImGui::Spacing();
    textLines("Your password goes to retroachievements.org once and is not kept. The game keeps a sign-in key on "
              "this device until you sign out.");
    ImGui::Spacing();

    bool submit = passEnter || (userEnter && passBuf[0] != '\0');
    bool canSubmit = !busy && userBuf[0] != '\0' && passBuf[0] != '\0';
    ImGui::BeginDisabled(!canSubmit);
    bool clickedSubmit = ImGui::Button(tr("Sign in##go"));
    ImGui::EndDisabled();
    if ((clickedSubmit || (submit && canSubmit)) && canSubmit) {
        setupSignInPending = achievementsSignIn(userBuf, passBuf) && inSetup;
        scrubBytes(passBuf, sizeof passBuf);
        sfx::play(sfx::CHOOSE);
        ImGui::ClearActiveID();
        if (!setupSignInPending) {
            signInOpenNow = false;
            ImGui::CloseCurrentPopup();
        }
    }

    sameLineFor("Cancel##ach");
    bool cancel = ImGui::Button(tr("Cancel##ach"));
    if (cancel || ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
        ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
        scrubBytes(passBuf, sizeof passBuf);
        sfx::play(sfx::BACK);
        ImGui::ClearActiveID();
        signInOpenNow = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void drawAchievementsListModal(const AchievementsStatus& st) {
    if (openListPopup) {
        ImGui::OpenPopup("##achievements-list");
        openListPopup = false;
        OV.listDirty = true;
    }
    float u = skin::unit();
    if (u <= 0.0f) u = 1.0f;
    ImVec2 display = ImGui::GetIO().DisplaySize;
    float maxW = std::max(80.0f, display.x - 16.0f * u);
    float maxH = std::max(80.0f, display.y - 16.0f * u);
    ImVec2 size(std::min(460.0f * u, std::min(maxW, std::max(160.0f * u, display.x - 24.0f * u))),
                std::min(290.0f * u, std::min(maxH, std::max(120.0f * u, display.y - 24.0f * u))));
    ImVec2 at(floorf((display.x - size.x) * 0.5f), floorf((display.y - size.y) * 0.5f));
    ImGui::SetNextWindowPos(at, ImGuiCond_Always);
    ImGui::SetNextWindowSize(size, ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f * u, 10.0f * u));
    bool open = ImGui::BeginPopupModal("##achievements-list", nullptr,
                                       ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                           ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleVar();
    listOpenNow = open;
    if (!open) return;

    skin::frameWindow(true);
    ImDrawList* winDl = ImGui::GetWindowDrawList();

    AchievementsSummary sum;
    bool hasGame = achievementsSummary(&sum) != 0;
    if (hasGame) {
        refreshListCache(sum, st.pendingUnlocks, ImGui::IsWindowAppearing());
    } else {
        LC.entries.clear();
    }

    // Header: title + Casual mode on line 1, counts + points + disc + sync status on line 2.
    {
        const char* title = tr("Achievements");
        const char* mode = tr("Casual mode");
        float modeW = ImGui::CalcTextSize(mode).x;
        ImGui::TextUnformatted(title);
        float rightX = ImGui::GetWindowContentRegionMax().x - modeW;
        if (rightX > ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + 8.0f * u) {
            ImGui::SameLine(rightX);
        } else {
            ImGui::SameLine();
        }
        ImGui::PushStyleColor(ImGuiCol_Text, skin::textWarning);
        ImGui::TextUnformatted(mode);
        ImGui::PopStyleColor();
    }

    if (hasGame) {
        char summaryLine[256];
        char counts[96], pts[96], discBuf[48] = "";
        snprintf(counts, sizeof counts, tr("%d / %d unlocked"), (int)sum.unlocked, (int)sum.coreTotal);
        snprintf(pts, sizeof pts, tr("%u / %u pts"), (unsigned)sum.pointsUnlocked, (unsigned)sum.pointsTotal);
        if (cdSwapOtherNumber != nullptr) {
            int other = cdSwapOtherNumber();
            if (other == 1 || other == 2) {
                snprintf(discBuf, sizeof discBuf, tr("Disc %d"), 3 - other);
            }
        }
        if (discBuf[0] != '\0') {
            snprintf(summaryLine, sizeof summaryLine, "%s  |  %s  |  %s", counts, pts, discBuf);
        } else {
            snprintf(summaryLine, sizeof summaryLine, "%s  |  %s", counts, pts);
        }
        wrappedText("%s", summaryLine);
        if (st.pendingUnlocks > 0) {
            ImGui::PushStyleColor(ImGuiCol_Text, skin::textWarning);
            wrappedText(tr("%d waiting to sync"), st.pendingUnlocks);
            ImGui::PopStyleColor();
        }
        if (achievementsStandingStill()) {
            colouredText(skin::textDimmed, tr("Achievements pause while you play an extra mode or online."));
        }
    }

    // Divider below header (snapped to game pixel grid, using the menu skin's separator colour).
    {
        float g = std::max(1.0f, floorf(u));
        ImVec2 p = ImGui::GetCursorScreenPos();
        float availW = ImGui::GetContentRegionAvail().x;
        float lineY = floorf((p.y + 2.0f * u) / g) * g;
        winDl->AddRectFilled(ImVec2(floorf(p.x / g) * g, lineY), ImVec2(floorf((p.x + availW) / g) * g, lineY + g),
                             ImGui::GetColorU32(ImGuiCol_Separator));
        ImGui::Dummy(ImVec2(0.0f, 6.0f * u));
    }

    // Reserve footer height for Back button.
    float footerH = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y * 2.0f + 2.0f * u;
    float listH = std::max(48.0f * u, ImGui::GetContentRegionAvail().y - footerH);
    float fullAvailW = ImGui::GetContentRegionAvail().x;
    float scrollbarReserve = 11.0f * u;
    ImVec2 listOrigin = ImGui::GetCursorScreenPos();

    ImGui::BeginChild("##ach_scroll", ImVec2(std::max(80.0f * u, fullAvailW - scrollbarReserve), listH),
                      ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar);
    skin::focusWindow();
    ImGuiWindow* scrollWin = ImGui::GetCurrentWindow();
    if (ImGui::IsWindowAppearing()) scrollWin->Scroll.y = 0.0f;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* font = ImGui::GetFont();
    float g = std::max(1.0f, floorf(u));
    float fontSize = ImGui::GetFontSize();
    float rowAvailW = std::max(80.0f * u, ImGui::GetContentRegionAvail().x - 2.0f * u);
    bool focusFirst = ImGui::IsWindowAppearing();

    if (!hasGame || LC.entries.empty()) {
        colouredText(skin::textDimmed, tr("No achievements in this set."));
    } else {
        std::vector<const AchievementsEntry*> groups[(int)DisplayBucket::Count];
        for (const AchievementsEntry& e : LC.entries) {
            if (e.bucket == ACHIEVEMENTS_BUCKET_NOTICE) {
                // Keep messages scrollable without a badge, score, timestamp or selectable row.
                colouredText(skin::textWarning, e.title);
                if (e.description[0] != '\0') wrappedText("%s", e.description);
                ImGui::Spacing();
                continue;
            }
            groups[(int)classifyEntry(e)].push_back(&e);
        }

        for (int b = 0; b < (int)DisplayBucket::Count; b++) {
            const auto& vec = groups[b];
            if (vec.empty()) continue;

            DisplayBucket bucket = static_cast<DisplayBucket>(b);
            ImVec4 hdrCol = bucket == DisplayBucket::Unlocked     ? skin::textGood
                            : bucket == DisplayBucket::Unsynced   ? skin::textWarning
                            : bucket == DisplayBucket::InProgress ? skin::textWarning
                                                                  : skin::textDimmed;
            char hdr[128];
            snprintf(hdr, sizeof hdr, "%s (%d)", tr(bucketHeading(bucket)), (int)vec.size());
            ImVec2 hdrPos = ImGui::GetCursorScreenPos();
            ImGui::PushStyleColor(ImGuiCol_Text, hdrCol);
            wrappedText("%s", hdr);
            ImGui::PopStyleColor();
            float hdrTextW = ImGui::CalcTextSize(hdr).x;
            float ruleX0 = floorf((hdrPos.x + hdrTextW + 6.0f * u) / g) * g;
            float ruleX1 = floorf((hdrPos.x + rowAvailW) / g) * g;
            if (ruleX1 > ruleX0 + 8.0f * g) {
                float ruleY = floorf((hdrPos.y + fontSize * 0.5f) / g) * g;
                dl->AddRectFilled(ImVec2(ruleX0, ruleY), ImVec2(ruleX1, ruleY + g),
                                  ImGui::GetColorU32(ImGuiCol_Separator));
            }

            const float pointerGutter = 14.0f * u;
            const float badgeSz = floorf(std::max(26.0f * u, fontSize * 2.0f) / g) * g;
            const float padY = 4.0f * u, gapX = 7.0f * u;

            for (size_t idx = 0; idx < vec.size(); idx++) {
                const AchievementsEntry& e = *vec[idx];
                bool isUnlocked = bucket == DisplayBucket::Unlocked || bucket == DisplayBucket::Unsynced;

                char ptsBuf[32];
                snprintf(ptsBuf, sizeof ptsBuf, tr("%u pts"), (unsigned)e.points);
                float ptsW = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, ptsBuf).x;

                float textColW = std::max(64.0f * u, rowAvailW - pointerGutter - badgeSz - gapX - 4.0f * u);
                float titleMaxW = std::max(40.0f * u, textColW - ptsW - 8.0f * u);

                const char* titleStr = e.title[0] != '\0' ? e.title : "-";
                const char* descStr = e.description;

                ImVec2 titleSz = font->CalcTextSizeA(fontSize, FLT_MAX, titleMaxW, titleStr);
                ImVec2 descSz =
                    descStr[0] != '\0' ? font->CalcTextSizeA(fontSize, FLT_MAX, textColW, descStr) : ImVec2(0, 0);

                char statusBuf[128] = "";
                ImVec4 statusCol = skin::textDimmed;
                bool showBar = false;
                if (bucket == DisplayBucket::Unsynced) {
                    snprintf(statusBuf, sizeof statusBuf, "%s", tr("Waiting to sync"));
                    statusCol = skin::textWarning;
                } else if (bucket == DisplayBucket::Unsupported) {
                    snprintf(statusBuf, sizeof statusBuf, "%s", tr("Not available in this port yet"));
                    statusCol = skin::textDimmed;
                } else if (bucket == DisplayBucket::Unlocked) {
                    char dateBuf[32];
                    formatUnlockDate(e.unlockTime, dateBuf, sizeof dateBuf);
                    if (dateBuf[0] != '\0') {
                        snprintf(statusBuf, sizeof statusBuf, tr("Unlocked %s"), dateBuf);
                    } else {
                        snprintf(statusBuf, sizeof statusBuf, "%s", tr("Unlocked"));
                    }
                    statusCol = skin::textGood;
                } else if (e.measuredProgress[0] != '\0') {
                    snprintf(statusBuf, sizeof statusBuf, "%s", e.measuredProgress);
                    statusCol = skin::textWarning;
                    showBar = true;
                } else {
                    snprintf(statusBuf, sizeof statusBuf, "%s", tr("Locked"));
                    statusCol = skin::textDimmed;
                }

                ImVec2 statusSz = font->CalcTextSizeA(fontSize, FLT_MAX, textColW, statusBuf);
                float contentH = titleSz.y + (descSz.y > 0.0f ? descSz.y + 2.0f * u : 0.0f) + statusSz.y + 3.0f * u;
                float rowH = ceilf((padY * 2.0f + std::max(badgeSz, contentH)) / g) * g;

                ImGui::PushID((int)e.id);
                ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0, 0, 0, 0));
                ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0, 0, 0, 0));
                ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0, 0, 0, 0));
                (void)ImGui::Selectable("##ach_row", false, ImGuiSelectableFlags_None, ImVec2(rowAvailW, rowH));
                ImGui::PopStyleColor(3);
                if (focusFirst) {
                    ImGui::SetItemDefaultFocus();
                    ImGui::FocusItem();
                    focusFirst = false;
                }
                bool focused = ImGui::IsItemFocused();
                bool hovered = ImGui::IsItemHovered();
                bool hot = focused || hovered;
                ImVec2 rMin = ImGui::GetItemRectMin();
                ImVec2 rMax = ImGui::GetItemRectMax();

                if (focused) {
                    // Place the game's animated red pointer cleanly inside the row's left gutter.
                    skin::pointerRow(scrollWin, rMin.x + pointerGutter, rMin.y, rMax.y);
                }

                bool visible = ImGui::IsRectVisible(rMin, rMax);
                if (visible) {
                    if (focused) {
                        skin::selection(dl, ImVec2(rMin.x + pointerGutter - 2.0f * u, rMin.y),
                                        ImVec2(rMax.x, rMax.y));
                    }

                    // Choose unlocked or locked badge cache key & URL.
                    std::string bKey;
                    std::string bUrl;
                    if (e.badgeName[0] != '\0') {
                        if (isUnlocked || e.badgeLockedUrl[0] == '\0') {
                            bKey = e.badgeName;
                            bUrl = e.badgeUrl;
                        } else {
                            bKey = std::string(e.badgeName) + "_lock";
                            bUrl = e.badgeLockedUrl;
                        }
                    }
                    ImTextureData* tex = badgeTextureFor(bKey, bUrl, true);
                    ImVec2 bMin(floorf((rMin.x + pointerGutter) / g) * g,
                                floorf((rMin.y + (rowH - badgeSz) * 0.5f) / g) * g);
                    ImVec2 bMax(bMin.x + badgeSz, bMin.y + badgeSz);
                    drawBadgeThumb(dl, bMin, bMax, u, tex, isUnlocked);

                    float tx = floorf((bMax.x + gapX) / g) * g;
                    float ty = floorf((rMin.y + padY) / g) * g;
                    ImFont* titleFont = font;
                    ImU32 titleCol = bucket == DisplayBucket::Unsupported ? ImGui::GetColorU32(skin::textDimmed)
                                                                          : IM_COL32_WHITE;
                    if (hot && bucket != DisplayBucket::Unsupported) {
                        skin::pushOptionText(true);
                        titleFont = ImGui::GetFont();
                        titleCol = ImGui::GetColorU32(ImGuiCol_Text);
                        skin::popOptionText();
                    }
                    ImU32 ptsCol = isUnlocked ? ImGui::GetColorU32(skin::textWarning)
                                              : IM_COL32(188, 188, 206, 255);
                    dl->AddText(titleFont, fontSize, ImVec2(tx, ty), titleCol, titleStr, nullptr, titleMaxW);
                    dl->AddText(font, fontSize, ImVec2(floorf((rMax.x - 4.0f * u - ptsW) / g) * g, ty), ptsCol, ptsBuf);
                    ty = floorf((ty + titleSz.y + 2.0f * u) / g) * g;

                    if (descStr[0] != '\0') {
                        ImU32 descCol = bucket == DisplayBucket::Unsupported ? ImGui::GetColorU32(skin::textDimmed)
                                                                             : IM_COL32(216, 216, 228, 255);
                        dl->AddText(font, fontSize, ImVec2(tx, ty), descCol, descStr, nullptr, textColW);
                        ty = floorf((ty + descSz.y + 2.0f * u) / g) * g;
                    }

                    dl->AddText(font, fontSize, ImVec2(tx, ty), ImGui::GetColorU32(statusCol), statusBuf, nullptr,
                                textColW);
                    if (showBar) {
                        float barX = floorf((tx + statusSz.x + 8.0f * u) / g) * g;
                        float barW = std::min(72.0f * u, rMax.x - 4.0f * u - barX);
                        if (barW >= 18.0f * g) {
                            float barH = 6.0f * g;
                            float barY = floorf((ty + (statusSz.y - barH) * 0.5f) / g) * g;
                            float frac = std::clamp(e.measuredPercent / 100.0f, 0.0f, 1.0f);
                            drawGameProgressBar(dl, barX, barY, barW, barH, u, frac);
                        }
                    }

                    if (idx + 1 < vec.size()) {
                        float divY = floorf((rMax.y - g) / g) * g;
                        dl->AddRectFilled(ImVec2(floorf((rMin.x + pointerGutter) / g) * g, divY),
                                          ImVec2(floorf(rMax.x / g) * g, divY + g),
                                          ImGui::GetColorU32(ImGuiCol_TableBorderLight));
                    }
                }
                ImGui::PopID();
            }
            ImGui::Spacing();
        }
    }

    // Explicit page/stick/wheel scrolling so keyboard, gamepad, and mouse all feel effortless.
    float maxScroll = scrollWin->ScrollMax.y;
    if (maxScroll > 0.5f) {
        float cur = scrollWin->Scroll.y;
        float next = cur;
        float page = std::max(32.0f * u, listH - 24.0f * u);
        if (ImGui::IsKeyPressed(ImGuiKey_PageDown, true) || ImGui::IsKeyPressed(ImGuiKey_GamepadR1, true)) {
            next += page;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_PageUp, true) || ImGui::IsKeyPressed(ImGuiKey_GamepadL1, true)) {
            next -= page;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Home, false)) next = 0.0f;
        if (ImGui::IsKeyPressed(ImGuiKey_End, false)) next = maxScroll;
        float rDown = ImGui::GetKeyData(ImGuiKey_GamepadRStickDown)->AnalogValue;
        float rUp = ImGui::GetKeyData(ImGuiKey_GamepadRStickUp)->AnalogValue;
        if (rDown > 0.2f) next += rDown * 6.0f * u;
        if (rUp > 0.2f) next -= rUp * 6.0f * u;
        ImGuiIO& io = ImGui::GetIO();
        if (io.MouseWheel != 0.0f) {
            next -= io.MouseWheel * 32.0f * u;
        }
        next = std::clamp(next, 0.0f, maxScroll);
        if (fabsf(next - cur) > 0.1f) {
            ImGui::SetScrollY(next);
        }
    }

    float curScroll = scrollWin->Scroll.y;
    ImGui::EndChild();

    // Game-style scrollbar along the list's right edge.
    if (maxScroll > 0.5f) {
        float trackH = listH;
        float inner = std::max(8.0f * u, trackH - 16.0f * u);
        float shown = listH / (listH + maxScroll);
        float thumbH = floorf(std::max(8.0f * u, inner * shown) / u) * u;
        float thumbY = floorf((inner - thumbH) * (curScroll / maxScroll) / u) * u;
        skin::scrollBar(winDl, ImVec2(listOrigin.x + fullAvailW - 8.0f * u, listOrigin.y), trackH, thumbY, thumbH);
    }

    ImGui::Spacing();
    bool close = ImGui::Button(tr("Back")) || ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                 ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false);
    if (close) {
        sfx::play(sfx::BACK);
        listOpenNow = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void clearSessionOverlay() {
    OV.disconnected = false;
    if (OV.current.kind == ToastKind::Notice) OV.current = {};
    OV.queue.erase(std::remove_if(OV.queue.begin(), OV.queue.end(),
                                  [](const ToastItem& item) { return item.kind == ToastKind::Notice; }),
                   OV.queue.end());
    OV.progress = {};
    OV.challenges.clear();
    OV.listDirty = true;
    updateKeepAlive();
}

void closeAchievementPopups() {
    openSignInPopup = false;
    signInOpenNow = false;
    setupSignInPending = false;
    openListPopup = false;
    listOpenNow = false;
    if (GImGui != nullptr) {
        const auto& popups = GImGui->OpenPopupStack;
        for (int i = 0; i < popups.Size; i++) {
            const ImGuiWindow* box = popups[i].Window;
            if (box != nullptr &&
                (strcmp(box->Name, "##achievements-signin") == 0 || strcmp(box->Name, "##achievements-list") == 0)) {
                ImGui::ClosePopupToLevel(i, true);
                break;
            }
        }
    }
}

} // namespace

void achievementsMenuOpened() {
    scrubBytes(passBuf, sizeof passBuf);
    closeAchievementPopups();
    OV.listDirty = true;
}

void achievementsMenuClosed() {
    scrubBytes(passBuf, sizeof passBuf);
    closeAchievementPopups();
}

void achievementsVulkanShutdown() {
    for (auto& kv : badgeTextures) {
        ImTextureData* tex = kv.second.tex;
        if (tex != nullptr) {
            if (GImGui != nullptr) {
                ImGui::UnregisterUserTexture(tex);
                ImGui::GetPlatformIO().Textures.find_erase(tex);
            }
            IM_DELETE(tex);
        }
    }
    badgeTextures.clear();
}

bool achievementsOverlayActive() {
    return OV.current.active || !OV.queue.empty() || OV.progress.active || !OV.challenges.empty();
}

bool achievementsOverlayReady(bool menuOpen) {
    if (!achievementsOverlayActive()) return false;
    return advanceToasts(menuOpen);
}

void achievementsOverlayDraw(ImDrawList* dl, int w, int h, const int picture[4], int below,
                             const TouchControl* controls, int count) {
    (void)below;
    if (dl == nullptr || w <= 0 || h <= 0) return;
    if (!OV.current.active && !OV.progress.active && OV.challenges.empty()) return;

    ImFont* font = skin::dialogueFont();
    if (font == nullptr) font = ImGui::GetFont();
    if (font == nullptr) return;

    float oldUnit = skin::unit();
    ImGuiStyle oldStyle = ImGui::GetStyle();
    float u = float(skin::unitFor(w, h));
    if (u <= 0.0f) u = 1.0f;
    skin::setUnit(u);

    float picL = picture != nullptr ? float(std::max(0, picture[0])) : 0.0f;
    float picT = picture != nullptr ? float(std::max(0, picture[1])) : 0.0f;
    float picR = picture != nullptr ? float(std::min(w, picture[0] + picture[2])) : float(w);
    float picB = picture != nullptr ? float(std::min(h, picture[1] + picture[3])) : float(h);
    if (picR - picL < 80.0f * u || picB - picT < 60.0f * u) {
        picL = 0.0f;
        picT = 0.0f;
        picR = float(w);
        picB = float(h);
    }

    const ImGuiPlatformIO& pio = ImGui::GetPlatformIO();
    if (pio.DrawCallback_SetSamplerNearest != nullptr) dl->AddCallback(pio.DrawCallback_SetSamplerNearest, nullptr);

    if (OV.current.active) {
        drawToastOverlay(dl, font, u, picL, picT, picR, picB, controls, count);
    }
    if (OV.progress.active || !OV.challenges.empty()) {
        drawBottomIndicators(dl, font, u, picL, picT, picR, picB, controls, count);
    }

    if (pio.DrawCallback_SetSamplerLinear != nullptr) dl->AddCallback(pio.DrawCallback_SetSamplerLinear, nullptr);
    skin::setUnit(oldUnit);
    ImGui::GetStyle() = oldStyle;
}

void achievementsRows(bool compact) {
    if (!compact) opt::group(N_("Achievements"));

    if (!opt::indexing() && achievementsActive()) {
        ensureEventHandler();
        achievementsPoll();
    }

    char detail[200] = "";
    AchievementsUnavailable unavail = achievementsAvailability(detail, sizeof detail);
    if (unavail == ACHIEVEMENTS_UNAVAIL_AUTOMATED && achievementsActive()) {
        unavail = ACHIEVEMENTS_UNAVAIL_NONE;
    }

    int setting = achievementsSetting();
    bool noSchema = unavail == ACHIEVEMENTS_UNAVAIL_NO_SCHEMA;
    bool noHttp = unavail == ACHIEVEMENTS_UNAVAIL_NO_HTTP;
    bool jpDisc = unavail == ACHIEVEMENTS_UNAVAIL_JP_DISC;
    bool automated = unavail == ACHIEVEMENTS_UNAVAIL_AUTOMATED;
    bool disabled = noSchema || noHttp || jpDisc || automated;

    if (opt::specRow("achievements", disabled, !compact)) {
        setting = achievementsSetting();
        if (noSchema) {
            colouredText(skin::textWarning, tr("Not available in this build."));
        } else if (jpDisc) {
            colouredText(skin::textWarning,
                         tr("RetroAchievements has no achievements for this disc. Start from the original US discs "
                            "to earn them; you can keep your language under Language."));
        } else if (noHttp) {
            colouredText(skin::textWarning, tr("Not available on this system."));
        } else if (achievementsStandingStill()) {
            colouredText(skin::textDimmed, tr("Achievements pause while you play an extra mode or online."));
        }
    }

    if (compact && (!setting || disabled)) return;
    if (opt::row("Account", nullptr, opt::SIMPLE)) {
        AchievementsStatus st;
        achievementsStatus(&st);
        bool busy = st.kind == ACHIEVEMENTS_STATUS_SIGNING_IN || st.kind == ACHIEVEMENTS_STATUS_LOADING_GAME;

        bool showedSignOutHint = false;
        if (disabled) {
            if (noSchema) {
                colouredText(skin::textDimmed, tr("Not available in this build."));
            } else if (jpDisc) {
                colouredText(skin::textDimmed,
                             tr("RetroAchievements has no achievements for this disc. Start from the original US "
                                "discs to earn them; you can keep your language under Language."));
            } else if (noHttp) {
                colouredText(skin::textDimmed, tr("Not available on this system."));
            }
        } else if (setting == 0 || (st.inSetup && st.hasSavedToken && !st.signedIn && !busy)) {
            if (!opt::indexing()) clearSessionOverlay();
            if (st.hasSavedToken) {
                colouredText(skin::textDimmed, tr("A sign-in key is kept on this device until you sign out."));
                if (ImGui::Button(tr("Sign out")) && !opt::indexing()) {
                    achievementsSignOut();
                    scrubBytes(passBuf, sizeof passBuf);
                    clearSessionOverlay();
                }
                hint("Removes the sign-in key from this device. Your account and achievements stay.");
                showedSignOutHint = true;
            } else {
                colouredText(skin::textDimmed, tr("Off"));
            }
        } else if (busy) {
            textLines(st.kind == ACHIEVEMENTS_STATUS_SIGNING_IN ? "Signing in..." : "Loading achievements...");
        } else if (st.signedIn) {
            ImGui::PushStyleColor(ImGuiCol_Text, skin::textGood);
            wrappedText(tr("Signed in as %s."), st.username);
            ImGui::PopStyleColor();
            colouredText(skin::textDimmed, tr("Casual mode"));

            AchievementsSummary sum;
            bool hasGame = achievementsSummary(&sum) != 0;
            if (hasGame) {
                wrappedText(tr("%d of %d achievements (casual)"), (int)sum.unlocked, (int)sum.coreTotal);
                if (sum.unsupported > 0) {
                    ImGui::PushStyleColor(ImGuiCol_Text, skin::textDimmed);
                    wrappedText("%u: %s", (unsigned)sum.unsupported, tr("Not available in this port yet"));
                    ImGui::PopStyleColor();
                }
                if (st.pendingUnlocks > 0) {
                    ImGui::PushStyleColor(ImGuiCol_Text, skin::textWarning);
                    wrappedText(tr("%d waiting to sync"), st.pendingUnlocks);
                    ImGui::PopStyleColor();
                }
            } else if (st.kind == ACHIEVEMENTS_STATUS_ERROR && st.lastError != ACHIEVEMENTS_OK) {
                colouredText(skin::textWarning, tr(errorMessageFor(st.lastError)));
            }

            if (achievementsStandingStill()) {
                colouredText(skin::textDimmed, tr("Achievements pause while you play an extra mode or online."));
            }

            if (hasGame) {
                if (ImGui::Button(tr("View achievements")) && !opt::indexing()) {
                    sfx::play(sfx::CHOOSE);
                    openListPopup = true;
                }
                sameLineFor("Sign out");
            }
            if (ImGui::Button(tr("Sign out")) && !opt::indexing()) {
                achievementsSignOut();
                scrubBytes(passBuf, sizeof passBuf);
                clearSessionOverlay();
            }
            hint("Removes the sign-in key from this device. Your account and achievements stay.");
            showedSignOutHint = true;
        } else {
            if (!opt::indexing()) clearSessionOverlay();
            if (st.kind == ACHIEVEMENTS_STATUS_ERROR && st.lastError != ACHIEVEMENTS_OK) {
                colouredText(skin::textWarning, tr(errorMessageFor(st.lastError)));
            }
            if (ImGui::Button(tr("Sign in")) && !opt::indexing()) {
                scrubBytes(passBuf, sizeof passBuf);
                openSignInPopup = true;
            }
        }

        if (!showedSignOutHint) {
            hint("Your password goes to retroachievements.org once and is not kept. The game keeps a sign-in key on "
                 "this device until you sign out.");
        }

        if (!opt::indexing()) {
            drawSignInModal(busy, st.inSetup);
            drawAchievementsListModal(st);
        }
    }
}

#if XG_TEST_HOOKS
void achievementsSetClockForTest(uint64_t (*fn)()) {
    clockOverride = fn;
}

void achievementsResetUiForTest() {
    achievementsVulkanShutdown();
    OV = {};
    LC = {};
    openSignInPopup = false;
    signInOpenNow = false;
    setupSignInPending = false;
    openListPopup = false;
    listOpenNow = false;
    eventHandlerInstalled = false;
    updateKeepAlive();
}

void achievementsOpenSignInForTest() {
    openSignInPopup = true;
}

bool achievementsSignInOpenForTest() {
    return signInOpenNow;
}

bool achievementsPasswordEmptyForTest() {
    for (char c : passBuf) {
        if (c != '\0') return false;
    }
    return true;
}

void achievementsOpenListForTest() {
    openListPopup = true;
}

bool achievementsListOpenForTest() {
    return listOpenNow;
}

int achievementsToastQueueCountForTest() {
    return (int)OV.queue.size() + (OV.current.active ? 1 : 0);
}

bool achievementsHasProgressForTest() {
    return OV.progress.active;
}

int achievementsChallengeCountForTest() {
    return (int)OV.challenges.size();
}

int achievementsBadgeTextureCountForTest() {
    int count = 0;
    for (const auto& kv : badgeTextures) {
        if (kv.second.tex != nullptr) count++;
    }
    return count;
}

bool achievementsBadgeHasTextureForTest(const char* key) {
    if (key == nullptr) return false;
    auto it = badgeTextures.find(key);
    return it != badgeTextures.end() && it->second.tex != nullptr;
}
#endif

} // namespace menu

extern "C" void uiAchievementsInit(void) {
    menu::ensureEventHandler();
}

extern "C" void uiAchievementsSessionEnded(void) {
    menu::clearSessionOverlay();
}
