// A bug report's facts and its ZIP (reportfiles.h):
//
//   report.txt             the port, the system, the disc and the changed settings (diagnostics.h)
//   last-run.log           this run's messages
//   last-run-netplay.log   an online game's, which keeps its own: while they are less than a day old
//   last-crash.log         for a report about a crash
//
// The logs only if the player leaves them in, each as a copy without the folders of the player's files (reportform.h
// shortenedLog). A report is public.

#include <SDL3/SDL.h>
#include <stdio.h>

#include <string>
#include <utility>
#include <vector>

#include "buildrev.h"
#include "diagnostics.h"
#include "options.h"
#include "reportfiles.h"

extern "C" {
#include "cd/cd.h"
#include "system/crashlog.h"
#include "system/engine.h"
#include "system/gamedata.h"
#include "system/release.h"
#include "system/settings.h"
#include "system/sysinfo.h"
#include "system/system.h"
}

namespace menu {

namespace {

constexpr SDL_Time DAY = 86400 * SDL_NS_PER_SECOND;

// A file's text, "" when it cannot be read. (fopen shares the file with whoever writes it, on every system: this run's
// log is still open.)
std::string readFile(const std::string& path) {
    std::string text;
    FILE* f = fopen(path.c_str(), "rb");
    if (f == nullptr) return text;
    char part[16384];
    for (size_t n; (n = fread(part, 1, sizeof part, f)) > 0;) text.append(part, n);
    fclose(f);
    return text;
}

// When a file was written, 0 when there is none.
SDL_Time writtenAt(const std::string& path) {
    SDL_PathInfo info;
    return SDL_GetPathInfo(path.c_str(), &info) && info.type == SDL_PATHTYPE_FILE ? info.modify_time : 0;
}

bool within(SDL_Time written, SDL_Time age) {
    SDL_Time now = 0;
    SDL_GetCurrentTime(&now);
    return now - written < age;
}

// The folders of the player's files that the game knows of: what is in the drive, and what settings.ini names.
std::vector<std::string> knownFolders() {
    static const char* const keys[] = {
        "disc",           "disc2",          "bios",             "card1",              "card2",
        "japanese_disc1", "japanese_disc2", "text_other_disc1", "text_other_disc2",   "text_image1",
        "text_image2",    "movie_image1",   "movie_image2",     "menu_jp_disc",       "texture_pack",
        "beetle_pack",    "ui_packs",       "sprite_packs",     "glyph_packs",        "portrait_packs",
        "texture_dump",   "extras_export",  "present_shader",   "present_shader_dir", "present_movie_shader",
    };
    std::vector<std::string> folders;
    const auto add = [&](const char* path) { // a file, or a folder
        SDL_PathInfo info;
        if (path == nullptr) return;
        const bool folder = SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_DIRECTORY;
        folders.push_back(folder ? path : folderOf(path));
    };
    add(cdSwapPath(0));
    add(cdSwapPath(1));
    add(kromPath());
    for (const char* key : keys) add(settingsGet(key));
    char* saves = userFolder();
    add(saves);
    SDL_free(saves);
    folders.push_back(diagnosticsFolder());
    add(SDL_GetBasePath());
    return folders;
}

} // namespace

ReportCrash reportCrash() {
    const std::string path = crashLogFile();
    const SDL_Time written = writtenAt(path);
    SDL_DateTime at;
    if (!within(written, 14 * DAY) || !SDL_TimeToDateTime(written, &at, true)) return {};
    const std::string log = readFile(path);
    if (lastCrash(log).empty()) return {};
    char when[80];
    snprintf(when, sizeof when, "%04d-%02d-%02d %02d:%02d", at.year, at.month, at.day, at.hour, at.minute);
    return {log, when};
}

ReportFacts reportFacts(const std::string& crashLog, std::string& crashId) {
    ReportFacts f;
    f.commit = std::string("development build ") + buildRevision();
    if (releaseVersion()[0] != '\0') {
        f.commit = std::string(releaseVersion()) + " (" + releaseKindName(releaseKind());
        if (releasePlatform()[0] != '\0') f.commit += std::string(", ") + releasePlatform();
        f.commit += ")";
    }
    // The disc in the drive, not the release this build is of. Its image's name stays out.
    f.version = "no disc";
    if (cdDiscSectorCount() > 0) {
        f.version = cdDiscIsJapanese() ? "Japanese (SLPS-01160)" : "US (SLUS-00664)";
        f.version += ", disc " + std::to_string(cdBootDiscNumber());
        if (portDataReport()->changes > 0) f.version += ", modified disc";
        if (cdDiscCooked()) f.version += ", 2048-byte image";
    }
    f.engine = engineTitle(engineThis());
    char system[1024];
    sysinfoLine(system, sizeof system);
    f.system = system;
    f.preset = opt::changedList(f.settings);
    readCrash(crashLog, f, crashId);
    return f;
}

std::string reportSave(bool logs, const std::string& crashLog) {
    std::vector<std::pair<const char*, std::string>> texts = {{"report.txt", diagnosticsReport()}};
    if (logs) {
        const std::vector<std::string> folders = knownFolders();
        const char* home = SDL_GetUserFolder(SDL_FOLDER_HOME);
        const auto add = [&](const char* name, const std::string& log) {
            if (!log.empty()) texts.push_back({name, shortenedLog(log, folders, home != nullptr ? home : "")});
        };
        const std::string here = diagnosticsFolder() + "/", online = here + "last-run-netplay.log";
        add("last-run.log", readFile(here + "last-run.log"));
        if (within(writtenAt(online), DAY)) add("last-run-netplay.log", readFile(online));
        add("last-crash.log", crashLog);
    }
    std::vector<BackupReportFile> files;
    for (const auto& [name, text] : texts) files.push_back({name, text.data(), text.size()});
    return diagnosticsSaveZip("xenogears-report", files);
}

} // namespace menu
