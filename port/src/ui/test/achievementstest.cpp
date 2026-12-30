// System > Achievements UI test (ui/achievements.cpp + system/achievements.c + system/settings.c + gpu/pngfast.c):
//   1. Disabled/unavailable states (no schema, JP disc, standing still), settings.ini neutrality,
//      mode-0600 token file, sign-out lifecycle.
//   2. End-to-end UI test against a local 127.0.0.1 fake server (XG_HTTP_LOCAL=1) with a made-up
//      4-achievement set (unlocked, locked with measured progress + challenge, unsynced, unsupported)
//      and a service warning in the reserved ID range,
//      serving a valid synthetic PNG badge + a corrupt-IDAT PNG badge:
//        - Unlock popup queue: opens, renders inside visible picture, avoids touch controls, pauses while
//          menu is open, fades & expires, handles back-to-back unlocks, and plays disc chime.
//        - Progress indicator (SHOW/UPDATE/HIDE), challenge indicator (SHOW/HIDE), DISCONNECTED /
//          RECONNECTED / SERVER_ERROR notices, and GAME_COMPLETED toast.
//        - Achievements progress list modal: summary counts & points, Casual mode, pause note, all
//          non-empty buckets (Unsynced, In progress, Unlocked, Locked, Not supported), measured progress
//          text, unlock timestamp, keyboard/gamepad/wheel scrolling, and clean close.
//        - Badge picture cache: rejects path traversal, caches valid PNG on disk & uploads ImTextureData,
//          handles corrupt PNG without crashing or per-frame retries, and releases every texture on
//          achievementsVulkanShutdown.

#ifdef _WIN32
#include <process.h>
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET Socket;
#define NO_SOCKET INVALID_SOCKET
#define closeSocket closesocket
#define testPid() ((unsigned long)_getpid())
#else
// Match the feature set used by achievements.cpp for FreeBSD libc++.
#if !defined(__FreeBSD__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
typedef int Socket;
#define NO_SOCKET (-1)
#define closeSocket close
#define testPid() ((unsigned long)getpid())
#endif

#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "imgui.h"
#include "imgui_internal.h"
#include "ui/l10n.h"
#include "ui/menu.h"
#include "ui/options.h"
#include "ui/sfx.h"
#include "ui/skin.h"
#include "ui/ui.h"
#include "ui/wrapped.h"

extern "C" {
#include "system/achievements.h"
#include "system/http.h"
#include "system/settings.h"
#include "system/touch.h"
}

static int checks, failures;
#include "test/check.h"

/* ---- Controllable stubs for availability / standing-still / platform hooks ---- */

static int stubJapanese;
static int stubSchemaReady = 1;
static int stubStanding;
static int stubDiscOther = 2; /* 3 - 2 = Disc 1 */
static uint64_t testClockMs = 10000;
static uint64_t keepAliveUntilMs = 0;
static std::vector<std::string> postedNotices;
static int sfxChimes = 0;

static uint64_t fakeClock() { return testClockMs; }

extern "C" int cdDiscIsJapanese(void) { return stubJapanese; }
extern "C" int cdSwapOtherNumber(void) { return stubDiscOther; }
extern "C" int retailMemReady(char* why, size_t size) {
    if (!stubSchemaReady) {
        if (why != nullptr && size > 0) snprintf(why, size, "no schema");
        return 0;
    }
    return 1;
}
extern "C" int stateKept(void) { return stubStanding; }
extern "C" void presentAchievementsUntil(uint64_t untilMs) { keepAliveUntilMs = untilMs; }
extern "C" void presentNotice(const char* fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    postedNotices.emplace_back(buf);
}

/* ---- Capture drawn texts and menu hooks ---- */

static std::vector<std::string> drawnTexts;
static bool lastSpecRowDisabled;
static std::string lastSpecRowKey;
static std::vector<std::string> drawnGroups;
static menu::TextInputKind lastTextInputKind = menu::TextInputKind::Default;

const char* l10nText(const char* english) { return english; }

void wrappedText(const char* fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    drawnTexts.emplace_back(buf);
    ImGui::TextWrapped("%s", buf);
}

namespace skin {
const ImVec4 textDimmed(0.6f, 0.6f, 0.6f, 1.0f);
const ImVec4 textGood(0.4f, 0.9f, 0.4f, 1.0f);
const ImVec4 textWarning(0.95f, 0.8f, 0.3f, 1.0f);
const ImVec4 textHint(0.75f, 0.75f, 0.82f, 1.0f);
static float curUnit = 1.0f;
float unit() { return curUnit; }
void setUnit(float u) { curUnit = u; }
int unitFor(int w, int h) { return std::max(1, std::min(w / 480, h / 300)); }
ImFont* dialogueFont() { return ImGui::GetIO().Fonts->Fonts.Size > 0 ? ImGui::GetIO().Fonts->Fonts[0] : nullptr; }
void box(ImDrawList* dl, ImVec2 a, ImVec2 b) {
    float g = curUnit;
    dl->AddRectFilled(ImVec2(a.x - 8 * g, a.y - 8 * g), ImVec2(b.x + 8 * g, b.y + 8 * g), IM_COL32(200, 200, 220, 255));
    dl->AddRectFilled(a, b, IM_COL32(96, 96, 110, 160));
}
void frameWindow(bool) {}
void focusWindow() {}
void selection(ImDrawList*, ImVec2, ImVec2) {}
void pointerRow(ImGuiWindow*, float, float, float, float) {}
void pushOptionText(bool selected) {
    ImGui::PushStyleColor(ImGuiCol_Text, selected ? ImVec4(1.0f, 0.19f, 1.0f, 1.0f) : ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
}
void popOptionText() { ImGui::PopStyleColor(); }
void scrollBar(ImDrawList* dl, ImVec2 top, float height, float thumbTop, float thumbHeight) {
    dl->AddRectFilled(top, ImVec2(top.x + 8 * curUnit, top.y + height), IM_COL32(80, 80, 90, 200));
    dl->AddRectFilled(ImVec2(top.x, top.y + thumbTop), ImVec2(top.x + 8 * curUnit, top.y + thumbTop + thumbHeight),
                      IM_COL32(200, 60, 60, 255));
}
} // namespace skin

namespace sfx {
void opened() {}
void play(Sound s) {
    if (s == CHOOSE) sfxChimes++;
}
} // namespace sfx

namespace menu {
SDL_Window* window() { return nullptr; }
void requestTextInputKind(TextInputKind kind) { lastTextInputKind = kind; }
void nextModal() {
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(display.x / 2, display.y / 2), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(360, 0), ImVec2(360, display.y - 16));
}
void modalStyleEnd() {}
void textLines(const char* text) {
    drawnTexts.emplace_back(text != nullptr ? text : "");
    ImGui::TextWrapped("%s", text != nullptr ? text : "");
}
void hint(const char* fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    drawnTexts.emplace_back(buf);
}

namespace opt {
void group(const char* name, int) { drawnGroups.emplace_back(name != nullptr ? name : ""); }
bool indexing() { return false; }
bool row(const char*, const char*, int) { return true; }
bool specRow(const char* key, bool disabled, bool) {
    lastSpecRowKey = key != nullptr ? key : "";
    lastSpecRowDisabled = disabled;
    return true;
}
} // namespace opt
} // namespace menu

static bool hasDrawn(const char* needle) {
    for (const auto& s : drawnTexts) {
        if (s.find(needle) != std::string::npos) return true;
    }
    return false;
}

static bool hasNotice(const char* needle) {
    for (const auto& s : postedNotices) {
        if (s.find(needle) != std::string::npos) return true;
    }
    return false;
}

static void drawFrame(bool compact = false) {
    drawnTexts.clear();
    drawnGroups.clear();
    lastSpecRowKey.clear();
    lastSpecRowDisabled = false;
    lastTextInputKind = menu::TextInputKind::Default;
    ImGui::NewFrame();
    ImGui::Begin("##host", nullptr, ImGuiWindowFlags_NoDecoration);
    menu::achievementsRows(compact);
    ImGui::End();
    ImGui::Render();
}

static void testAndroidKeyboardAndModalLayout() {
    /* 1. Verify SDL3 text-input properties for Username and Password (desktop & Android InputType). */
    {
        SDL_PropertiesID userProps = SDL_CreateProperties();
        EXPECT(userProps != 0);
        menu::fillTextInputProperties(userProps, menu::TextInputKind::Username, true);
        EXPECT(SDL_GetNumberProperty(userProps, SDL_PROP_TEXTINPUT_TYPE_NUMBER, -1) ==
               SDL_TEXTINPUT_TYPE_TEXT_USERNAME);
        EXPECT(SDL_GetNumberProperty(userProps, SDL_PROP_TEXTINPUT_CAPITALIZATION_NUMBER, -1) ==
               SDL_CAPITALIZE_NONE);
        EXPECT(SDL_GetBooleanProperty(userProps, SDL_PROP_TEXTINPUT_AUTOCORRECT_BOOLEAN, true) == false);
        EXPECT(SDL_GetBooleanProperty(userProps, SDL_PROP_TEXTINPUT_MULTILINE_BOOLEAN, true) == false);
        EXPECT(SDL_GetNumberProperty(userProps, SDL_PROP_TEXTINPUT_ANDROID_INPUTTYPE_NUMBER, 0) == 0x00080001);
        SDL_DestroyProperties(userProps);

        SDL_PropertiesID passProps = SDL_CreateProperties();
        EXPECT(passProps != 0);
        menu::fillTextInputProperties(passProps, menu::TextInputKind::Password, true);
        EXPECT(SDL_GetNumberProperty(passProps, SDL_PROP_TEXTINPUT_TYPE_NUMBER, -1) ==
               SDL_TEXTINPUT_TYPE_TEXT_PASSWORD_HIDDEN);
        EXPECT(SDL_GetNumberProperty(passProps, SDL_PROP_TEXTINPUT_CAPITALIZATION_NUMBER, -1) ==
               SDL_CAPITALIZE_NONE);
        EXPECT(SDL_GetBooleanProperty(passProps, SDL_PROP_TEXTINPUT_AUTOCORRECT_BOOLEAN, true) == false);
        EXPECT(SDL_GetBooleanProperty(passProps, SDL_PROP_TEXTINPUT_MULTILINE_BOOLEAN, true) == false);
        EXPECT(SDL_GetNumberProperty(passProps, SDL_PROP_TEXTINPUT_ANDROID_INPUTTYPE_NUMBER, 0) == 0x00080081);
        SDL_DestroyProperties(passProps);

        /* Non-Android leaves the Android override property unset while keeping portable properties. */
        SDL_PropertiesID deskProps = SDL_CreateProperties();
        EXPECT(deskProps != 0);
        menu::fillTextInputProperties(deskProps, menu::TextInputKind::Password, false);
        EXPECT(SDL_GetNumberProperty(deskProps, SDL_PROP_TEXTINPUT_TYPE_NUMBER, -1) ==
               SDL_TEXTINPUT_TYPE_TEXT_PASSWORD_HIDDEN);
        EXPECT(!SDL_HasProperty(deskProps, SDL_PROP_TEXTINPUT_ANDROID_INPUTTYPE_NUMBER));
        SDL_DestroyProperties(deskProps);
    }

    /* 2. Interactive Sign-in modal: focusing Username -> WantTextInput + Username kind;
     *    pressing Enter with empty password -> advances focus to Password -> WantTextInput + Password kind;
     *    closing modal -> stops text input (WantTextInput == false). */
    achievementsSetSetting(1);
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.DisplaySize = ImVec2(960, 600);
    skin::setUnit(2.0f);

    menu::achievementsOpenSignInForTest();
    drawFrame();
    EXPECT(menu::achievementsSignInOpenForTest() == true);

    ImGuiWindow* signWin = ImGui::FindWindowByName("##achievements-signin");
    EXPECT(signWin != nullptr);
    if (signWin != nullptr) {
        /* Activate Username field and verify WantTextInput + Username keyboard kind. */
        ImGuiID userId = signWin->GetID("##ach_user");
        ImGui::ActivateItemByID(userId);
        drawFrame();
        drawFrame();
        EXPECT(ImGui::GetActiveID() == userId);
        EXPECT(io.WantTextInput == true);
        EXPECT(lastTextInputKind == menu::TextInputKind::Username);

        /* Type a username, then press Enter with empty password -> focus advances to ##ach_pass! */
        io.AddInputCharactersUTF8("PlayerOne");
        drawFrame();
        io.AddKeyEvent(ImGuiKey_Enter, true);
        drawFrame();
        io.AddKeyEvent(ImGuiKey_Enter, false);
        drawFrame();
        drawFrame();
        ImGuiID passId = signWin->GetID("##ach_pass");
        EXPECT(ImGui::GetActiveID() == passId);
        EXPECT(io.WantTextInput == true);
        EXPECT(lastTextInputKind == menu::TextInputKind::Password);

        /* Verify Sign-in modal fits without clipping across 960x600, landscape phone (800x480),
         * and narrow portrait phone (480x800). */
        const ImVec2 viewports[] = {ImVec2(960, 600), ImVec2(800, 480), ImVec2(480, 800)};
        for (const ImVec2& vp : viewports) {
            io.DisplaySize = vp;
            skin::setUnit(float(skin::unitFor(int(vp.x), int(vp.y))));
            drawFrame();
            drawFrame();
            ImGuiWindow* w = ImGui::FindWindowByName("##achievements-signin");
            EXPECT(w != nullptr);
            if (w != nullptr) {
                EXPECT(w->Pos.x >= -0.5f && w->Pos.x + w->Size.x <= vp.x + 0.5f);
                EXPECT(w->Pos.y >= -0.5f && w->Pos.y + w->Size.y <= vp.y + 0.5f);
            }
        }

        /* Typing a password and closing F1 via achievementsMenuClosed() immediately scrubs passBuf. */
        io.DisplaySize = ImVec2(800, 600);
        skin::setUnit(1.0f);
        ImGui::ActivateItemByID(passId);
        drawFrame();
        io.AddInputCharactersUTF8("TempPassword123");
        drawFrame();
        EXPECT(menu::achievementsPasswordEmptyForTest() == false);
        menu::achievementsMenuClosed();
        EXPECT(menu::achievementsPasswordEmptyForTest() == true);
        EXPECT(menu::achievementsSignInOpenForTest() == false);
        drawFrame();
    }

    /* Reopen sign-in modal and verify Escape closes it cleanly and stops text input. */
    io.DisplaySize = ImVec2(800, 600);
    skin::setUnit(1.0f);
    menu::achievementsOpenSignInForTest();
    drawFrame();
    EXPECT(menu::achievementsSignInOpenForTest() == true);
    io.AddKeyEvent(ImGuiKey_Escape, true);
    drawFrame();
    io.AddKeyEvent(ImGuiKey_Escape, false);
    drawFrame();
    drawFrame();
    EXPECT(menu::achievementsSignInOpenForTest() == false);
    EXPECT(io.WantTextInput == false);

    /* 3. Verify Achievements list modal fits without clipping on portrait phone (480x800) & 960x600. */
    menu::achievementsOpenListForTest();
    const ImVec2 listViewports[] = {ImVec2(480, 800), ImVec2(960, 600), ImVec2(800, 480)};
    for (const ImVec2& vp : listViewports) {
        io.DisplaySize = vp;
        skin::setUnit(float(skin::unitFor(int(vp.x), int(vp.y))));
        drawFrame();
        ImGuiWindow* lw = ImGui::FindWindowByName("##achievements-list");
        EXPECT(lw != nullptr);
        if (lw != nullptr) {
            EXPECT(lw->Pos.x >= -0.5f && lw->Pos.x + lw->Size.x <= vp.x + 0.5f);
            EXPECT(lw->Pos.y >= -0.5f && lw->Pos.y + lw->Size.y <= vp.y + 0.5f);
        }
    }
    io.AddKeyEvent(ImGuiKey_Escape, true);
    drawFrame();
    io.AddKeyEvent(ImGuiKey_Escape, false);
    drawFrame();
    EXPECT(menu::achievementsListOpenForTest() == false);

    io.DisplaySize = ImVec2(800, 600);
    skin::setUnit(1.0f);
    achievementsSetSetting(0);
}

/* ---- Local loopback fake server (127.0.0.1 only) with synthetic 4-achievement set ---- */

#define FAKE_UI_HASH "33333333333333333333333333333333"
#define FAKE_SOLO_HASH "44444444444444444444444444444444"

static const uint8_t VALID_PNG[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52,
    0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x08, 0x08, 0x06, 0x00, 0x00, 0x00, 0xc4, 0x0f, 0xbe,
    0x8b, 0x00, 0x00, 0x00, 0x33, 0x49, 0x44, 0x41, 0x54, 0x78, 0xda, 0x63, 0x50, 0x53, 0xb2, 0xfb,
    0x0f, 0xc3, 0x5b, 0x7a, 0x2c, 0xc0, 0x18, 0x59, 0x8c, 0x01, 0x59, 0xf2, 0xcb, 0x85, 0x04, 0x30,
    0x46, 0x56, 0xc4, 0x80, 0x2e, 0x89, 0xae, 0x88, 0x01, 0x9b, 0x24, 0xb2, 0x22, 0xc2, 0x0a, 0x08,
    0x5a, 0x41, 0x94, 0x23, 0xf1, 0x79, 0x13, 0x00, 0xd9, 0xc3, 0x97, 0x31, 0xcc, 0x9c, 0x6b, 0x91,
    0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82,
};

/* Valid PNG header/IHDR/IEND framing, but corrupt IDAT deflate payload (rejected by SDL_LoadPNG_IO). */
static const uint8_t CORRUPT_IDAT_PNG[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52,
    0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x08, 0x08, 0x06, 0x00, 0x00, 0x00, 0xc4, 0x0f, 0xbe,
    0x8b, 0x00, 0x00, 0x00, 0x08, 0x49, 0x44, 0x41, 0x54, 0xde, 0xad, 0xbe, 0xef, 0x00, 0x01, 0x02,
    0x03, 0xfb, 0x1a, 0xf0, 0x03, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60,
    0x82,
};

static const char UI_SYNTH_4_JSON[] =
    "{"
    "\"Success\":true,\"GameId\":88801,\"Title\":\"UI Synthetic Set\",\"ConsoleId\":12,"
    "\"ImageIconUrl\":\"http://127.0.0.1/g.png\",\"RichPresencePatch\":\"\","
    "\"Sets\":[{"
    "  \"AchievementSetId\":6001,\"GameId\":88801,\"Title\":\"UI Synthetic Set\",\"Type\":\"core\","
    "  \"ImageIconUrl\":\"http://127.0.0.1/s.png\","
    "  \"Achievements\":["
    "    {\"ID\":101000001,\"Title\":\"Warning: Unknown Emulator\",\"Description\":\"Only casual unlocks count.\","
    "     \"Flags\":3,\"Points\":0,\"MemAddr\":\"0xH001010=1\",\"Author\":\"test\",\"BadgeName\":\"00000\","
    "     \"Created\":1700000000,\"Modified\":1700000000,\"Type\":\"\"},"
    "    {\"ID\":201,\"Title\":\"Already Earned\",\"Description\":\"First synthetic achievement\",\"Flags\":3,"
    "     \"Points\":5,\"MemAddr\":\"0xH001000=42\",\"Author\":\"test\",\"BadgeName\":\"00201\","
    "     \"Created\":1700000000,\"Modified\":1700000000,\"Type\":\"\"},"
    "    {\"ID\":202,\"Title\":\"Measured Progress\",\"Description\":\"Reach three items\",\"Flags\":3,"
    "     \"Points\":10,\"MemAddr\":\"M:0xH001008=3\",\"Author\":\"test\",\"BadgeName\":\"00202\","
    "     \"Created\":1700000000,\"Modified\":1700000000,\"Type\":\"\"},"
    "    {\"ID\":203,\"Title\":\"Pending Sync\",\"Description\":\"Triggered while offline\",\"Flags\":3,"
    "     \"Points\":15,\"MemAddr\":\"0xH00100C=1_T:0xH001004=99\",\"Author\":\"test\",\"BadgeName\":\"00203\","
    "     \"Created\":1700000000,\"Modified\":1700000000,\"Type\":\"\"},"
    "    {\"ID\":204,\"Title\":\"Unsupported Entry\",\"Description\":\"Unserved test address\",\"Flags\":3,"
    "     \"Points\":20,\"MemAddr\":\"0xH000100=1\",\"Author\":\"test\",\"BadgeName\":\"00204\","
    "     \"Created\":1700000000,\"Modified\":1700000000,\"Type\":\"\"}"
    "  ],\"Leaderboards\":[]"
    "}]"
    "}";

static const char UI_SOLO_JSON[] =
    "{"
    "\"Success\":true,\"GameId\":88802,\"Title\":\"Solo Set\",\"ConsoleId\":12,"
    "\"ImageIconUrl\":\"http://127.0.0.1/g.png\",\"RichPresencePatch\":\"\","
    "\"Sets\":[{"
    "  \"AchievementSetId\":6002,\"GameId\":88802,\"Title\":\"Solo Set\",\"Type\":\"core\","
    "  \"ImageIconUrl\":\"http://127.0.0.1/s.png\","
    "  \"Achievements\":["
    "    {\"ID\":301,\"Title\":\"Final Trophy\",\"Description\":\"Complete the solo set\",\"Flags\":3,"
    "     \"Points\":25,\"MemAddr\":\"0xH001000=77\",\"Author\":\"test\",\"BadgeName\":\"00201\","
    "     \"Created\":1700000000,\"Modified\":1700000000,\"Type\":\"\"}"
    "  ],\"Leaderboards\":[]"
    "}]"
    "}";

static struct {
    Socket listener;
    int port;
    SDL_Mutex* lock;
    int failAwards;      /* 0=200 OK, 1=503 retryable (unsynced+disconnected), 2=400 fatal server error */
    int corruptHits;
    int validHits;
    int awardCount;
} SRV;

static void sendAll(Socket s, const char* data, size_t n) {
    while (n > 0) {
        int sent = (int)send(s, data, (int)n, 0);
        if (sent <= 0) return;
        data += sent;
        n -= (size_t)sent;
    }
}

static void sendReply(Socket s, int status, const char* text, const char* ct, const void* body, size_t len) {
    char head[256];
    snprintf(head, sizeof head,
             "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n", status, text,
             ct, len);
    sendAll(s, head, strlen(head));
    sendAll(s, static_cast<const char*>(body), len);
}

static int readReq(Socket s, char* buf, size_t cap) {
    size_t n = 0, want = 0;
    while (n + 1 < cap && (want == 0 || n < want)) {
        int got = (int)recv(s, buf + n, (int)(cap - 1 - n), 0);
        if (got <= 0) break;
        n += (size_t)got;
        buf[n] = '\0';
        const char* end = strstr(buf, "\r\n\r\n");
        if (end == nullptr) continue;
        const char* cl = strstr(buf, "Content-Length: ");
        if (cl == nullptr) cl = strstr(buf, "content-length: ");
        want = (size_t)(end + 4 - buf) + (cl != nullptr && cl < end ? (size_t)atoi(cl + 16) : 0);
    }
    return n > 0;
}

static void formGet(const char* body, const char* key, char* out, size_t cap) {
    if (cap > 0) out[0] = '\0';
    size_t klen = strlen(key);
    const char* p = body;
    while (p != nullptr && *p != '\0') {
        if (strncmp(p, key, klen) == 0 && p[klen] == '=') {
            const char* v = p + klen + 1;
            size_t n = 0;
            while (v[n] != '\0' && v[n] != '&' && n + 1 < cap) out[n] = v[n], n++;
            out[n] = '\0';
            return;
        }
        p = strchr(p, '&');
        if (p != nullptr) p++;
    }
}

static int SDLCALL serverThread(void*) {
    for (;;) {
        Socket s = accept(SRV.listener, nullptr, nullptr);
        if (s == NO_SOCKET) return 0;
        char req[8192];
        memset(req, 0, sizeof req);
        if (!readReq(s, req, sizeof req)) {
            closeSocket(s);
            continue;
        }
        if (strncmp(req, "GET /Badge/", 11) == 0) {
            if (strncmp(req, "GET /Badge/00201.png ", 21) == 0 ||
                strncmp(req, "GET /Badge/00202_lock.png ", 26) == 0 ||
                strncmp(req, "GET /Badge/00202.png ", 21) == 0) {
                SDL_LockMutex(SRV.lock);
                SRV.validHits++;
                SDL_UnlockMutex(SRV.lock);
                sendReply(s, 200, "OK", "image/png", VALID_PNG, sizeof VALID_PNG);
            } else if (strncmp(req, "GET /Badge/00203.png ", 21) == 0 ||
                       strncmp(req, "GET /Badge/00203_lock.png ", 26) == 0) {
                SDL_LockMutex(SRV.lock);
                SRV.corruptHits++;
                SDL_UnlockMutex(SRV.lock);
                sendReply(s, 200, "OK", "image/png", CORRUPT_IDAT_PNG, sizeof CORRUPT_IDAT_PNG);
            } else {
                const char* nf = "{\"Success\":false}";
                sendReply(s, 404, "Not Found", "application/json", nf, strlen(nf));
            }
            shutdown(s, 1);
            char drain[64];
            while (recv(s, drain, sizeof drain, 0) > 0) {}
            closeSocket(s);
            continue;
        }

        const char* body = strstr(req, "\r\n\r\n");
        body = body != nullptr ? body + 4 : "";
        char r[64], m[64], a[32], g[32];
        formGet(body, "r", r, sizeof r);
        formGet(body, "m", m, sizeof m);
        formGet(body, "a", a, sizeof a);
        formGet(body, "g", g, sizeof g);

        if (strcmp(r, "login2") == 0) {
            const char* ok =
                "{\"Success\":true,\"User\":\"UiTester\",\"Token\":\"ui-tok-123\",\"Score\":0,\"SoftcoreScore\":5}";
            sendReply(s, 200, "OK", "application/json", ok, strlen(ok));
        } else if (strcmp(r, "gameid") == 0) {
            const char* resp = strcmp(m, FAKE_SOLO_HASH) == 0 ? "{\"Success\":true,\"GameID\":88802}"
                                                              : "{\"Success\":true,\"GameID\":88801}";
            sendReply(s, 200, "OK", "application/json", resp, strlen(resp));
        } else if (strcmp(r, "achievementsets") == 0) {
            const char* json = strcmp(m, FAKE_SOLO_HASH) == 0 ? UI_SOLO_JSON : UI_SYNTH_4_JSON;
            sendReply(s, 200, "OK", "application/json", json, strlen(json));
        } else if (strcmp(r, "startsession") == 0) {
            const char* resp =
                strcmp(g, "88802") == 0
                    ? "{\"Success\":true,\"Unlocks\":[],\"HardcoreUnlocks\":[],\"ServerNow\":1700000100}"
                    : "{\"Success\":true,\"Unlocks\":[{\"ID\":201,\"When\":1700000000}],"
                      "\"HardcoreUnlocks\":[],\"ServerNow\":1700000100}";
            sendReply(s, 200, "OK", "application/json", resp, strlen(resp));
        } else if (strcmp(r, "awardachievement") == 0) {
            SDL_LockMutex(SRV.lock);
            int mode = SRV.failAwards;
            if (mode == 0) SRV.awardCount++;
            SDL_UnlockMutex(SRV.lock);
            if (mode == 1) {
                const char* err = "{\"Success\":false,\"Error\":\"Offline\"}";
                sendReply(s, 503, "Service Unavailable", "application/json", err, strlen(err));
            } else if (mode == 2) {
                const char* err = "{\"Success\":false,\"Error\":\"Rejected\"}";
                sendReply(s, 400, "Bad Request", "application/json", err, strlen(err));
            } else {
                char resp[192];
                snprintf(resp, sizeof resp,
                         "{\"Success\":true,\"Score\":0,\"SoftcoreScore\":35,\"AchievementID\":%s,"
                         "\"AchievementsRemaining\":0}",
                         a[0] ? a : "0");
                sendReply(s, 200, "OK", "application/json", resp, strlen(resp));
            }
        } else {
            const char* ok = "{\"Success\":true}";
            sendReply(s, 200, "OK", "application/json", ok, strlen(ok));
        }
        shutdown(s, 1);
        char drain[64];
        while (recv(s, drain, sizeof drain, 0) > 0) {}
        closeSocket(s);
    }
}

static bool startServer() {
#ifdef _WIN32
    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return false;
#endif
    SRV.lock = SDL_CreateMutex();
    struct sockaddr_in at{};
    socklen_t n = sizeof at;
    at.sin_family = AF_INET;
    at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    SRV.listener = socket(AF_INET, SOCK_STREAM, 0);
    if (SRV.listener == NO_SOCKET) return false;
    if (bind(SRV.listener, reinterpret_cast<struct sockaddr*>(&at), sizeof at) != 0 || listen(SRV.listener, 8) != 0) {
        return false;
    }
    if (getsockname(SRV.listener, reinterpret_cast<struct sockaddr*>(&at), &n) != 0) return false;
    SRV.port = ntohs(at.sin_port);
    SDL_Thread* t = SDL_CreateThread(serverThread, "ui-ach-fake-server", nullptr);
    if (t == nullptr) return false;
    SDL_DetachThread(t);
    return true;
}

static uint8_t fakeRam[0x2000];

static uint32_t fakeRead(uint32_t ps1, uint8_t* out, uint32_t n) {
    if (ps1 >= 0x80001000u && ps1 + n <= 0x80002000u) {
        memcpy(out, fakeRam + (ps1 - 0x80000000u), n);
        return n;
    }
    return 0;
}

struct WaitDone {
    int done = 0;
    AchievementsResult res = ACHIEVEMENTS_ERR_OTHER;
};

static void onDone(AchievementsResult r, int, const char*, void* user) {
    auto* w = static_cast<WaitDone*>(user);
    w->res = r;
    w->done = 1;
}

static bool waitAsync(WaitDone& w) {
    Uint64 t0 = SDL_GetTicks();
    while (!w.done && SDL_GetTicks() - t0 < 5000) {
        achievementsPoll();
        SDL_Delay(5);
    }
    return w.done != 0;
}

struct OverlayInk {
    int vertices = 0;
    int maxAlpha = 0;
    float textLeft = 1e9f;
    float left = 1e9f, top = 1e9f, right = -1e9f, bottom = -1e9f;
};

static OverlayInk drawOverlayFrame(int w, int h, const int pic[4], bool menuOpen, const TouchControl* controls,
                                   int controlCount) {
    ImGui::GetIO().DisplaySize = ImVec2(float(w), float(h));
    ImGui::NewFrame();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    if (menu::achievementsOverlayReady(menuOpen)) {
        menu::achievementsOverlayDraw(dl, w, h, pic, 0, controls, controlCount);
    }
    ImGui::Render();

    OverlayInk ink;
    // The skin stub draws solid rectangles. Text uses the glyphs in the font atlas.
    const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
    for (const ImDrawVert& v : dl->VtxBuffer) {
        if (v.uv.x != white.x || v.uv.y != white.y) ink.textLeft = std::min(ink.textLeft, v.pos.x);
        ink.left = std::min(ink.left, v.pos.x);
        ink.top = std::min(ink.top, v.pos.y);
        ink.right = std::max(ink.right, v.pos.x);
        ink.bottom = std::max(ink.bottom, v.pos.y);
        ink.maxAlpha = std::max(ink.maxAlpha, int((v.col >> IM_COL32_A_SHIFT) & 0xFFu));
        ink.vertices++;
    }
    return ink;
}

static void removeTree(const char* dir) {
    int count = 0;
    char** list = SDL_GlobDirectory(dir, nullptr, 0, &count);
    if (list != nullptr) {
        for (int i = count - 1; i >= 0; i--) {
            char p[1024];
            snprintf(p, sizeof p, "%s/%s", dir, list[i]);
            SDL_RemovePath(p);
        }
        SDL_free(list);
    }
    char sub[1024];
    snprintf(sub, sizeof sub, "%s/achievements-badges", dir);
    SDL_RemovePath(sub);
    SDL_RemovePath(dir);
}

#ifndef VERSION_JP
static AchievementsStatus waitForAccount() {
    AchievementsStatus st{};
    Uint64 start = SDL_GetTicks();
    do {
        achievementsPoll();
        achievementsStatus(&st);
        if (st.kind != ACHIEVEMENTS_STATUS_SIGNING_IN && st.kind != ACHIEVEMENTS_STATUS_LOADING_GAME) break;
        SDL_Delay(5);
    } while (SDL_GetTicks() - start < 5000);
    return st;
}

static void testSetupAndStartup(const char* host) {
    char why[256];
    auto localClient = [&]() {
        bool started = achievementsInitForTest(host, fakeRead, why, sizeof why) != 0;
        EXPECTF(started, "local setup client: %s", why);
        return started;
    };
    auto pending = []() { return settingsGet("achievements_popup_pending") != nullptr; };
    postedNotices.clear();
    achievementsBeginSetup();
    drawFrame(true);
    EXPECT(achievementsSetting() == 0 && !achievementsActive() && !pending());
    achievementsSetSetting(1);
    EXPECT(!achievementsActive() && pending());
    if (!localClient()) return;

    // The wizard can sign in before there is any disc. A failed attempt keeps the popup pending.
    EXPECT(!achievementsSignIn("UiTester", ""));
    EXPECT(pending());
    menu::achievementsOpenSignInForTest();
    drawFrame(true);
    ImGuiWindow* signIn = ImGui::FindWindowByName("##achievements-signin");
    EXPECT(signIn != nullptr && menu::achievementsSignInOpenForTest());
    if (signIn == nullptr) return;
    ImGuiIO& io = ImGui::GetIO();
    auto type = [&](const char* field, const char* text) {
        ImGui::ActivateItemByID(signIn->GetID(field));
        drawFrame(true);
        drawFrame(true);
        io.AddInputCharactersUTF8(text);
        drawFrame(true);
    };
    type("##ach_user", "UiTester");
    type("##ach_pass", "example");
    io.AddKeyEvent(ImGuiKey_Enter, true);
    drawFrame(true);
    EXPECT(menu::achievementsPasswordEmptyForTest());
    io.AddKeyEvent(ImGuiKey_Enter, false);
    AchievementsStatus st = waitForAccount();
    EXPECT(st.inSetup && st.signedIn && st.hasSavedToken && !st.gameLoaded && st.lastError == ACHIEVEMENTS_OK);
    drawFrame(true);
    EXPECT(!menu::achievementsSignInOpenForTest());
    EXPECT(hasDrawn("Signed in as UiTester") && postedNotices.empty() && pending());

    // Even after sign-in, an unreadable disc must not consume the first popup.
    achievementsStartup();
    st = waitForAccount();
    EXPECT(st.signedIn && !st.gameLoaded && st.lastError == ACHIEVEMENTS_ERR_NO_GAME);
    EXPECT(pending() && postedNotices.empty() && !menu::achievementsOverlayActive());

    // Start Game uses the disc chosen after sign-in. Loading it twice cannot repeat the count.
    achievementsSetDiscHashForTest(FAKE_SOLO_HASH);
    achievementsStartup();
    achievementsStartup();
    st = waitForAccount();
    EXPECT(!st.inSetup && st.gameLoaded && st.kind == ACHIEVEMENTS_STATUS_READY);
    EXPECT(postedNotices.size() == 1 && hasNotice("0 of 1 achievements (casual)") && !pending());
    achievementsShutdown();
    postedNotices.clear();
    if (!localClient()) return;
    achievementsStartup();
    EXPECT(waitForAccount().gameLoaded && postedNotices.empty());
    achievementsSetSetting(1);
    EXPECT(!pending());

    // Turning it off keeps the account but prevents auto-login. A new opt-in can
    // survive an engine hand-off and gets one warning instead of a second popup.
    achievementsSetSetting(0);
    achievementsStartup();
    EXPECT(!achievementsActive() && achievementsTokenExists());
    achievementsBeginSetup();
    achievementsSetSetting(1);
    EXPECT(!achievementsActive() && pending());
    achievementsSetDiscHashForTest(FAKE_UI_HASH);
    for (int boot = 0; boot < 2; ++boot) {
        memset(fakeRam, 0, sizeof fakeRam);
        if (!localClient()) return;
        achievementsStartup();
        EXPECT(waitForAccount().gameLoaded && postedNotices.empty());
        // The server lists a warning even when its memory condition never fires.
        // Deliver it on the first successful load and persist that decision.
        EXPECT(menu::achievementsToastQueueCountForTest() == (boot == 0 ? 1 : 0));
        EXPECT(!pending());
        char* saved = static_cast<char*>(SDL_LoadFile(settingsPath(), nullptr));
        EXPECT(saved && strstr(saved, "achievements=casual") && !strstr(saved, "achievements_popup_pending="));
        SDL_free(saved);
        if (boot == 0) {
            const int pic[4] = {80, 40, 800, 520};
            sfxChimes = 0;
            EXPECT(drawOverlayFrame(960, 600, pic, true, nullptr, 0).vertices == 0);
            EXPECT(drawOverlayFrame(960, 600, pic, false, nullptr, 0).vertices > 0);
            EXPECT(sfxChimes == 0);
        }
        // A later trigger cannot queue a second notice or an award.
        achievementsVBlank(0);
        fakeRam[0x1010] = 1;
        achievementsVBlank(1);
        EXPECT(menu::achievementsToastQueueCountForTest() == (boot == 0 ? 1 : 0));
        EXPECT(!pending() && achievementsPendingCount() == 0);
        achievementsShutdown();
        EXPECT(!menu::achievementsOverlayActive());
    }
    achievementsSignOut();
    achievementsSetSetting(0);
    // F1 in a running game must start the set without going through boot again.
    achievementsSetSetting(1);
    if (!localClient()) return;
    achievementsSetDiscHashForTest(FAKE_SOLO_HASH);
    EXPECT(achievementsSignIn("UiTester", "example"));
    st = waitForAccount();
    EXPECT(!st.inSetup && st.gameLoaded && st.kind == ACHIEVEMENTS_STATUS_READY);
    EXPECT(postedNotices.size() == 1 && !pending());
    achievementsSignOut();
    achievementsSetSetting(0);
    achievementsSetDiscHashForTest(nullptr);
}

// Script the worker's replies so the account checks also run without loopback sockets.
static SDL_AtomicInt accountLogins, accountAwards;

static const char* accountReply(const char* post) {
    char op[32];
    formGet(post, "r", op, sizeof op);
    if (strcmp(op, "login2") == 0) {
        SDL_AddAtomicInt(&accountLogins, 1);
        char user[128];
        formGet(post, "u", user, sizeof user);
        if (strcmp(user, "UiSecond") == 0)
            return "{\"Success\":true,\"User\":\"UiSecond\",\"Token\":\"ui-tok-456\",\"Score\":0}";
        return "{\"Success\":true,\"User\":\"UiTester\",\"Token\":\"ui-tok-123\",\"Score\":0}";
    }
    if (strcmp(op, "gameid") == 0) return "{\"Success\":true,\"GameID\":88802}";
    if (strcmp(op, "achievementsets") == 0) return UI_SOLO_JSON;
    if (strcmp(op, "startsession") == 0)
        return "{\"Success\":true,\"Unlocks\":[],\"HardcoreUnlocks\":[],\"ServerNow\":1700000100}";
    if (strcmp(op, "awardachievement") == 0) SDL_AddAtomicInt(&accountAwards, 1);
    return nullptr;
}

static void testAccountKeyFailures(const char* dir) {
    const std::string keyDir = std::string(dir) + "/keys";
    EXPECT(SDL_CreateDirectory(keyDir.c_str()));
    achievementsSetDataDirForTest(keyDir.c_str());
    achievementsSetDiscHashForTest(FAKE_SOLO_HASH);
    achievementsSetReplyForTest(accountReply);
    achievementsSetSetting(1);
    auto localClient = []() {
        char why[256];
        bool started = achievementsInitForTest("http://127.0.0.1:1", fakeRead, why, sizeof why) != 0;
        EXPECTF(started, "local account client: %s", why);
        return started;
    };
    auto signIn = [&](const char* user) {
        if (localClient()) EXPECT(achievementsSignIn(user, "example"));
        AchievementsStatus st = waitForAccount();
        EXPECT(st.signedIn && st.gameLoaded && strcmp(st.username, user) == 0);
        drawFrame();
        return st;
    };
    auto firstKeySaved = []() {
        char user[128], token[128];
        return achievementsTokenLoad(user, sizeof user, token, sizeof token) &&
               strcmp(user, "UiTester") == 0 && strcmp(token, "ui-tok-123") == 0;
    };
    const char* removeWarning = "previous sign-in key is still on this device";
    const char* saveWarning = "Could not save the sign-in key";
    const char* priorKey = "previous account's key next time";

    EXPECT(signIn("UiTester").hasSavedToken && firstKeySaved());
    EXPECT(hasDrawn("Signed in as UiTester") && !hasDrawn(removeWarning) && !hasDrawn(saveWarning));
    const std::string keyPath = keyDir + "/achievements.key";
    const char expected[] = "v1\nUiTester\nui-tok-123\n";
    size_t size = 0;
    void* contents = SDL_LoadFile(keyPath.c_str(), &size);
    EXPECT(contents && size == sizeof expected - 1 && memcmp(contents, expected, size) == 0);
    SDL_free(contents);
#ifndef _WIN32
    struct stat info;
    EXPECT(lstat(keyPath.c_str(), &info) == 0 && (info.st_mode & 0777) == 0600);
#endif

    // Leave an unsent award behind when removal fails.
    fakeRam[0x1000] = 0;
    achievementsVBlank(0);
    fakeRam[0x1000] = 77;
    achievementsVBlank(1);
    Uint64 start = SDL_GetTicks();
    while (SDL_GetAtomicInt(&accountAwards) < 2 && SDL_GetTicks() - start < 3000) {
        achievementsPoll();
        SDL_Delay(5);
    }
    EXPECT(achievementsPendingCount() == 1);
    achievementsSetTokenReadOnlyForTest(1);
    achievementsSignOut();
    drawFrame();
    EXPECT(!achievementsActive() && !achievementsSignedIn() && firstKeySaved());
    EXPECT(hasDrawn(removeWarning) && !hasDrawn("Signed in as"));

    EXPECT(SDL_GetAtomicInt(&accountAwards) >= 2);
    SDL_SetAtomicInt(&accountAwards, 0);
    AchievementsStatus st = signIn("UiSecond");
    EXPECT(st.hasSavedToken && firstKeySaved());
    EXPECT(hasDrawn("Signed in as UiSecond") && hasDrawn(saveWarning));
    EXPECT(hasDrawn("only until you close the game") && hasDrawn(priorKey));
    EXPECT(st.pendingUnlocks == 0 && achievementsPendingCount() == 1);
    EXPECT(SDL_GetAtomicInt(&accountAwards) == 0);
    int logins = SDL_GetAtomicInt(&accountLogins);
    EXPECT(logins == 2);

    // Retry with the actual Account button while already signed out.
    achievementsSignOut();
    drawFrame();
    EXPECT(hasDrawn(removeWarning) && !hasDrawn(saveWarning) && firstKeySaved());
    achievementsSetTokenReadOnlyForTest(0);
    ImGuiWindow* account = ImGui::FindWindowByName("##host");
    EXPECT(account != nullptr);
    if (account) ImGui::ActivateItemByID(account->GetID("Sign out"));
    drawFrame();
    drawFrame();
    EXPECT(!achievementsTokenExists() && !hasDrawn(removeWarning) && !hasDrawn(saveWarning));
    if (localClient()) achievementsStartup();
    EXPECT(!waitForAccount().signedIn);
    EXPECT(SDL_GetAtomicInt(&accountLogins) == logins);
    achievementsSignOut();

    // A first sign-in can also fail to persist. Signing out with no file is harmless.
    achievementsSetTokenReadOnlyForTest(1);
    EXPECT(!signIn("UiSecond").hasSavedToken);
    EXPECT(hasDrawn(saveWarning) && hasDrawn("only until you close the game") && !hasDrawn(priorKey));
    achievementsSetTokenReadOnlyForTest(0);
    achievementsSignOut();
    drawFrame();
    EXPECT(!achievementsSignedIn() && !hasDrawn(removeWarning) && !hasDrawn(saveWarning));

    achievementsSetSetting(0);
    achievementsSetReplyForTest(nullptr);
    achievementsSetDiscHashForTest(nullptr);
    achievementsSetDataDirForTest(nullptr);
    fakeRam[0x1000] = 0;
    removeTree(keyDir.c_str());
    EXPECT(!SDL_GetPathInfo(keyDir.c_str(), nullptr));
}
#endif

static void testOverlaysListAndBadges(const char* dir) {
    const char* httpName = nullptr;
    if (!httpReady(&httpName)) return;
    SDL_Environment* env = SDL_GetEnvironment();
    SDL_SetEnvironmentVariable(env, "XG_HTTP_LOCAL", "1", true);
#ifndef VERSION_JP
    testAccountKeyFailures(dir);
#endif
    if (!startServer()) return;
    char host[64], why[256];
    snprintf(host, sizeof host, "http://127.0.0.1:%d", SRV.port);

    achievementsSetDataDirForTest(dir);
    menu::achievementsResetUiForTest();
    menu::achievementsSetClockForTest(fakeClock);
    uiAchievementsInit();
#ifndef VERSION_JP
    testSetupAndStartup(host);
#endif
    achievementsSetSetting(1);

    EXPECTF(achievementsInitForTest(host, fakeRead, why, sizeof why) == 1, "ui init: %s", why);
    achievementsSetStandingStillForTest(0);

    WaitDone w;
    EXPECT(achievementsLoginToken("UiTester", "ui-tok-123", onDone, &w) == 1 && waitAsync(w) &&
           w.res == ACHIEVEMENTS_OK);
    w = {};
    EXPECT(achievementsLoadGame(FAKE_UI_HASH, onDone, &w) == 1 && waitAsync(w) && w.res == ACHIEVEMENTS_OK);

    /* 1. Off-path cost check: when nothing is queued/active, overlay is inactive and draws 0 vertices. */
    const int pic[4] = {80, 40, 800, 520};
    EXPECT(!menu::achievementsOverlayActive());
    EXPECT(drawOverlayFrame(960, 600, pic, false, nullptr, 0).vertices == 0);

    /* 2. A service warning uses the same trigger mechanism but is never an earned award. */
    memset(fakeRam, 0, sizeof fakeRam);
    achievementsVBlank(0);
    fakeRam[0x1010] = 1;
    achievementsVBlank(1);
    EXPECT(achievementsPendingCount() == 0);
    EXPECT(!hasNotice("Warning: Unknown Emulator")); /* no server text in the log */
    AchievementsEntry* entries = nullptr;
    const int count = achievementsList(&entries);
    EXPECT(count == 5);
    int notices = 0;
    for (int i = 0; i < count; ++i) {
        if (entries[i].bucket != ACHIEVEMENTS_BUCKET_NOTICE) continue;
        ++notices;
        EXPECT(entries[i].id == 101000001 && entries[i].unlocked == 0 && entries[i].unlockTime == 0);
        EXPECT(entries[i].badgeName[0] == '\0' && entries[i].badgeUrl[0] == '\0');
    }
    EXPECT(notices == 1);
    achievementsFreeList(entries);
    sfxChimes = 0;
    EXPECT(drawOverlayFrame(960, 600, pic, false, nullptr, 0).vertices > 0);
    testClockMs += 500;
    EXPECT(drawOverlayFrame(960, 600, pic, false, nullptr, 0).vertices > 0);
    EXPECT(sfxChimes == 0);
    testClockMs += 6000;
    (void)drawOverlayFrame(960, 600, pic, false, nullptr, 0);
    EXPECT(menu::achievementsToastQueueCountForTest() == 0);

    /* 3. Activate measured progress (2/3 on 202) + challenge indicator (primed 203). */
    fakeRam[0x1008] = 2; /* 2/3 measured progress on 202 */
    fakeRam[0x100C] = 1; /* non-trigger condition met while T:0xH001004=99 is false -> primes 203! */
    achievementsVBlank(1);
    EXPECT(menu::achievementsHasProgressForTest() == true);
    EXPECT(menu::achievementsChallengeCountForTest() == 1);
    EXPECT(menu::achievementsOverlayActive() == true);
    EXPECT(keepAliveUntilMs == UINT64_MAX);

    /* Draw progress + challenge indicators with a touch control in bottom-right: stays inside visible picture. */
    TouchControl padCtrl{};
    padCtrl.x = 830.0f;
    padCtrl.y = 520.0f;
    padCtrl.w = 80.0f;
    padCtrl.h = 60.0f;
    OverlayInk indInk = drawOverlayFrame(960, 600, pic, false, &padCtrl, 1);
    EXPECT(indInk.vertices > 0);
    EXPECT(indInk.left >= pic[0] && indInk.right <= pic[0] + pic[2]);
    EXPECT(indInk.top >= pic[1] && indInk.bottom <= pic[1] + pic[3]);
    // Both indicators use achievement names, with no badge column or icon-only box.
    // Measured from the outer glow (8 units), allow padding and a 2-unit glyph bearing.
    EXPECT(indInk.textLeft - indInk.left <= (8 + 7 + 2) * skin::unitFor(960, 600));
    const int narrowPic[4] = {80, 40, 96, 220};
    OverlayInk narrowInk = drawOverlayFrame(480, 300, narrowPic, false, nullptr, 0);
    EXPECT(narrowInk.textLeft < narrowInk.right && narrowInk.right <= narrowPic[0] + narrowPic[2]);
    EXPECT(narrowInk.left >= narrowPic[0] && narrowInk.top >= narrowPic[1]);

    /* Clear challenge & verify CHALLENGE_HIDE; reset progress to verify PROGRESS_HIDE too! */
    fakeRam[0x100C] = 0;
    fakeRam[0x1008] = 0;
    achievementsVBlank(2);
    EXPECT(menu::achievementsChallengeCountForTest() == 0);
    achievementsReset();
    EXPECT(menu::achievementsHasProgressForTest() == false);

    /* Re-arm after reset, then trigger achievement 203 while server returns 503 -> enters UNSYNCED bucket,
     * fires UNLOCKED + DISCONNECTED! */
    achievementsVBlank(2);
    SDL_LockMutex(SRV.lock);
    SRV.failAwards = 1;
    SDL_UnlockMutex(SRV.lock);
    postedNotices.clear();
    fakeRam[0x100C] = 1;
    fakeRam[0x1004] = 99;
    achievementsVBlank(3);
    /* Wait briefly for the 503 response to be processed so DISCONNECTED & UNSYNCED take effect. */
    {
        Uint64 t0 = SDL_GetTicks();
        while (!hasNotice("Connection lost") && SDL_GetTicks() - t0 < 3000) {
            achievementsPoll();
            SDL_Delay(5);
        }
    }
    EXPECT(hasNotice("Connection lost: achievements are kept and sent later."));
    EXPECT(menu::achievementsToastQueueCountForTest() == 1);

    /* 4. Unlock toast lifecycle: opens, displays full with chime, avoids top-right touch control, pauses when menu
     *    opens, resumes, fades out, and expires cleanly! */
    sfxChimes = 0;
    TouchControl topRightCtrl{};
    topRightCtrl.x = 820.0f;
    topRightCtrl.y = 70.0f;
    topRightCtrl.w = 100.0f;
    topRightCtrl.h = 40.0f;

    testClockMs = 20000;
    OverlayInk openInk = drawOverlayFrame(960, 600, pic, false, &topRightCtrl, 1);
    EXPECT(sfxChimes == 1);
    EXPECT(openInk.vertices > 0);
    /* Full open at +500 ms: strictly inside visible picture and shifted below topRightCtrl! */
    testClockMs = 20500;
    OverlayInk fullInk = drawOverlayFrame(960, 600, pic, false, &topRightCtrl, 1);
    EXPECT(fullInk.vertices > openInk.vertices && fullInk.maxAlpha == 255);
    EXPECT(fullInk.left >= pic[0] && fullInk.right <= pic[0] + pic[2]);
    EXPECT(fullInk.top >= topRightCtrl.y + topRightCtrl.h * 0.5f);
    EXPECT(fullInk.bottom <= pic[1] + pic[3]);
    EXPECT(fullInk.textLeft - fullInk.left <= (8 + 10 + 2) * skin::unitFor(960, 600));
    // Badge artwork is fetched lazily by the list, never by gameplay notifications.
    SDL_LockMutex(SRV.lock);
    EXPECT(SRV.validHits == 0 && SRV.corruptHits == 0);
    SDL_UnlockMutex(SRV.lock);
    EXPECT(menu::achievementsBadgeTextureCountForTest() == 0);

    /* Pause while menu is open (+1000 ms), resume 10 seconds later: still has 4000 ms left! */
    testClockMs = 21000;
    EXPECT(drawOverlayFrame(960, 600, pic, true, nullptr, 0).vertices == 0);
    testClockMs = 31000;
    EXPECT(drawOverlayFrame(960, 600, pic, false, nullptr, 0).maxAlpha == 255);
    /* Fading out at 34825 ms (175 ms left of 350 ms fade): partial alpha. */
    testClockMs = 34825;
    OverlayInk fadeInk = drawOverlayFrame(960, 600, pic, false, nullptr, 0);
    EXPECT(fadeInk.maxAlpha > 0 && fadeInk.maxAlpha < 255);
    /* Expired at 35100 ms. */
    testClockMs = 35100;
    (void)drawOverlayFrame(960, 600, pic, false, nullptr, 0);
    EXPECT(menu::achievementsToastQueueCountForTest() == 0);

    /* Restore measured progress (2/3) on 202 so it appears in the In progress bucket! */
    fakeRam[0x1008] = 2;
    achievementsVBlank(4);

    /* 5. Achievements list modal: open in F1 > System > Achievements at 800x600 so all 4 rows are visible,
     *    render all 4 buckets (Unsynced 203, In progress 202 [2/3], Unlocked 201 [timestamp], Not supported 204),
     *    verify valid badge PNGs cache to disk & load ImTextureData, corrupt PNG 203 handled cleanly,
     *    then shrink viewport to test keyboard scrolling, and close on Escape. */
    ImGui::GetIO().DisplaySize = ImVec2(800, 600);
    drawFrame();
#ifndef VERSION_JP
    EXPECT(hasDrawn("2 of 4 achievements (casual)"));
    EXPECT(hasDrawn("waiting to sync"));
#endif

    menu::achievementsOpenListForTest();
    achievementsSetStandingStillForTest(-1);
    stubStanding = 1;
    /* Run frames + polls until visible badges finish downloading (00202_lock valid, 00203 corrupt). */
    {
        Uint64 t0 = SDL_GetTicks();
        while (!menu::achievementsBadgeHasTextureForTest("00202_lock") && SDL_GetTicks() - t0 < 4000) {
            achievementsPoll();
            drawFrame();
            SDL_Delay(5);
        }
    }
    drawFrame();
    EXPECT(menu::achievementsListOpenForTest() == true);
    EXPECT(hasDrawn("2 / 4 unlocked"));
    EXPECT(hasDrawn("20 / 50 pts"));
    EXPECT(hasDrawn("Disc 1"));
    EXPECT(hasDrawn("Achievements pause while you play an extra mode or online."));
    EXPECT(hasDrawn("Warning: Unknown Emulator"));
    EXPECT(hasDrawn("Only casual unlocks count."));
    EXPECT(hasDrawn("Unsynced (1)"));
    EXPECT(hasDrawn("In progress (1)"));
    EXPECT(hasDrawn("Unlocked (1)"));
    EXPECT(!hasDrawn("Unlocked (2)"));
    EXPECT(hasDrawn("Not supported (1)"));
    /* Locked bucket is empty (202 is in In progress), so it must be hidden cleanly! */
    EXPECT(!hasDrawn("Locked ("));
    stubStanding = 0;
    achievementsSetStandingStillForTest(0);

    /* Visible valid badge (00202_lock) loaded into ImTextureData; corrupt PNG 00203 has no texture
     * and does NOT trigger per-frame HTTP retries! */
    EXPECT(menu::achievementsBadgeHasTextureForTest("00202_lock") == true);
    EXPECT(menu::achievementsBadgeHasTextureForTest("00203") == false);
    SDL_LockMutex(SRV.lock);
    int corruptHitsBefore = SRV.corruptHits;
    SDL_UnlockMutex(SRV.lock);
    for (int i = 0; i < 5; i++) {
        achievementsPoll();
        drawFrame();
    }
    SDL_LockMutex(SRV.lock);
    EXPECT(SRV.corruptHits == corruptHitsBefore);
    SDL_UnlockMutex(SRV.lock);

    /* Path traversal badge key is rejected. */
    EXPECT(achievementsBadgeKeyValid("../evil") == 0);
    EXPECT(achievementsBadgeFetch("../evil", host, nullptr, nullptr) == ACHIEVEMENTS_BADGE_FAILED);

    /* Scroll test: send PageDown -> Scroll.y moves down, bringing Unlocked (00201) into view,
     * which lazily fetches, caches on disk, and uploads its ImTextureData! */
    auto findScrollWin = []() -> ImGuiWindow* {
        for (ImGuiWindow* win : GImGui->Windows) {
            if (win != nullptr && win->Name != nullptr && strstr(win->Name, "##ach_scroll") != nullptr) {
                return win;
            }
        }
        return nullptr;
    };
    ImGui::GetIO().AddKeyEvent(ImGuiKey_PageDown, true);
    drawFrame();
    ImGui::GetIO().AddKeyEvent(ImGuiKey_PageDown, false);
    drawFrame();
    ImGuiWindow* scrollWin = findScrollWin();
    EXPECT(scrollWin != nullptr && scrollWin->ScrollMax.y > 0.0f && scrollWin->Scroll.y > 0.0f);

    {
        Uint64 t0 = SDL_GetTicks();
        while (!menu::achievementsBadgeHasTextureForTest("00201") && SDL_GetTicks() - t0 < 4000) {
            achievementsPoll();
            drawFrame();
            SDL_Delay(5);
        }
    }
    EXPECT(menu::achievementsBadgeHasTextureForTest("00201") == true);
    char cachedBadge[640];
    snprintf(cachedBadge, sizeof cachedBadge, "%s/achievements-badges/00201.png", dir);
    EXPECT(SDL_GetPathInfo(cachedBadge, nullptr));

    /* Home moves back to top; Escape closes modal cleanly. */
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Home, true);
    drawFrame();
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Home, false);
    drawFrame();
    scrollWin = findScrollWin();
    EXPECT(scrollWin != nullptr && scrollWin->Scroll.y <= 0.1f);

    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
    drawFrame();
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
    drawFrame();
    EXPECT(menu::achievementsListOpenForTest() == false);

    /* 6. Recover server -> complete 202 (measured 3/3) -> unlocks 202 & verifies award completes cleanly,
     *    then load solo set and unlock 301 -> queues back-to-back unlock + GAME_COMPLETED! */
    SDL_LockMutex(SRV.lock);
    SRV.failAwards = 0;
    SRV.awardCount = 0;
    SDL_UnlockMutex(SRV.lock);
    fakeRam[0x1008] = 3;
    achievementsVBlank(5);
    EXPECT(menu::achievementsToastQueueCountForTest() == 1);

    /* Also load solo set IMMEDIATELY (even while 202's award is in flight) to prove our stale-award guard
     * prevents any crash in rcheevos when game unloads mid-award! */
    w = {};
    EXPECT(achievementsLoadGame(FAKE_SOLO_HASH, onDone, &w) == 1 && waitAsync(w) && w.res == ACHIEVEMENTS_OK);
    fakeRam[0x1000] = 0;
    achievementsVBlank(6);
    fakeRam[0x1000] = 77;
    achievementsVBlank(7);
    {
        Uint64 t0 = SDL_GetTicks();
        while (menu::achievementsToastQueueCountForTest() < 3 && SDL_GetTicks() - t0 < 3000) {
            /* Running a vblank after the server confirms 301 (AchievementsRemaining=0) raises GAME_COMPLETED. */
            achievementsVBlank(8);
            SDL_Delay(5);
        }
    }
    /* Queue now holds unlock 202 + unlock 301 + GAME_COMPLETED = 3 toasts! */
    EXPECTF(menu::achievementsToastQueueCountForTest() >= 3, "queued toasts: %d",
            menu::achievementsToastQueueCountForTest());

    /* Drain all 3 queued toasts sequentially across simulated time! */
    testClockMs = 50000;
    EXPECT(drawOverlayFrame(960, 600, pic, false, nullptr, 0).vertices > 0); /* toast 1 starts */
    testClockMs = 55050;
    (void)drawOverlayFrame(960, 600, pic, false, nullptr, 0); /* toast 1 ends -> gap */
    testClockMs = 55300;
    EXPECT(drawOverlayFrame(960, 600, pic, false, nullptr, 0).vertices > 0); /* toast 2 starts */
    testClockMs = 60350;
    (void)drawOverlayFrame(960, 600, pic, false, nullptr, 0); /* toast 2 ends -> gap */
    testClockMs = 60600;
    EXPECT(drawOverlayFrame(960, 600, pic, false, nullptr, 0).vertices > 0); /* toast 3 (GAME_COMPLETED) starts */
    testClockMs = 61100;
    OverlayInk complete = drawOverlayFrame(960, 600, pic, false, nullptr, 0);
    EXPECT(complete.textLeft - complete.left <= (8 + 10 + 2) * skin::unitFor(960, 600));
    testClockMs = 66700;
    (void)drawOverlayFrame(960, 600, pic, false, nullptr, 0); /* toast 3 ends */
    EXPECT(menu::achievementsToastQueueCountForTest() == 0);

    /* 7. SERVER_ERROR notice on permanent HTTP 400 rejection. */
    SDL_LockMutex(SRV.lock);
    SRV.failAwards = 2;
    SDL_UnlockMutex(SRV.lock);
    w = {};
    EXPECT(achievementsLoadGame(FAKE_SOLO_HASH, onDone, &w) == 1 && waitAsync(w) && w.res == ACHIEVEMENTS_OK);
    postedNotices.clear();
    fakeRam[0x1000] = 0;
    achievementsVBlank(7);
    fakeRam[0x1000] = 77;
    achievementsVBlank(8);
    {
        Uint64 t0 = SDL_GetTicks();
        while (!hasNotice("Could not sync") && SDL_GetTicks() - t0 < 3000) {
            achievementsPoll();
            SDL_Delay(5);
        }
    }
    EXPECT(hasNotice("Could not sync an achievement with the server."));

    /* 8. Vulkan texture teardown frees every registered badge texture cleanly (0 leaks!)
     *    and pool headroom invariant holds. */
    EXPECT(menu::kAchievementsMaxBadgeTextures + 64 <= menu::kUiVulkanDescriptorPoolSize);
    EXPECT(menu::achievementsBadgeTextureCountForTest() >= 2);
    EXPECT(GImGui->UserTextures.Size >= 2);
    menu::achievementsVulkanShutdown();
    EXPECT(menu::achievementsBadgeTextureCountForTest() == 0);
    EXPECT(GImGui->UserTextures.Size == 0);

    /* 9. Disconnected state resets on BOTH turning Achievements off and signing out,
     *    so a future disconnect posts the corner notice again. */
    {
        auto triggerDisconnect = [&]() {
            SDL_LockMutex(SRV.lock);
            SRV.failAwards = 1;
            SDL_UnlockMutex(SRV.lock);
            postedNotices.clear();
            WaitDone wd;
            EXPECT(achievementsInitForTest(host, fakeRead, why, sizeof why) == 1);
            achievementsSetStandingStillForTest(0);
            EXPECT(achievementsLoginToken("UiTester", "ui-tok-123", onDone, &wd) == 1 && waitAsync(wd) &&
                   wd.res == ACHIEVEMENTS_OK);
            wd = {};
            EXPECT(achievementsLoadGame(FAKE_SOLO_HASH, onDone, &wd) == 1 && waitAsync(wd) &&
                   wd.res == ACHIEVEMENTS_OK);
            fakeRam[0x1000] = 0;
            achievementsVBlank(20);
            fakeRam[0x1000] = 77;
            achievementsVBlank(21);
            Uint64 t0 = SDL_GetTicks();
            while (!hasNotice("Connection lost") && SDL_GetTicks() - t0 < 3000) {
                achievementsPoll();
                SDL_Delay(5);
            }
            EXPECT(hasNotice("Connection lost: achievements are kept and sent later."));
        };

        /* Turn Achievements off -> clears OV.disconnected -> next disconnect notifies again. */
        achievementsSetSetting(0);
        achievementsSetSetting(1);
        triggerDisconnect();

        /* Sign out -> clears OV.disconnected -> next disconnect notifies again. */
        achievementsSignOut();
        triggerDisconnect();
    }

    achievementsShutdown();
    menu::achievementsResetUiForTest();
    menu::achievementsSetClockForTest(nullptr);
    achievementsSetSetting(0);
    achievementsSetDataDirForTest(nullptr);
}

int main() {
    /* Never route loopback traffic through host proxies. */
    static const char* const PROXIES[] = {"http_proxy", "all_proxy", "HTTP_PROXY", "ALL_PROXY"};
    for (size_t i = 0; i < SDL_arraysize(PROXIES); i++) SDL_unsetenv_unsafe(PROXIES[i]);

    /* Private isolated temp data directory: never touch ~/.local/share/xenogears. */
    const char* tmp = SDL_getenv("TMPDIR");
#ifdef _WIN32
    if (tmp == nullptr || tmp[0] == '\0') tmp = SDL_getenv("TEMP");
    if (tmp == nullptr || tmp[0] == '\0') tmp = ".";
#else
    if (tmp == nullptr || tmp[0] == '\0') tmp = "/tmp";
#endif
    char dir[512], iniPath[600], keyPath[600];
    snprintf(dir, sizeof dir, "%s/xg_ui_ach_%lu_%llu", tmp, testPid(),
             (unsigned long long)SDL_GetPerformanceCounter());
    SDL_CreateDirectory(dir);
    snprintf(iniPath, sizeof iniPath, "%s/settings.ini", dir);
    snprintf(keyPath, sizeof keyPath, "%s/achievements.key", dir);

    SDL_Environment* env = SDL_GetEnvironment();
    SDL_UnsetEnvironmentVariable(env, "XG_HEADLESS");
    SDL_UnsetEnvironmentVariable(env, "XG_BOOT_MODE");
    SDL_UnsetEnvironmentVariable(env, "XG_FIELD");
    SDL_UnsetEnvironmentVariable(env, "XG_QUIT_AT");
    SDL_UnsetEnvironmentVariable(env, "XG_ACHIEVEMENTS");
    SDL_UnsetEnvironmentVariable(env, "XG_ACHIEVEMENTS_POPUP_PENDING");
    SDL_SetEnvironmentVariable(env, "XG_DATA_DIR", dir, true);
    SDL_SetEnvironmentVariable(env, "XG_SETTINGS", iniPath, true);

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(800, 600);
    unsigned char* pixels = nullptr;
    int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);

    /* 1. Default setting is Off. */
    EXPECT(achievementsSetting() == 0);
    drawFrame();
    EXPECT(lastSpecRowKey == "achievements");
    EXPECT(drawnGroups.size() == 1 && drawnGroups[0] == "Achievements");

#ifdef VERSION_JP
    /* 2-4 (JP build): Achievements are always disabled and explain US discs only. */
    stubSchemaReady = 0;
    stubJapanese = 0;
    drawFrame();
    EXPECT(lastSpecRowDisabled == true);
    EXPECT(hasDrawn("original US discs"));
    stubSchemaReady = 1;

    stubJapanese = 1;
    drawFrame();
    EXPECT(lastSpecRowDisabled == true);
    EXPECT(hasDrawn("original US discs"));
    stubJapanese = 0;
#else
    /* 2. Build without state schema disables the dropdown and shows "Not available in this build.". */
    stubSchemaReady = 0;
    stubJapanese = 0;
    drawFrame();
    EXPECT(lastSpecRowDisabled == true);
    EXPECT(hasDrawn("Not available in this build."));
    stubSchemaReady = 1;

    /* 3. Japanese disc disables the dropdown and explains US discs only. */
    stubJapanese = 1;
    drawFrame();
    EXPECT(lastSpecRowDisabled == true);
    EXPECT(hasDrawn("original US discs"));
    stubJapanese = 0;

    /* 4. Standing still (extra mode / online play) notes achievements pause. */
    stubStanding = 1;
    drawFrame();
    EXPECT(hasDrawn("Achievements pause while you play an extra mode or online."));
    stubStanding = 0;
#endif

    /* 5. Turning setting on writes achievements=casual to settings.ini, NEVER username/token/password. */
    achievementsSetSetting(1);
    EXPECT(achievementsSetting() == 1);
    EXPECT(achievementsTokenSave("UiTester", "ui-secret-token-42") == 1);
    EXPECT(achievementsTokenExists() == 1);
#ifndef _WIN32
    {
        struct stat st;
        EXPECT(lstat(keyPath, &st) == 0 && (st.st_mode & 0777) == 0600);
    }
#endif
    size_t iniLen = 0;
    char* iniText = static_cast<char*>(SDL_LoadFile(iniPath, &iniLen));
    EXPECT(iniText != nullptr && strstr(iniText, "achievements=casual") != nullptr);
    EXPECT(iniText != nullptr && strstr(iniText, "UiTester") == nullptr);
    EXPECT(iniText != nullptr && strstr(iniText, "ui-secret-token-42") == nullptr);
    EXPECT(iniText != nullptr && strstr(iniText, "token") == nullptr);
    EXPECT(iniText != nullptr && strstr(iniText, "password") == nullptr);
    SDL_free(iniText);

    /* 6. Turning setting off keeps token until Sign out, and Sign out deletes it. */
    achievementsSetSetting(0);
    EXPECT(achievementsSetting() == 0);
    drawFrame();
#ifndef VERSION_JP
    EXPECT(hasDrawn("sign-in key is kept"));
#else
    EXPECT(hasDrawn("original US discs"));
#endif
    achievementsSignOut();
    EXPECT(achievementsTokenExists() == 0);

    /* 7. Android/touch soft-keyboard properties, sign-in modal focus flow, and responsive modal bounds. */
    testAndroidKeyboardAndModalLayout();

    /* 8. End-to-end overlay toasts, indicators, progress list, and badge cache on 127.0.0.1. */
    testOverlaysListAndBadges(dir);

    menu::achievementsMenuOpened();
    menu::achievementsVulkanShutdown();
    ImGui::DestroyContext();

    removeTree(dir);

    std::printf("ui_achievementstest: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
