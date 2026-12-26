// What a report takes from the game (ui/reportfiles.cpp): the texts for its ZIP, with the logs only if the player
// leaves them in and never with a folder of the player's in them, the newest crash, and the form's facts. The logs and
// settings.ini are real, in the scratch folder that comes as the argument. The disc, the system and the ZIP itself are
// stand-ins (system/test/backuptest.c writes one).
#include <SDL3/SDL.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "ui/diagnostics.h"
#include "ui/options.h"
#include "ui/reportfiles.h"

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

static int checks, failures;
#include "test/check.h"

// ---- the game ----

static std::string saves;                         // the save folder
static std::map<std::string, std::string> zipped; // the ZIP's texts by their names
static const char DISC[] = "/mnt/Discs/PS1 of Jo/Xenogears (Disc 1).bin";
static const char CRASH[] = "xenogears: the game crashed: SIGSEGV (a bad memory access) at address 0x18\n"
                            "    2026.12.24.0 (tarball), US, the Enhanced engine, Linux\n"
                            "    showing: battle, field 112\n"
                            "    #00 pc 00000000001a2b3c  xenogears\n"
                            "xenogears: the end of the crash\n";
static bool discIn = true;

const char* crashLogFile(void) {
    static std::string file;
    file = saves + "/last-crash.log";
    return file.c_str();
}
const char* cdSwapPath(int which) { return which == 0 && discIn ? DISC : nullptr; }
int cdDiscSectorCount(void) { return discIn ? 300000 : 0; }
int cdDiscIsJapanese(void) { return 0; }
int cdBootDiscNumber(void) { return 1; }
int cdDiscCooked(void) { return 1; }
const char* kromPath(void) { return nullptr; }
const PortDataReport* portDataReport(void) {
    static PortDataReport report;
    report.changes = 2;
    return &report;
}
int engineThis(void) { return 0; }
const char* engineTitle(int) { return "Enhanced"; }
const char* releaseVersion(void) { return "2026.12.25.0"; }
ReleaseKind releaseKind(void) { return ReleaseKind(); }
const char* releasePlatform(void) { return ""; }
const char* releaseKindName(ReleaseKind) { return "tarball"; }
void sysinfoLine(char* out, size_t size) { SDL_strlcpy(out, "Linux, 8 CPUs, a graphics chip", size); }

const char* menu::opt::changedList(std::vector<std::string>& out) {
    out = {"aspect=16:9"};
    return "Sharp";
}
std::string diagnosticsReport() { return "engine=enhanced\n"; }
std::string diagnosticsFolder() { return saves; }
std::string diagnosticsSaveZip(const char* name, const std::vector<BackupReportFile>& files) {
    EXPECT(std::string(name) == "xenogears-report");
    zipped.clear();
    for (const BackupReportFile& f : files) zipped[f.name] = std::string((const char*)f.data, f.size);
    EXPECT(zipped.size() == files.size() && zipped["report.txt"] == diagnosticsReport());
    return saves + "/reports/xenogears-report.zip";
}

// A file in the save folder, last written so many hours ago.
static void write(const char* name, const std::string& text, int hours = 0) {
    const std::filesystem::path path = std::filesystem::path(saves) / name;
    std::ofstream(path, std::ios::binary) << text;
    std::filesystem::last_write_time(path, std::filesystem::file_time_type::clock::now() - std::chrono::hours(hours));
}

// ---- the checks ----

// Every folder of the player's is "*": the save folder, the disc's, one from settings.ini with its own name (a line by
// itself does not show that it is a folder's), and one that the game does not know of.
static void logs() {
    const std::string pack = saves + "/Jo's drawings";
    std::filesystem::create_directory(pack);
    settingsSet("texture_pack", pack.c_str());
    write("last-run.log", "xenogears: settings from " + saves + "/settings.ini\n"
                          "disc: opened " + DISC + "\n"
                          "texture pack: 12 pictures in " + pack + "\n"
                          "shader: /data/anneliese/glow.slangp\n");
    EXPECT(menu::reportSave(true, "") == saves + "/reports/xenogears-report.zip");
    EXPECTF(zipped["last-run.log"] == "xenogears: settings from */settings.ini\n"
                                      "disc: opened */Xenogears (Disc 1).bin\n"
                                      "texture pack: 12 pictures in *\n"
                                      "shader: */glow.slangp\n", "%s", zipped["last-run.log"].c_str());
    EXPECT(zipped.size() == 2);

    // An online game's while it is less than a day old, and a crash's.
    write("last-run-netplay.log", "netplay: from /data/anneliese/x\n", 23);
    menu::reportSave(true, std::string("disc: opened ") + DISC + "\n" + CRASH);
    EXPECT(zipped.size() == 4 && zipped["last-run-netplay.log"] == "netplay: from */x\n");
    EXPECT(zipped["last-crash.log"] == std::string("disc: opened */Xenogears (Disc 1).bin\n") + CRASH);
    write("last-run-netplay.log", "netplay: from /data/anneliese/x\n", 25);
    menu::reportSave(true, "");
    EXPECT(zipped.size() == 2 && zipped.count("last-run.log"));

    menu::reportSave(false, CRASH); // the player took the logs out: a crash's too
    EXPECT(zipped.size() == 1);
}

static void newestCrash() {
    EXPECT(menu::reportCrash().log.empty());
    write("last-crash.log", CRASH, 13 * 24);
    const menu::ReportCrash crash = menu::reportCrash();
    EXPECTF(crash.log == CRASH && crash.when.size() == 16 && crash.when[4] == '-' && crash.when[13] == ':', "%s",
            crash.when.c_str());
    write("last-crash.log", CRASH, 15 * 24);
    EXPECT(menu::reportCrash().log.empty());
    write("last-crash.log", "xenogears: a message\n");
    EXPECT(menu::reportCrash().log.empty());
}

static void facts() {
    std::string crashed;
    menu::ReportFacts f = menu::reportFacts("", crashed);
    EXPECT(f.commit == "2026.12.25.0 (tarball)" && f.engine == "Enhanced" && f.title.empty() && crashed.empty());
    EXPECTF(f.version == "US (SLUS-00664), disc 1, modified disc, 2048-byte image", "%s", f.version.c_str());
    EXPECT(f.preset == "Sharp" && f.settings.size() == 1);
    f = menu::reportFacts(CRASH, crashed); // of the version that crashed, not of the one that runs now
    EXPECT(f.commit == "2026.12.24.0 (tarball)" && crashed == "2026.12.24.0 xenogears+0x1a2b3c");
    discIn = false;
    EXPECT(menu::reportFacts("", crashed).version == "no disc");
}

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    saves = argv[1];
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_DATA_DIR", argv[1], true);
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XG_SETTINGS", (saves + "/settings.ini").c_str(), true);

    newestCrash();
    logs();
    facts();

    std::printf("report files: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
