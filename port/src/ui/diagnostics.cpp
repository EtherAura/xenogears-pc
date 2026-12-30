// The settings menu's diagnostics (diagnostics.h, xg-htn.35.134):
//
//   the performance overlay  a panel in the window's top-left corner, drawn by
//                            the present pass with the hotkeys' note font
//                            (port/src/gpu/present.c) while this menu is
//                            closed: the last second's frame time (mean and
//                            worst, the rate), the game thread's CPU time and
//                            its parts (port/src/system/cputime.h), the GPU's
//                            time and the wait for it, the audio queue and its
//                            target, underruns, and the pack decodes on the
//                            game thread. Never in VRAM or the game's frames.
//   the performance log      every vblank's numbers (XG_CPU_TIMING's line, the
//                            GPU time, the audio queue, the field and screen
//                            kind) in perf-<date>-<time>.log beside
//                            settings.ini, and a summary at its end (also
//                            shown in the menu), when the game quits too: the
//                            file is perflog.h's
//   the diagnostic ZIP       a local export of what runs here (the system,
//                            the disc, counters, the changed settings), with
//                            recent samples when timing is active: the text
//                            is a bug report's report.txt too (diagnostics.h)
//   the audio meter          the output's queue, target and underruns
//                            (port/src/spu/output.c)
//   the packs page           Packs > For pack makers: every pack library
//                            (texture-packs, sprite-packs, glyph-packs,
//                            portrait-packs, ui-packs, beside the executable
//                            unless settings.ini names another folder): its
//                            pack.ini, what it holds, on and off (its
//                            settings key), reload
//   the A/B comparison       every replacement withheld and shown again in
//                            place (textureReplacementsShow): nothing is
//                            unloaded, so the picture comes back exactly
//
// None of it needs an environment variable. Settings (settings.ini):
//   perf_overlay          0 (default) or 1: the overlay
//   perf_overlay_key      its hotkey (default F10)
//   perf_log_key          the log's start and stop (default Shift+F10)
//   replacements_ab_key   the A/B comparison (default F12)
// A key is an SDL key name with "Shift+", "Ctrl+" or "Alt+" before it, or
// "none". The hotkeys work while the game runs (port/src/system/pad.c).

#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <algorithm>
#include <atomic>
#include <iomanip>
#include <locale>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "imgui.h"
#include "browse_path.h"
#include "buildrev.h"
#include "diagnostics.h"
#include "hotkey.h"
#include "l10n.h"
#include "menu.h"
#include "options.h"
#include "perflog.h"
#include "skin.h"
#include "ui.h"

extern "C" {
#include "cd/cd.h"
#include "gpu/gpu.h"
#include "gpu/portrait_pack.h"
#include "pc_wide.h"
#include "spu/output.h"
#include "system/backup.h"
#include "system/cputime.h"
#include "system/crashlog.h"
#include "system/engine.h"
#include "system/env.h"
#include "system/gamedata.h"
#include "system/hw.h"
#include "system/release.h"
#include "system/settings.h"
#include "system/sysinfo.h"
// What the game shows now; weak: none before the game's code runs.
int gpuTextureField(void) __attribute__((weak));
}

using namespace menu;

namespace {

constexpr int SPU_HZ = 44100;
constexpr int RING = 512; // vblanks kept (the overlay's second at up to ~500 Hz)
constexpr Hotkey reportKey{SDL_SCANCODE_F2, HOTKEY_SHIFT, "Shift+F2"};
const char* const modeNames[PC_WIDE_KINDS] = {"kernel", "field", "battle", "worldmap", "battling", "menu", "movie"};

// ---- the state ----------------------------------------------------------------------------

struct Sample {
    CpuTimingFrame f;
    double gpu;
    bool gpuValid;
    int field, mode;
    uint64_t gameLoads, celLate; // the pack's counts so far (TexturePackStats)
};

struct State {
    bool init = false;
    unsigned keysRevision = ~0u;
    Hotkey overlayKey, logKey, abKey;
    bool overlay = false;
    bool timing = false;      // cpuTimingRequest held
    bool gpuCollect = false;  // gvkGpuTimingCollect on
    Sample ring[RING];
    int ringPos = 0, ringCount = 0;
    PerfLog log; // its path and summary are the last log's while none is open, for the menu
    uint64_t logStartNs = 0;
    std::string logError;
};
State s;
std::atomic_bool savingReport{false};

void readKeys() {
    if (s.keysRevision == settingsRevision()) return;
    s.keysRevision = settingsRevision();
    s.overlayKey = parseHotkey(settingsGet("perf_overlay_key"), "F10");
    s.logKey = parseHotkey(settingsGet("perf_log_key"), "Shift+F10");
    s.abKey = parseHotkey(settingsGet("replacements_ab_key"), "F12");
}

void applyTiming() {
    bool want = s.overlay || s.log.isOpen();
    if (want != s.timing) {
        if (want) s.ringCount = 0;
        cpuTimingRequest(want ? 1 : 0);
        s.timing = want;
    }
    if (!want && s.gpuCollect) {
        gvkGpuTimingCollect(0);
        s.gpuCollect = false;
    }
}

void writeLine(const Sample& x);

int currentField() {
    return gpuTextureField != nullptr ? gpuTextureField() : -1;
}

const char* modeName(int mode) {
    return mode >= 0 && mode < PC_WIDE_KINDS ? modeNames[mode] : "unknown";
}

// cputime.c, at each vblank while its timing runs.
void onFrame(const CpuTimingFrame* f) {
    if ((s.overlay || s.log.isOpen()) && !s.gpuCollect) s.gpuCollect = gvkGpuTimingCollect(1) != 0;
    Sample& x = s.ring[s.ringPos];
    x.f = *f;
    x.field = currentField();
    x.mode = pcWideGetMode();
    double kinds[8];
    x.gpuValid = s.gpuCollect && gvkGpuTimingLast(&x.gpu, kinds, 8);
    if (!x.gpuValid) x.gpu = 0;
    TexturePackStats ts;
    texturePackStats(&ts);
    x.gameLoads = ts.gameThreadLoads + ts.poseSync; // images and sprite poses decoded on the game thread
    // ... preloads drawn before their decode finished: cels and poses (decoded there), field pages (waited for
    // in a room's first frames, or drawn as the original)
    x.celLate = ts.celLate + ts.poseLate + ts.pageWaits + ts.pageNative;
    s.ringPos = (s.ringPos + 1) % RING;
    if (s.ringCount < RING) s.ringCount++;
    if (s.log.isOpen()) writeLine(x);
}

void init() {
    if (s.init) return;
    s.init = true;
    settingsDescribe("perf_overlay", "perf_overlay: 1 shows the performance panel over the game (F1 menu closed); 0 (default) not");
    settingsDescribe("perf_overlay_key", "perf_overlay_key: the performance panel's hotkey (default F10; Shift+, Ctrl+, Alt+ or none)");
    settingsDescribe("perf_log_key", "perf_log_key: starts and stops a performance log beside settings.ini (default Shift+F10)");
    settingsDescribe("effects_compare_key", "effects_compare_key: hold to hide scene effects in Enhanced (default Shift+F12, none disables)");
    settingsDescribe("replacements_ab_key", "replacements_ab_key: hides and shows every texture, sprite and glyph replacement in place (default F12)");
    s.overlay = settingsBool("perf_overlay", 0) != 0;
    cpuTimingSetListener(onFrame);
    readKeys();
    applyTiming();
}

void setOverlay(bool on) {
    s.overlay = on;
    settingsSetInt("perf_overlay", on ? 1 : 0);
    settingsSave();
    applyTiming();
}

void setReplacements(bool shown) {
    textureReplacementsShow(shown ? 1 : 0);
    if (shown) presentNotice(N_("Replacements shown"));
    else presentNoticeWhy(N_("The original pictures, to compare"), N_("Replacements hidden"));
}

// ---- the last second ------------------------------------------------------------------------

struct Window {
    int n = 0;
    double wall = 0, wallWorst = 0, cpu = 0, cpuWorst = 0, game = 0, idle = 0, gpu = 0, kinds[CPU_KINDS] = {0};
    double loadWorst = 0, span = 0;
    int gpuN = 0, late = 0, starved = 0, dry = 0;
    uint64_t gameLoads = 0, celLate = 0;
};

Window lastSecond() {
    Window w;
    const Sample* newest = nullptr;
    const Sample* oldest = nullptr;
    for (int i = 0; i < s.ringCount; i++) {
        const Sample& x = s.ring[(s.ringPos - 1 - i + RING) % RING];
        if (i > 0 && w.span + x.f.wall > 1000.0) break;
        if (newest == nullptr) newest = &x;
        oldest = &x;
        w.n++;
        w.span += x.f.wall;
        w.wall += x.f.wall;
        w.wallWorst = std::max(w.wallWorst, x.f.wall);
        w.cpu += x.f.cpu;
        w.cpuWorst = std::max(w.cpuWorst, x.f.cpu);
        w.game += x.f.game;
        w.idle += x.f.idle;
        for (int k = 0; k < CPU_KINDS; k++) w.kinds[k] += x.f.ms[k];
        w.loadWorst = std::max(w.loadWorst, x.f.ms[CPU_LOAD]);
        if (x.gpuValid) w.gpu += x.gpu, w.gpuN++;
        w.late += x.f.late > 1.0;
        w.starved += x.f.starved;
        w.dry += x.f.dry;
    }
    if (w.n == 0) return w;
    w.wall /= w.n;
    w.cpu /= w.n;
    w.game /= w.n;
    w.idle /= w.n;
    for (double& k : w.kinds) k /= w.n;
    if (w.gpuN) w.gpu /= w.gpuN;
    w.gameLoads = newest->gameLoads - oldest->gameLoads;
    w.celLate = newest->celLate - oldest->celLate;
    return w;
}

double framesMs(double frames) {
    return frames * 1000.0 / SPU_HZ;
}

// ---- the log ----------------------------------------------------------------------------------

std::string logDir() {
    const char* path = settingsPath();
    if (path != nullptr) {
        std::string p = path;
        size_t slash = p.find_last_of("/\\");
        return slash == std::string::npos ? std::string(".") : p.substr(0, slash);
    }
    char* pref = userFolder();
    std::string p = pref != nullptr ? pref : ".";
    SDL_free(pref);
    while (p.size() > 1 && (p.back() == '/' || p.back() == '\\')) p.pop_back();
    return p;
}

void stopLog();

// (A failed write stops the log here, inside cputime.c's listener call: the timing let go takes effect at the next
// vblank, cpuTimingRequest.)
void writeLine(const Sample& x) {
    SpuOutputLevels a;
    spuOutputLevels(&a);
    const char* mode = x.mode >= 0 && x.mode < PC_WIDE_KINDS ? modeName(x.mode) : "?";
    if (!s.log.row({x.f, x.gpuValid, x.gpu, framesMs(a.queued), framesMs(a.target), x.field, mode})) stopLog();
}

// The report's lines on the port, the system and the disc.
void reportPort(std::ostream& out) {
    const char* version = releaseVersion();
    const char* video = SDL_GetCurrentVideoDriver();
    const char* sound = SDL_GetCurrentAudioDriver();
    out << "release=" << (version[0] != '\0' ? version : "development")
        << "\nrelease_kind=" << releaseKindName(releaseKind());
    if (releasePlatform()[0] != '\0') out << "\nrelease_platform=" << releasePlatform();
    out << "\nbuild_revision=" << buildRevision() << "\nengine=" << engineName(engineThis())
        << "\nplatform=" << SDL_GetPlatform() << "\nos=" << sysinfoOs()
        << "\nlogical_cpus=" << SDL_GetNumLogicalCPUCores() << "\nram_mib=" << SDL_GetSystemRAM()
        << "\nvulkan=" << sysinfoGpu() << "\ngpu_driver=" << sysinfoDriver()
        << "\nvideo_driver=" << (video != nullptr ? video : "none")
        << "\naudio_driver=" << (sound != nullptr ? sound : "none")
        << "\ndisc_region=" << (cdDiscSectorCount() == 0 ? "unknown" : cdDiscIsJapanese() ? "JP" : "US")
        << "\ndisc_number=" << cdBootDiscNumber() << "\ndisc_cooked=" << cdDiscCooked();
    const PortDataReport* disc = portDataReport();
    out << "\ndisc_modified=" << (disc->changes > 0);
    if (disc->changes > 0) {
        char print[24];
        snprintf(print, sizeof print, "%016llx", disc->fingerprint);
        out << "\ndisc_fingerprint=" << print;
    }
#ifndef __ANDROID__ // (the app keeps its own there)
    out << "\nlast_run_crashed=" << crashLogLastCrashed();
#endif
    out << '\n';
}

// A bug report's report.txt. Only these values go into it: numbers and words of the game's own, and of the settings
// what options.h changedList gives. Logs, the settings file, pack names, local paths and player data can identify the
// player or contain their own game data.
std::string diagnosticReport() {
    int width = 0, height = 0;
    if (SDL_Window* win = window()) SDL_GetWindowSizeInPixels(win, &width, &height);
    std::vector<std::string> changed;
    const char* preset = opt::changedList(changed);
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << "Xenogears port diagnostic report v2\n";
    reportPort(out);
    out << "preset=" << (preset[0] != '\0' ? preset : "none") << "\nsettings_changed=";
    for (size_t i = 0; i < changed.size(); i++) out << (i > 0 ? ";" : "") << changed[i];
    out << "\nfield=" << currentField() << "\nmode=" << modeName(pcWideGetMode()) << "\nvblank=" << hwVSyncCount()
        << "\nwindow_pixels=" << width << 'x' << height << "\naspect=" << presentAspectText()
        << "\nrender_scale=" << hiresScaleNow() << "\nscene_scale=" << hiresSceneScaleNow()
        << "\nscene_msaa=" << hiresSceneMsaaNow() << "\nreplacements_shown=" << textureReplacementsShown() << '\n';
    TexturePackStats packs;
    texturePackStats(&packs);
    SpuOutputLevels audio;
    spuOutputLevels(&audio);
    out << "pack_enabled=" << packs.enabled << "\npack_entries=" << packs.entries << "\npack_bytes=" << packs.bytes
        << "\npack_loads=" << packs.loads << "\npack_evictions=" << packs.evictions
        << "\npack_game_thread_loads=" << packs.gameThreadLoads << "\npack_page_waits=" << packs.pageWaits
        << "\npack_page_wait_us=" << packs.pageWaitUs << "\npack_page_native_fallbacks=" << packs.pageNative << '\n'
        << std::fixed << std::setprecision(3)
        << "audio_open=" << audio.open << "\naudio_queue_ms=" << framesMs(audio.queued)
        << "\naudio_target_ms=" << framesMs(audio.target) << "\naudio_underruns=" << spuOutputStarved() << '\n';

    const int count = s.timing ? s.ringCount : 0;
    out << "\nrecent_timing_samples=" << count << '\n';
    if (count == 0) {
        out << "Enable the performance overlay or record a performance log before reproducing an issue to include timings.\n";
        return out.str();
    }
    out << "vblank\tfield\tmode\twall_ms\tcpu_ms\tgame_ms\tload_ms\tgpu_ms\tgpu_wait_ms\taudio_underruns\n";
    for (int i = 0; i < count; i++) {
        const Sample& x = s.ring[(s.ringPos - count + i + RING) % RING];
        const CpuTimingFrame& f = x.f;
        out << f.vblank << '\t' << x.field << '\t' << modeName(x.mode) << '\t' << f.wall << '\t' << f.cpu
            << '\t' << f.game << '\t' << f.ms[CPU_LOAD] << '\t';
        if (x.gpuValid) out << x.gpu;
        out << '\t' << f.ms[CPU_GPUWAIT] << '\t' << f.starved << '\n';
    }
    return out.str();
}

void SDLCALL reportSaved(void*) {
    presentNotice(N_("Diagnostic ZIP saved"));
}

// name: the file's in reports/, a std::string that is this call's to delete.
void SDLCALL reportSavedInReports(void* name) {
    presentNotice(N_("Saved: %s"), ("reports/" + *static_cast<std::string*>(name)).c_str());
    delete static_cast<std::string*>(name);
}

void SDLCALL reportFailed(void*) {
    presentNotice(N_("Could not save diagnostic ZIP"));
}

// files: what the dialog gives, nullptr when none could be shown: the save folder then takes it.
void SDLCALL reportChosen(void* data, const char* const* files, int) {
    std::unique_ptr<std::string> report(static_cast<std::string*>(data));
    if (files == nullptr) {
        fprintf(stderr, "diagnostics: no save dialog: %s\n", SDL_GetError());
        std::string path = diagnosticsSaveZip("xenogears-diagnostics", {{"report.txt", report->data(), report->size()}});
        if (path.empty()) SDL_RunOnMainThread(reportFailed, nullptr, false);
        else SDL_RunOnMainThread(reportSavedInReports, new std::string(path.substr(path.find_last_of("/\\") + 1)), false);
    } else if (files[0] != nullptr) {
        bool ok = backupWriteReport(files[0], report->data(), report->size()) != 0;
        SDL_RunOnMainThread(ok ? reportSaved : reportFailed, nullptr, false);
    }
    savingReport = false;
}

void saveDiagnosticReport() {
    if (savingReport.exchange(true)) return;
    std::string* report = new std::string(diagnosticReport());
    if (envFlagOf(SDL_getenv("XG_HEADLESS"))) { // nobody is there to answer a dialog
        SDL_SetError("XG_HEADLESS");
        reportChosen(report, nullptr, 0);
        return;
    }
    static const SDL_DialogFileFilter filter[] = {{"ZIP", "zip"}};
    SDL_ShowSaveFileDialog(reportChosen, report, window(), filter, 1, "xenogears-diagnostics.zip");
}

void logFailed() {
    s.logError = "Cannot write " + s.log.path();
    presentNoticeWhy(N_("The file cannot be written"), N_("No performance log"));
}

void startLog() {
    if (s.log.isOpen()) return;
    time_t now = time(nullptr);
    struct tm tmv;
#ifdef _WIN32
    localtime_s(&tmv, &now);
#else
    localtime_r(&now, &tmv);
#endif
    char stamp[32], date[32];
    strftime(stamp, sizeof(stamp), "%Y-%m-%d-%H%M%S", &tmv);
    strftime(date, sizeof(date), "%Y-%m-%d %H:%M:%S", &tmv);
    const char* settings = settingsPath();
    PerfLogStart start = {stamp, date, engineName(engineThis()), texturePackVersion(), settings != nullptr ? settings : "none", {}};
    for (int k = 0; k < CPU_KINDS; k++) start.kinds[k] = cpuTimingKindName(k);
    s.logStartNs = SDL_GetTicksNS();
    if (!s.log.open(logDir(), start)) {
        logFailed();
        return;
    }
    s.logError.clear();
    applyTiming();
    presentNotice(N_("Performance log on\n%s"), s.log.name().c_str());
}

void stopLog() {
    if (!s.log.isOpen()) return;
    bool written = s.log.close((double)(SDL_GetTicksNS() - s.logStartNs) * 1e-9);
    applyTiming();
    if (written) presentNotice(N_("Performance log off"));
    else logFailed();
}

// ---- the menu's rows ----------------------------------------------------------------------

int dropdown(const char* id, const char* const* names, int count, int value) {
    int chosen = value;
    if (skin::beginCombo(id, value >= 0 && value < count ? tr(names[value]) : "")) {
        for (int i = 0; i < count; i++) {
            if (skin::comboItem(tr(names[i]), value == i)) chosen = i;
            if (value == i) ImGui::SetItemDefaultFocus();
        }
        skin::endCombo();
    }
    return chosen;
}

void replacementsRow() {
    if (!opt::settingRow("replacements_ab_key")) return;
    static const char* const names[] = {N_("Shown"), N_("Hidden: the original pictures")};
    int v = textureReplacementsShown() ? 0 : 1;
    int c = dropdown("##diag_ab", names, 2, v);
    if (c != v) setReplacements(c == 0);
    hint("Every texture, sprite, lettering, HUD and portrait replacement off and on again in place (nothing is "
         "reloaded), to compare with the original pictures. Hotkey: %s (replacements_ab_key).",
         hotkeyLabel(s.abKey).text);
}

void audioRows() {
    SpuOutputLevels a;
    spuOutputLevels(&a);
    char value[32];
    if (opt::row(N_("Audio queue"))) {
        if (!a.open) {
            hint("No sound output yet.");
        } else {
            snprintf(value, sizeof value, "%.1f ms", framesMs(a.queued));
            opt::plainValue(value);
            hint("%d frames now, %.1f ms on average%s; ceiling %.0f ms.", a.queued, framesMs(a.average),
                 a.prefilling ? " (filling its reserve)" : "", framesMs(a.max));
        }
    }
    if (opt::row(N_("Audio target"))) { // (measured, no setting: its reset would be Latency's)
        if (!a.open) {
            hint("No sound output yet.");
        } else {
            snprintf(value, sizeof value, "%.0f ms", framesMs(a.target));
            opt::plainValue(value);
            int grown = a.target - a.base;
            if (grown > 0)
                hint("audio_latency %.0f ms, grown %.0f ms by underruns (shrinks again after half a minute without one), "
                     "up to audio_latency_max %.0f ms.", framesMs(a.base), framesMs(grown), framesMs(a.max));
            else
                hint("audio_latency %.0f ms; underruns grow it up to audio_latency_max %.0f ms.", framesMs(a.base),
                     framesMs(a.max));
        }
    }
    if (opt::row(N_("Underruns"))) {
        snprintf(value, sizeof value, "%d", spuOutputStarved());
        opt::plainValue(value);
        hint("Since the game started: the device found the queue empty (a gap). %d pushes found it dry, %d lossy cuts.",
             spuOutputDryPushes(), spuOutputCuts());
    }
}

} // namespace

// ---- for a bug report (diagnostics.h) --------------------------------------------------------

std::string diagnosticsReport() {
    init();
    return diagnosticReport();
}

std::string diagnosticsFolder() {
    return logDir();
}

std::string diagnosticsSaveZip(const char* name, const std::vector<BackupReportFile>& files) {
    if (settingsPath() == nullptr) {
        SDL_SetError("no save folder in this run");
        return "";
    }
    const char separator = WINDOWS_PATHS ? '\\' : '/';
    const std::string folder = logDir() + separator + "reports";
    SDL_Time now = 0;
    SDL_DateTime at = {};
    SDL_GetCurrentTime(&now);
    SDL_TimeToDateTime(now, &at, true);
    char stamp[80];
    snprintf(stamp, sizeof stamp, "-%04d-%02d-%02d-%02d%02d%02d.zip", at.year, at.month, at.day, at.hour, at.minute, at.second);
    const std::string path = folder + separator + name + stamp;
    if (!SDL_CreateDirectory(folder.c_str()) || !backupWriteReportFiles(path.c_str(), files.data(), (int)files.size())) return "";
    return path;
}

// ---- the C side ------------------------------------------------------------------------------

// The overlay's setting (perf_overlay), for the options table (options.cpp): its row, the changed
// marker and the resets.
extern "C" int diagnosticsOverlay(void) {
    init();
    return s.overlay ? 1 : 0;
}

extern "C" void diagnosticsSetOverlay(int on) {
    init();
    setOverlay(on != 0);
}

// The extras (port/src/extras/shell.cpp, their own event loop): the A/B key is a viewer's
// Stock / Enhanced there. 1 when the key is replacements_ab_key.
extern "C" int diagnosticsReplacementsKey(int scancode, int mod) {
    init();
    readKeys();
    return hotkeyMatches(s.abKey, scancode, mod) ? 1 : 0;
}

extern "C" int diagnosticsHotkey(int scancode, int mod) {
    init();
    readKeys();
    if (hotkeyMatches(s.overlayKey, scancode, mod)) {
        setOverlay(!s.overlay);
        presentNotice(s.overlay ? N_("Performance overlay on") : N_("Performance overlay off"));
        return 1;
    }
    if (hotkeyMatches(s.logKey, scancode, mod)) {
        if (s.log.isOpen()) stopLog();
        else startLog();
        return 1;
    }
    if (hotkeyMatches(s.abKey, scancode, mod)) {
        setReplacements(!textureReplacementsShown());
        return 1;
    }
    if (hotkeyMatches(reportKey, scancode, mod)) {
        saveDiagnosticReport();
        return 1;
    }
    return 0;
}

extern "C" int diagnosticsOverlayText(char* out, int size) {
    init();
    if (size <= 0) return 0;
    out[0] = '\0';
    bool hidden = !textureReplacementsShown();
    if ((!s.overlay && !hidden && !s.log.isOpen()) || uiIsOpen()) return 0;
    int at = 0;
#define put(...) (void)(at < size ? at += snprintf(out + at, (size_t)(size - at), __VA_ARGS__) : 0)
    if (s.overlay) {
        Window w = lastSecond();
        if (w.n == 0) {
            put("PERF: STARTING\n");
        } else {
            put("FRAME %.2f MS WORST %.2f (%.1f/S)\n", w.wall, w.wallWorst, w.span > 0 ? w.n * 1000.0 / w.span : 0.0);
            put("CPU %.2f WORST %.2f GAME %.2f\n", w.cpu, w.cpuWorst, w.game);
            put("GP0 %.2f SPANS %.2f CACHE %.2f\n", w.kinds[CPU_GP0], w.kinds[CPU_SPANS], w.kinds[CPU_CACHE]);
            double between = w.kinds[CPU_BKEEP] + w.kinds[CPU_BMEM] + w.kinds[CPU_BDRAW] + w.kinds[CPU_BPUT];
            put("SPU %.2f PRESENT %.2f STATE %.2f", w.kinds[CPU_SPU], w.kinds[CPU_PRESENT], w.kinds[CPU_STATE]);
            if (between > 0) put(" BETWEEN %.2f", between);
            put("\n");
            if (w.gpuN) put("GPU %.2f WAIT %.2f IDLE %.2f\n", w.gpu, w.kinds[CPU_GPUWAIT], w.idle);
            else put("GPU - WAIT %.2f IDLE %.2f\n", w.kinds[CPU_GPUWAIT], w.idle);
            SpuOutputLevels a;
            spuOutputLevels(&a);
            if (a.open) put("AUDIO %.0f/%.0f MS UNDERRUNS %d\n", framesMs(a.queued), framesMs(a.target), spuOutputStarved());
            else put("AUDIO - UNDERRUNS %d\n", spuOutputStarved());
            put("LATE %d STARVED %d DRY %d\n", w.late, w.starved, w.dry);
            put("PACK LOAD %.2f WORST %.2f SYNC %llu LATE %llu\n", w.kinds[CPU_LOAD], w.loadWorst,
                (unsigned long long)w.gameLoads, (unsigned long long)w.celLate);
        }
    }
    if (hidden) put("REPLACEMENTS HIDDEN (A/B)\n");
    if (s.log.isOpen()) put("PERF LOG %u VBLANKS\n", s.log.vblanks());
#undef put
    if (at >= size) at = size - 1;
    while (at > 0 && out[at - 1] == '\n') out[--at] = '\0';
    return out[0] != '\0';
}

// ---- the menu --------------------------------------------------------------------------------

void diagnosticsPerfRows() {
    init();
    readKeys();
    // The options table's row (Off, On), naming the hotkey's setting too; the hotkey said after it.
    if (opt::specRow("perf_overlay")) {
        if (opt::indexing())
            hint("Over the game while this menu is closed: the last second's frame time, the CPU's time and its parts, "
                 "the GPU's time and the wait for it, the audio queue, underruns and the pack decodes. Hotkey: %s "
                 "(perf_overlay_key).", hotkeyLabel(s.overlayKey).text);
        else
            hint("Show frame times, CPU, GPU and audio statistics while playing. Hotkey: %s", hotkeyLabel(s.overlayKey).text);
    }
    if (!opt::beginSubmenu("diagnostics", N_("Diagnostics"))) return;
    if (opt::settingRow("perf_log_key")) {
        char label[96];
        snprintf(label, sizeof(label), "%s###diag_log", s.log.isOpen() ? tr("Stop recording") : tr("Start recording"));
        opt::stackIfTooWide({label, tr("Save diagnostic ZIP")});
        if (!opt::indexing() && opt::actionRow({{label}}) == 0) {
            if (s.log.isOpen()) stopLog();
            else startLog();
        }
        if (s.log.isOpen()) {
            hint("Recording %u vblanks to %s", s.log.vblanks(), s.log.path().c_str());
        } else if (!s.log.summary().empty()) {
            hint("Written to %s:", s.log.path().c_str());
            for (const std::string& l : s.log.summary()) hint("%s", l.c_str());
        } else if (!s.logError.empty()) {
            hint("%s", s.logError.c_str());
        }
        hint("Every vblank's timing, GPU time, audio queue, field and screen in perf-<date>.log beside settings.ini, "
             "with a summary when it stops. Hotkey: %s (perf_log_key).", hotkeyLabel(s.logKey).text);
    }
    const char* const aboutZip =
        N_("Shift+F2. Without logs: the version, your system, the graphics chip and its driver, the disc's release, the "
           "settings you changed, where you are in the game, some numbers about this run, and recent timings if the "
           "performance overlay or log is on. For a bug report: System > Report a problem.");
    if (opt::row("Diagnostic ZIP", nullptr, 0, aboutZip)) {
        opt::stackIfTooWide({s.log.isOpen() ? tr("Stop recording") : tr("Start recording"), tr("Save diagnostic ZIP")});
        if (!opt::indexing() && opt::actionRow({{tr("Save diagnostic ZIP")}}) == 0) saveDiagnosticReport();
        if (opt::indexing()) hint(aboutZip);
        else hint("Shift+F2 saves system, settings and performance details locally. No logs are included.");
    }
    audioRows();
    opt::endSubmenu();
}

// ---- the packs page --------------------------------------------------------------------------

namespace {

struct Counts {
    long png = 0, pose = 0, other = 0;
};
struct Walk {
    Counts* c;
    int depth;
};

SDL_EnumerationResult SDLCALL countEntry(void* user, const char* dirname, const char* name) {
    Walk* w = (Walk*)user;
    size_t n = strlen(name);
    auto ends = [&](const char* suffix) {
        size_t k = strlen(suffix);
        return n >= k && SDL_strcasecmp(name + n - k, suffix) == 0;
    };
    if (ends(".png")) w->c->png++;
    else if (ends(".pose")) w->c->pose++;
    else if (strchr(name, '.') == nullptr && w->depth < 3) {
        std::string path = std::string(dirname) + name;
        SDL_PathInfo info;
        if (SDL_GetPathInfo(path.c_str(), &info) && info.type == SDL_PATHTYPE_DIRECTORY) {
            Walk deeper = {w->c, w->depth + 1};
            SDL_EnumerateDirectory(path.c_str(), countEntry, &deeper);
        } else {
            w->c->other++;
        }
    } else {
        w->c->other++;
    }
    return SDL_ENUM_CONTINUE;
}

Counts countFiles(const std::string& dir) {
    Counts c;
    Walk w = {&c, 0};
    if (!dir.empty()) SDL_EnumerateDirectory(dir.c_str(), countEntry, &w);
    return c;
}

std::string readText(const std::string& path, size_t limit) {
    size_t n = 0;
    void* data = SDL_LoadFile(path.c_str(), &n);
    if (data == nullptr) return std::string();
    std::string text((const char*)data, std::min(n, limit));
    SDL_free(data);
    return text;
}

std::string fileDate(const std::string& path) {
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(path.c_str(), &info)) return std::string();
    time_t t = (time_t)(info.modify_time / 1000000000);
    struct tm tmv;
#ifdef _WIN32
    localtime_s(&tmv, &t);
#else
    localtime_r(&t, &tmv);
#endif
    char out[32];
    strftime(out, sizeof(out), "%Y-%m-%d %H:%M", &tmv);
    return out;
}

long countOf(const std::string& text, const char* needle) {
    long n = 0;
    for (size_t at = text.find(needle); at != std::string::npos; at = text.find(needle, at + 1)) n++;
    return n;
}

// The sum of the numbers after each "key": in a JSON text (merge.json's poses and cel_maps).
long sumOf(const std::string& text, const char* key) {
    long sum = 0;
    for (size_t at = text.find(key); at != std::string::npos; at = text.find(key, at + 1)) {
        size_t colon = text.find(':', at);
        if (colon != std::string::npos) sum += strtol(text.c_str() + colon + 1, nullptr, 10);
    }
    return sum;
}

struct Ini {
    std::string name, author, version, date; // date: the file's ("" no file)
};
Ini readIni(const std::vector<std::string>& candidates) {
    Ini ini;
    for (const std::string& p : candidates) {
        std::string text = readText(p, 8192);
        if (text.empty()) continue;
        ini.date = fileDate(p);
        size_t at = 0;
        while (at < text.size()) {
            size_t end = text.find('\n', at);
            std::string line = text.substr(at, end == std::string::npos ? std::string::npos : end - at);
            at = end == std::string::npos ? text.size() : end + 1;
            size_t eq = line.find('=');
            if (eq == std::string::npos || line[0] == '#' || line[0] == ';') continue;
            auto trim = [](std::string v) {
                while (!v.empty() && (v.back() == '\r' || v.back() == ' ' || v.back() == '\t')) v.pop_back();
                size_t b = v.find_first_not_of(" \t");
                return b == std::string::npos ? std::string() : v.substr(b);
            };
            std::string k = trim(line.substr(0, eq)), v = trim(line.substr(eq + 1));
            if (k == "name") ini.name = v;
            else if (k == "author") ini.author = v;
            else if (k == "version") ini.version = v;
        }
        break;
    }
    return ini;
}

enum Library { LIB_TEXTURES, LIB_SPRITES, LIB_GLYPHS, LIB_PORTRAITS, LIB_UI, LIBS };
const char* const libTitles[LIBS] = {N_("Field textures"), N_("Field sprites"), N_("Lettering"), N_("Portraits"),
                                     N_("Cel HUD and icons")};
const char* const libKeys[LIBS] = {"texture_pack", "sprite_packs", "glyph_packs", "portrait_packs", "ui_packs"};

// What a library's files hold, read when one of its rows first shows it (libraryFiles).
struct PackInfo {
    int reloads = -1;         // packReloads() as they were read
    int language = -1;        // the menu's as the facts were written
    uint64_t portraitGen = 0; // PortraitPackStats.generation as LIB_PORTRAITS was read
    std::string folder;
    Ini ini;
    std::vector<std::string> facts;
};
PackInfo libs[LIBS];

void scan(int lib, const std::string& folder) {
    PackInfo& p = libs[lib];
    p = PackInfo();
    p.reloads = packReloads();
    p.language = l10nLanguage();
    p.folder = folder;
    if (lib == LIB_PORTRAITS) {
        PortraitPackStats st;
        portraitPackStats(&st);
        p.portraitGen = st.generation;
    }
    if (folder.empty()) return;
    char line[512], path[4096];
    const bool there = texturePackVersionDir(folder.c_str(), path, sizeof(path)) != 0;
    const std::string dir = path; // its folder for this disc (or the other release's)
    switch (lib) {
    case LIB_TEXTURES: {
        p.ini = readIni({dir + "/pack.ini", folder + "/pack.ini"});
        if (!there) break;
        Counts c = countFiles(dir);
        std::string rooms = readText(dir + "/rooms.txt", 1u << 24);
        std::vector<int> fields;
        long pages = 0;
        for (size_t at = 0; at < rooms.size();) {
            size_t end = rooms.find('\n', at);
            int field;
            if (sscanf(rooms.c_str() + at, "%d", &field) == 1) {
                pages++;
                if (std::find(fields.begin(), fields.end(), field) == fields.end()) fields.push_back(field);
            }
            at = end == std::string::npos ? rooms.size() : end + 1;
        }
        snprintf(line, sizeof(line), tr("%ld PNG images; rooms.txt: %ld pages for %zu fields"), c.png, pages, fields.size());
        p.facts.push_back(line);
        if (!rooms.empty()) p.facts.push_back("rooms.txt " + fileDate(dir + "/rooms.txt"));
        break;
    }
    case LIB_SPRITES: {
        p.ini = readIni({folder + "/pack.ini"});
        if (!there) break;
        std::string parts = readText(folder + "/parts.tsv", 1u << 26);
        long cels = 0, distinct = 0;
        std::string last;
        for (size_t at = 0; at < parts.size();) {
            size_t end = parts.find('\n', at);
            std::string row = parts.substr(at, end == std::string::npos ? std::string::npos : end - at);
            at = end == std::string::npos ? parts.size() : end + 1;
            if (row.empty() || row[0] == '#') continue;
            std::string part = row.substr(0, row.find_first_of("\t "));
            cels++;
            if (part != last) distinct++, last = part;
        }
        Counts c = countFiles(dir);
        snprintf(line, sizeof(line), tr("parts.tsv: %ld parts, %ld cels; %ld cel maps, %ld poses"), distinct, cels,
                 c.png - c.pose, c.pose);
        p.facts.push_back(line);
        std::string merge = readText(folder + "/merge.json", 1u << 26);
        if (!merge.empty()) {
            snprintf(line, sizeof(line), tr("merge.json (%s): %ld merged sets, %ld poses, %ld cel maps"),
                     fileDate(folder + "/merge.json").c_str(), countOf(merge, "\"pack\""), sumOf(merge, "\"poses\""),
                     sumOf(merge, "\"cel_maps\""));
            p.facts.push_back(line);
        }
        std::string prov = readText(folder + "/provenance.json", 1u << 26);
        if (!prov.empty()) {
            snprintf(line, sizeof(line), tr("provenance.json (%s): %ld replacements"),
                     fileDate(folder + "/provenance.json").c_str(), countOf(prov, "\"key\""));
            p.facts.push_back(line);
        }
        break;
    }
    case LIB_GLYPHS: {
        p.ini = readIni({folder + "/pack.ini", dir + "/pack.ini"});
        if (!there) break;
        Counts c = countFiles(dir);
        snprintf(line, sizeof(line), tr("%ld glyph maps"), c.png);
        p.facts.push_back(line);
        static const char* const provenance[] = {"provenance.json", "provenance-sheets.json", "provenance-bios.json"};
        for (const char* f : provenance) {
            std::string text = readText(folder + "/" + f, 1u << 26);
            if (text.empty()) continue;
            snprintf(line, sizeof(line), tr("%s (%s): %ld glyphs"), f, fileDate(folder + "/" + f).c_str(), countOf(text, "\"key\""));
            p.facts.push_back(line);
        }
        break;
    }
    case LIB_PORTRAITS: {
        for (int i = 1; i < portraitPackCount(); i++) {
            const PortraitSet* set = portraitPackSet(i);
            Counts c;
            if (texturePackVersionDir((folder + "/" + set->id).c_str(), path, sizeof(path))) c = countFiles(path);
            snprintf(line, sizeof(line), tr("%s: %s%s%s, %ld pictures"), set->id, set->name, set->author[0] ? tr(" by ") : "",
                     set->author, c.png);
            p.facts.push_back(line);
        }
        break;
    }
    case LIB_UI: {
        p.ini = readIni({folder + "/pack.ini"});
        static const int scales[] = {2, 4, 8};
        for (int sc : scales) {
            snprintf(path, sizeof(path), "/cel-%dx/%s/sprites.txt", sc, texturePackVersion()); // (its own disc's alone)
            std::string list = readText(folder + path, 1u << 16);
            if (list.empty()) continue;
            long n = 0;
            for (size_t at = 0; at < list.size();) {
                size_t end = list.find_first_of("\r\n", at);
                std::string row = list.substr(at, end == std::string::npos ? std::string::npos : end - at);
                at = end == std::string::npos ? list.size() : end + 1;
                size_t b = row.find_first_not_of(" \t");
                if (b != std::string::npos && row[b] != '#') n++;
            }
            snprintf(line, sizeof(line), tr("cel %dx: %ld sprites"), sc, n);
            p.facts.push_back(line);
        }
        break;
    }
    }
}

// A library's files: read when a row first shows them, and again after a reload, in another folder or in another
// language. Not for the Search page's index, which would read every library's at the first letter typed.
const PackInfo& libraryFiles(int lib) {
    PackInfo& p = libs[lib];
    if (opt::indexing() && !opt::reading()) return p;
    const std::string folder = packFolder(libKeys[lib]);
    bool stale = p.reloads != packReloads() || p.folder != folder || p.language != l10nLanguage();
    if (!stale && lib == LIB_PORTRAITS) {
        PortraitPackStats st;
        portraitPackStats(&st);
        stale = p.portraitGen != st.generation;
    }
    if (stale) scan(lib, folder);
    return p;
}

// A library, a part of its category (its rows have the same names in each: the Search page tells them apart by it).
void library(int lib) {
    const char* key = libKeys[lib];
    opt::part(libTitles[lib]);
    if (opt::row(N_("Folder"))) {
        const std::string folder = packFolder(key);
        pathText(folder.empty() ? nullptr : folder.c_str(), "none");
        hint("Beside the executable: %s (%s in settings.ini names another).", packDefaultFolder(key).c_str(), key);
    }
    if (lib != LIB_PORTRAITS && opt::row(N_("Pack"))) { // (each portrait set has a name of its own: Contents)
        const Ini& ini = libraryFiles(lib).ini;
        if (ini.author.empty()) {
            opt::plainValue(ini.name.empty() ? "-" : (ini.name + (ini.version.empty() ? "" : " " + ini.version)).c_str());
        } else {
            opt::leftAlign();
            ImGui::AlignTextToFramePadding();
            textLines(ini.name.empty() ? "-" : (ini.name + (ini.version.empty() ? "" : " " + ini.version)).c_str());
            textLines(ini.author.c_str());
        }
        if (!ini.date.empty()) hint("From its pack.ini (%s).", ini.date.c_str());
        else hint("A pack.ini in its folder gives a pack its name, its author and its version.");
    }
    if (opt::row(N_("Contents"))) {
        const std::vector<std::string>& facts = libraryFiles(lib).facts;
        if (facts.empty()) {
            opt::plainValue("-");
        } else if (facts.size() == 1) {
            opt::plainValue(facts[0].c_str());
        } else {
            opt::leftAlign();
            ImGui::AlignTextToFramePadding();
            for (const std::string& f : facts) textLines(f.c_str());
        }
        hint("Counted from the pack's files when this page first showed, and after each reload.");
    }
    if (opt::settingRow(key, nullptr, false)) { // (the setting's own row is in Pack folders)
        static const char* const names[] = {N_("Off"), N_("On")};
        int v = packFolder(key).empty() ? 0 : 1;
        char id[32];
        snprintf(id, sizeof(id), "##diag_use%d", lib);
        int c = dropdown(id, names, 2, v);
        if (c != v) packSwitch(key, c == 1);
        packStatus(key);
        overrideNote(key);
    }
    if (opt::row(N_("Reload"))) {
        char label[96];
        snprintf(label, sizeof(label), "%s##diag_reload%d", tr("Read the files again"), lib);
        if (!opt::indexing() && opt::actionRow({{label}}) == 0) packReload(key);
        packStatus(key);
        if (lib == LIB_TEXTURES || lib == LIB_SPRITES || lib == LIB_GLYPHS)
            hint("Field textures, sprites and lettering are read again together.");
    }
}

} // namespace

void diagnosticsPacksPage() {
    init();
    readKeys();
    replacementsRow();
    for (int lib = 0; lib < LIBS; lib++) library(lib);
}
