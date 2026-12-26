// "Report a problem" (ui/reportform.h): the form's address for usual facts byte for byte, and for facts made up to
// break it; what is read from a crash's lines; and a log's copy without the player's folders.

#include "ui/reportform.h"

#include <stdio.h>
#include <string.h>

#include <map>
#include <string>
#include <vector>

static int checks, failures;
#include "test/check.h"

using namespace menu;

#define EXPECT_TEXT(got, expected) EXPECTF((got) == (expected), "\n  got      %s\n  expected %s", (got).c_str(), \
                                           std::string(expected).c_str())

namespace {

// ---- the address read back, as the form's site does ----

bool decode(const std::string& text, std::string& out) {
    out.clear();
    for (size_t i = 0; i < text.size(); i++) {
        unsigned code = 0;
        if (text[i] == '+') {
            out += ' ';
        } else if (text[i] != '%') {
            out += text[i];
        } else {
            if (i + 2 >= text.size() || sscanf(text.c_str() + i, "%%%2X", &code) != 1) return false;
            out += (char)code;
            i += 2;
        }
    }
    return true;
}

// The address's fields. Counts a failure for one that is not whole, not the form's, or there twice.
std::map<std::string, std::string> fields(const std::string& address) {
    std::map<std::string, std::string> found;
    const std::string start = REPORT_FORM;
    EXPECTF(address.compare(0, start.size(), start) == 0, "%s", address.c_str());
    EXPECTF(address.find_first_of(" \t\r\n\"<>\\^`{|}") == std::string::npos, "%s", address.c_str());
    for (size_t at = start.size(); at < address.size();) {
        size_t end = std::min(address.find('&', at + 1), address.size());
        const std::string part = address.substr(at + 1, end - at - 1);
        const size_t equals = part.find('=');
        const std::string id = part.substr(0, equals);
        std::string value;
        EXPECTF(address[at] == '&' && equals != std::string::npos && decode(part.substr(equals + 1), value), "%s", part.c_str());
        bool ours = false;
        for (const char* known : REPORT_IDS) ours |= id == known;
        EXPECTF(ours && found.count(id) == 0, "%s", id.c_str());
        found[id] = value;
        at = end;
    }
    return found;
}

// ---- usual facts ----

const char* const normalReport =
    "https://github.com/EtherAura/xenogears-pc/issues/new?template=bug_report.yml&commit=2026.12.24.0+%28tarball%29"
    "&version=US+%28SLUS-00664%29,+disc+1&engine=Original&system=Fedora+Linux+42+%28KDE+Plasma+Desktop+Edition%29%3B"
    "+AMD+Radeon+RX+7800+XT+%28RADV+NAVI32%29,+Vulkan+1.4.328%3B+radv,+Mesa+25.3.1&settings=Preset:+Enhanced+"
    "%28Normal+Mode%29%0Arender_scale%3D4%0Ascene_msaa%3D4%0Aaspect%3D16:9%0Apresent_shader%3D%28custom%29";

const char* const crashReport =
    "https://github.com/EtherAura/xenogears-pc/issues/new?template=bug_report.yml&title=Crash:+SIGSEGV+in+"
    "xenogears%2B0x1a2b3c,+battle+%282026.12.24.0,+Linux%29&commit=2026.12.24.0+%28tarball%29&version=US+%28SLUS-00664"
    "%29,+disc+2&engine=Enhanced&system=SteamOS+3.8.14%3B+AMD+Custom+GPU+0405+%28RADV+VANGOGH%29,+Vulkan+1.4.305%3B+"
    "radv,+Mesa+25.2.4&settings=Preset:+Enhanced+%28Normal+Mode%29%0Arender_scale%3D2%0Aaspect%3D16:10&log=SIGSEGV+"
    "%28a+bad+memory+access%29+at+address+0x18,+on+the+game%27s+thread%0A+2026.12.24.0+%28tarball%29,+US,+the+Enhanced"
    "+engine,+Linux%0A+showing:+battle,+field+112,+vblank+48211,+803+s+after+the+start%0A%2300+pc+1a2b3c+xenogears+"
    "%28BuildId:+8f1c2ab34de5670912ab34cd56ef7890ab12cd34%29%0A%2301+pc+1a1f00+xenogears%0A%2302+pc+19fe44+xenogears"
    "%0A%2303+pc+88410+xenogears%0A%2304+pc+29ca8+libc.so.6%0A%2305+pc+29d65+libc.so.6";

#define GAME_ID " (BuildId: 8f1c2ab34de5670912ab34cd56ef7890ab12cd34)"
#define LIBC_ID " (BuildId: 0123456789abcdef0123456789abcdef01234567)"

const char* const linuxCrash =
    "xenogears: 2026.12.24.0 (tarball), US, the Enhanced engine, Linux\n"
    "cd: a message before it\n"
    "xenogears: the game crashed: SIGSEGV (a bad memory access) at address 0x18, on the game's thread\n"
    "    2026.12.24.0 (tarball), US, the Enhanced engine, Linux\n"
    "    showing: battle, field 112, vblank 48211, 803 s after the start\n"
    "    #00 pc 00000000001a2b3c  xenogears" GAME_ID "\n"
    "    #01 pc 00000000001a1f00  xenogears" GAME_ID "\n"
    "    #02 pc 000000000019fe44  xenogears" GAME_ID "\n"
    "    #03 pc 0000000000088410  xenogears" GAME_ID "\n"
    "    #04 pc 0000000000029ca8  libc.so.6\n"
    "    #05 pc 0000000000029d65  libc.so.6\n"
    "    #06 pc 0000000000001000  xenogears" GAME_ID "\n"
    "xenogears: the end of the crash\n"
    "a message after it\n";

ReportFacts deckFacts() {
    ReportFacts f;
    f.commit = "2027.01.02.0 (deb)"; // the game that runs now is a newer one
    f.version = "Japanese (SLPS-01160), disc 1";
    f.engine = "Original";
    f.system = "SteamOS 3.8.14; AMD Custom GPU 0405 (RADV VANGOGH), Vulkan 1.4.305; radv, Mesa 25.2.4";
    f.preset = "Enhanced (Normal Mode)";
    f.settings = {"render_scale=2", "aspect=16:10"};
    return f;
}

void usualFacts() {
    ReportFacts f;
    f.commit = "2026.12.24.0 (tarball)";
    f.version = "US (SLUS-00664), disc 1";
    f.engine = "Original";
    f.system = "Fedora Linux 42 (KDE Plasma Desktop Edition); AMD Radeon(TM) RX 7800 XT (RADV NAVI32), Vulkan 1.4.328; "
               "radv, Mesa 25.3.1";
    f.preset = "Enhanced (Normal Mode)";
    f.settings = {"render_scale=4", "scene_msaa=4", "aspect=16:9", "present_shader=(custom)"};
    EXPECT(strlen(normalReport) == 426);
    EXPECT_TEXT(reportAddress(f, REPORT_LIMIT), normalReport);
    EXPECT_TEXT(reportAddress(f, REPORT_QR_LIMIT), normalReport);
    f.preset = "";
    f.settings.clear();
    EXPECT_TEXT(fields(reportAddress(f, REPORT_LIMIT))["settings"], "Preset: none");
    f.version = "Japanese (SLPS-01160), disc 2, modified disc, 2048-byte image"; // nothing longer is said of a disc
    EXPECT_TEXT(fields(reportAddress(f, REPORT_LIMIT))["version"], f.version);

    f = deckFacts();
    std::string id;
    EXPECT(readCrash(linuxCrash, f, id));
    EXPECT_TEXT(id, "2026.12.24.0 xenogears+0x1a2b3c");
    EXPECT_TEXT(f.version, "US (SLUS-00664)");
    f.version += ", disc 2"; // the crash's lines do not say
    EXPECT(strlen(crashReport) == 850);
    EXPECT_TEXT(reportAddress(f, REPORT_LIMIT), crashReport);
    EXPECT_TEXT(reportAddress(f, REPORT_QR_LIMIT), crashReport);
}

// What goes first when there is too much of it.
void tooMuch() {
    ReportFacts f = deckFacts();
    std::string id;
    readCrash(linuxCrash, f, id);
    f.system += std::string(80, 'x');
    for (int i = 0; i < 200; i++) f.settings.push_back("setting_" + std::to_string(i) + "=1");
    const size_t lines = f.settings.size();
    std::map<std::string, std::string> got = fields(reportAddress(f, REPORT_LIMIT));
    size_t in = 0;
    for (char c : got["settings"]) in += c == '\n'; // the preset's line, then one each, then the last line
    EXPECTF(got["settings"].find("\nand " + std::to_string(lines - (in - 1)) + " more in report.txt") != std::string::npos,
            "%s", got["settings"].c_str());
    EXPECT(got["log"].find("#02") != std::string::npos && got["log"].find("#03") == std::string::npos);
    EXPECT(got["system"].size() > 120);

    // the first of each address that lacks it, as the limit goes down
    size_t noSettings = 0, oneCall = 0, shortSystem = 0, noLog = 0, noTitle = 0;
    for (size_t limit = REPORT_LIMIT; limit >= 100; limit -= 5) {
        const std::string address = reportAddress(f, limit);
        std::map<std::string, std::string> now = fields(address);
        if (address.size() > limit) break;
        if (noSettings == 0 && now["settings"].find("render_scale") == std::string::npos) noSettings = limit;
        if (oneCall == 0 && now["log"].find("#01") == std::string::npos) oneCall = limit;
        if (shortSystem == 0 && now["system"].size() <= 120) shortSystem = limit;
        if (noLog == 0 && now.count("log") == 0) noLog = limit;
        if (noTitle == 0 && now.count("title") == 0) noTitle = limit;
        EXPECT(now.count("commit") == 1 && now.count("version") == 1 && now.count("engine") == 1);
    }
    EXPECTF(noSettings > oneCall && oneCall > shortSystem && shortSystem > noLog && noLog > noTitle && noTitle > 0,
            "%zu %zu %zu %zu %zu", noSettings, oneCall, shortSystem, noLog, noTitle);
}

// ---- facts made up to break the address ----

void badFacts() {
    ReportFacts f;
    f.title = "Crash: ;'#+=()&title=another%0A";
    f.commit = "1.2.3 (tarball)&title=Mine&labels=bug&assignees=someone#top%26";
    f.version = "\xE3\x82\xBC\xE3\x83\x8E\xE3\x82\xAE\xE3\x82\xA2\xE3\x82\xB9 US \xE7\x89\x88 (/mnt/Games/Xenogears.cue)";
    f.engine = "Enhanced\r\n\r\n<script>";
    f.system = "Linux; /home/someone/gpu (R) \xF0\x9F\x8E\xAE C:\\Users\\someone\\driver, someone@example.org ? 100%% " +
               std::string(400, '#');
    f.preset = "../../etc/passwd";
    for (int i = 0; i < 200; i++) f.settings.push_back("key_" + std::to_string(i) + "=/home/someone/" + std::string(100, '('));
    f.crash = {std::string(1000, '='), "/a/b/c", "\\\\server\\share"};
    for (int i = 0; i < 20; i++) f.calls.push_back("#" + std::to_string(i) + " pc 0 /usr/lib/" + std::string(300, '+'));
    f.crash[0][5] = '\0';
    for (size_t limit : {REPORT_LIMIT, REPORT_QR_LIMIT}) {
        const std::string address = reportAddress(f, limit);
        EXPECTF(address.size() <= limit, "%zu", address.size());
        for (const auto& [id, value] : fields(address)) {
            EXPECTF(value.find_first_of("/\\@&?%~<>\r") == std::string::npos, "%s: %s", id.c_str(), value.c_str());
            for (char c : value) EXPECT(c == '\n' ? id == "settings" || id == "log" : c >= ' ' && c < 0x7f);
        }
    }
    EXPECT_TEXT(fields(reportAddress(f, REPORT_LIMIT))["commit"], "1.2.3 (tarball) title=Mine labels=bug assignees=someone#top");
    EXPECT_TEXT(fields(reportAddress(f, REPORT_LIMIT))["version"], "US ( mnt Games Xenogears.cue)");
    EXPECT_TEXT(plainWords("Intel(R) Arc(TM)  A770 (r)(tm)\t", 100), "Intel Arc A770");
    EXPECT_TEXT(plainWords("one two three", 8), "one two");
    // no facts, and no room for any: the form opens all the same
    EXPECT(fields(reportAddress(ReportFacts(), 0)).size() <= 1);
    f = ReportFacts();
    f.settings = {"a=1"};
    EXPECT_TEXT(reportAddress(f, REPORT_LIMIT), std::string(REPORT_FORM) + "&settings=Preset:+none%0Aa%3D1");
}

// ---- crashes ----

std::string crashTitle(const std::string& log) {
    ReportFacts f;
    std::string id;
    return readCrash(log, f, id) ? f.title : "(no crash)";
}

void crashes() {
    ReportFacts f = deckFacts();
    std::string id = "before";
    // Windows: no build IDs, the crash first in another file than the game's
    EXPECT(readCrash("xenogears: the game crashed: exception 0xc0000005 (access violation) reading 0x0, on the game's thread\r\n"
                     "    2026.12.24.0 (setup), JP, the Original engine, Windows\r\n"
                     "    showing: world map, field none, vblank 7, 0 s after the start\r\n"
                     "    #00 pc 0000000000000000  (no module)\r\n"
                     "    #01 pc 0000000000012345  ntdll.dll\r\n"
                     "    #02 pc 000000000011cf50  xenogears.exe\r\n"
                     "    #03 pc 000000000011c000  xenogears.exe\r\n"
                     "xenogears: the end of the crash\r\n", f, id));
    EXPECT_TEXT(f.title, "Crash: access violation in xenogears.exe+0x11cf50, world map (2026.12.24.0, Windows)");
    EXPECT_TEXT(f.commit, "2026.12.24.0 (setup)");
    EXPECT_TEXT(f.version, "Japanese (SLPS-01160)");
    EXPECT_TEXT(f.engine, "Original");
    EXPECT_TEXT(id, "2026.12.24.0 xenogears.exe+0x11cf50");
    EXPECT_TEXT(fields(reportAddress(f, REPORT_QR_LIMIT))["log"],
                "exception 0xc0000005 (access violation) reading 0x0, on the game's thread\n"
                " 2026.12.24.0 (setup), JP, the Original engine, Windows\n"
                " showing: world map, field none, vblank 7, 0 s after the start\n"
                "#00 pc 0 (no module)\n#01 pc 12345 ntdll.dll\n#02 pc 11cf50 xenogears.exe\n#03 pc 11c000 xenogears.exe");

    // an abort of a development build: the C library's words stay out, a function's name stays in
    EXPECT(readCrash("xenogears: the game crashed: SIGABRT (abort), on another thread Audio\n"
                     "    a development build (0123abcd), US, the Original engine, FreeBSD\n"
                     "    showing: menu, field 3, vblank 60, 1 s after the start\n"
                     "    the C library: /home/someone/game.c: free(): invalid pointer\n"
                     "    #00 pc 0000000000029ca8  libc.so.6 (abort+0x28)" LIBC_ID "\n"
                     "    #01 pc 0000000000029d65  libc.so.6 (free+0x5)" LIBC_ID "\n"
                     "    #02 pc 00000000001a2b3c  xenogears-enhanced (main+0x12)" GAME_ID "\n"
                     "xenogears: the end of the crash\n", f, id));
    EXPECT_TEXT(f.title, "Crash: SIGABRT in xenogears-enhanced+0x1a2b3c, menu (a development build, FreeBSD)");
    EXPECT_TEXT(f.commit, "a development build (0123abcd)");
    EXPECT(f.crash.size() == 3 && f.calls.size() == 3);
    EXPECT_TEXT(f.calls[0], "#00 pc 29ca8 libc.so.6 (abort+0x28)" LIBC_ID);
    EXPECT_TEXT(f.calls[1], "#01 pc 29d65 libc.so.6 (free+0x5)");
    EXPECT_TEXT(f.calls[2], "#02 pc 1a2b3c xenogears-enhanced (main+0x12)" GAME_ID);
    EXPECT_TEXT(crashTitle("xenogears: the game crashed: abort, on the game's thread\n"
                           "    2026.12.24.0 (zip), US, the Original engine, Windows\n"
                           "    showing: movie, field 1, vblank 9, 2 s after the start\n"),
                "Crash: abort, movie (2026.12.24.0, Windows)");
    EXPECT_TEXT(crashTitle("xenogears: the game crashed: exception 0xe06d7363, on another thread\n"), "Crash: exception 0xe06d7363");

    // six calls at most, but the game's own is looked for in all of them
    std::string deep = "xenogears: the game crashed: SIGBUS (a bad memory access) at an impossible address, on the game's thread\n"
                       "    2026.12.24.0 (deb), US, the Original engine, Linux\n    showing: start, vblank 0, 0 s after the start\n";
    for (int i = 0; i < 9; i++) deep += "    #0" + std::to_string(i) + " pc 0000000000000abc  libvulkan_test.so\n";
    f = ReportFacts();
    EXPECT(readCrash(deep + "    #09 pc 0000000000000def  xenogears\n", f, id));
    EXPECT_TEXT(f.title, "Crash: SIGBUS in xenogears+0xdef, start (2026.12.24.0, Linux)");
    EXPECT(f.calls.size() == 6);
    EXPECT_TEXT(crashTitle(deep), "Crash: SIGBUS in libvulkan_test.so+0xabc, start (2026.12.24.0, Linux)");

    // cut off: what the lines do not say stays as it was, and half a call is none
    const std::string whole = linuxCrash;
    f = deckFacts();
    EXPECT(readCrash(whole.substr(0, whole.find("    2026.12")), f, id));
    EXPECT_TEXT(f.title, "Crash: SIGSEGV");
    EXPECT_TEXT(f.commit, "2027.01.02.0 (deb)");
    EXPECT(id.empty() && f.crash.size() == 1 && f.calls.empty());
    EXPECT(readCrash(whole.substr(0, whole.find("gears" GAME_ID "\n    #02")), f, id));
    EXPECT(f.crash.size() == 3 && f.calls.size() == 1);
    EXPECT_TEXT(f.title, "Crash: SIGSEGV in xenogears+0x1a2b3c, battle (2026.12.24.0, Linux)");

    // two in one file: the last one
    EXPECT_TEXT(crashTitle(whole + "xenogears: the game crashed: SIGFPE (a bad calculation), on the game's thread\n"
                                   "a message of another thread\n"
                                   "    2026.12.25.1 (arch), JP, the Original engine, Linux\n"
                                   "    showing: battling, field 5, vblank 1, 1 s after the start\n"
                                   "    #00 pc 0000000000000040  xenogears" GAME_ID "\n"),
                "Crash: SIGFPE in xenogears+0x40, battling (2026.12.25.1, Linux)");
    // the C library's words stay out when a line before them is lost too
    f = ReportFacts();
    EXPECT(readCrash("xenogears: the game crashed: SIGABRT (abort), on the game's thread\n    2026.12.24.0 (deb), US, the Original "
                     "engine, Linux\n    the C library: /home/someone/game.c: free(): invalid pointer\n", f, id));
    EXPECT(f.crash.size() == 2);
    // a message that only speaks of one, and none at all
    EXPECT_TEXT(crashTitle(whole + "it said xenogears: the game crashed: no\n"),
                "Crash: SIGSEGV in xenogears+0x1a2b3c, battle (2026.12.24.0, Linux)");
    f = deckFacts();
    id = "before";
    EXPECT(!readCrash("a log without one\n", f, id) && !readCrash("", f, id) && f.title.empty() && id == "before");
}

// ---- logs ----

void logs() {
    const std::vector<std::string> folders = {"/mnt/Games/PS1/", "/mnt/Games/PS1/Xenogears (USA) (Disc 1)", "/opt/my packs",
                                              "/home/someone/.local/share/xenogears/", "/home/someone/PS1 (all), [new]", "/",
                                              "", ".", "discs"};
    const auto copy = [&](const char* log) { return shortenedLog(log, folders, "/home/someone"); };
    // folders the game knows, and what is in them
    EXPECT_TEXT(copy("cd: /mnt/Games/PS1/Xenogears (USA) (Disc 1)/Disc 1.cue\ncd: '/mnt/Games/PS1/Disc 2.cue', 2352 bytes\n"),
                "cd: */Disc 1.cue\ncd: '*/Disc 2.cue', 2352 bytes\n");
    EXPECT_TEXT(copy("texture pack: /opt/my packs has 3 pictures\nui: /mnt/Games/PS1/Xenogears (USA) (Disc 1): no font"),
                "texture pack: * has 3 pictures\nui: *: no font");
    EXPECT_TEXT(copy("disc: ~/PS1 (all), [new]/a.cue; the folder /opt/my packs"), "disc: */a.cue; the folder *");
    EXPECT_TEXT(copy("texture pack: ~/PS1 (all), [new] has 3 pictures"), "texture pack: * has 3 pictures");
    EXPECT_TEXT(copy("ui: Japanese dialogue font from /mnt/Games/PS1/Anna Berg/JP/Disc 1.bin"),
                "ui: Japanese dialogue font from */Disc 1.bin");
    // another folder whose name starts the same
    EXPECT_TEXT(copy("texture pack: /opt/my packs2 has 3 pictures\ntexture pack: /opt/my packs of Anna/a.zip"),
                "texture pack: */my packs2 has 3 pictures\ntexture pack: */a.zip");

    // any other path (the log has "~" for the player's name too)
    EXPECT_TEXT(copy("save /run/media/~/My Stick (32 GB) (old)/a, b/card.mcd: ok"), "save */card.mcd: ok");
    EXPECT_TEXT(copy("cd: /data/Anna Berg/a.cue\ncd: /run/user/1000/gvfs/smb-share:server=nas,share=anna/b.cue\n"),
                "cd: */a.cue\ncd: */b.cue\n");
    EXPECT_TEXT(copy("disc: ~/Games/PS1 (all)/a.cue\ndisc: ~ Berg/PS1/b.cue\nhome: ~\n"),
                "disc: */a.cue\ndisc: */b.cue\nhome: ~\n");
    EXPECT_TEXT(copy("/home/~/Games/a.cue\n/var~/Games/b.cue\n//mnt/Games/c.cue"), "*/a.cue\n*/b.cue\n*/c.cue");
    EXPECT_TEXT(copy("disc2=/srv/x/a.cue (no release file: /usr/share/xenogears-pc/release.txt)"), "disc2=*/release.txt)");
    EXPECT_TEXT(copy("open: file://~/My%20Games/a.cue\nopen: file:///srv/x/b.cue\nopen: smb://nas/anna/c.cue"),
                "open: file:*/a.cue\nopen: file:*/b.cue\nopen: smb:*/c.cue");
    // in quotes: up to the last one, as a folder's name can end with one
    EXPECT_TEXT(copy("\"/storage/0000-0000/Someone's games/a.cue\" (US, 1/2)"), "\"*/a.cue\" (US, 1/2)");
    EXPECT_TEXT(copy("'/sdcard/Jonas' games/a.cue' (US, 1/2)\ncd: /mnt/Jonas' games/b.cue"), "'*/a.cue' (US, 1/2)\ncd: */b.cue");
    // the game's own words after a path stay
    EXPECT_TEXT(copy("cd: /srv/x/a.pbp: encrypted: make a .cue/.bin image\ncd: /srv/x/b.cue:3: track type MODE1/2324 not supported"),
                "cd: */a.pbp: encrypted: make a .cue/.bin image\ncd: */b.cue:3: track type MODE1/2324 not supported");
    EXPECT_TEXT(copy("cd: disc2 /srv/x/a.cue ignored: The boot executable does not match a supported US/JP Xenogears disc"),
                "cd: disc2 */a.cue ignored: The boot executable does not match a supported US/JP Xenogears disc");
    // nothing to shorten
    const char* const plain = "https://example.org/mnt/x: 1/2, 60/1.001 Hz, a~/x / y /z, a:b c:\nupdate: 3/4\n"
                              "netplay: *: the host refused: another region (US/JP)\nui-packs/opt/my packs\n/\n";
    EXPECT_TEXT(copy(plain), plain);
    EXPECT_TEXT(copy(""), "");
    EXPECT_TEXT(shortenedLog(plain, {}, ""), plain);

    // Windows: capitals or not, either slash
    const std::vector<std::string> windows = {"C:\\Users\\Someone\\Games\\", "d:\\", "D:\\Discs\\PS1"};
    EXPECT_TEXT(shortenedLog("~/GAMES/a.cue\nc:/users/someone/games/b.cue\nD:/discs/ps1/Anna/c.cue\nD:\\Other one\\d.cue\n"
                             "~\\b\\e.cue\n\\\\server\\share\\f.cue\n//server/share/g.cue\nfile:///D:/Anna/h.cue\n\\Anna\\i.cue\n"
                             "Z:\\home\\~\\Games\\j.cue", windows, "C:\\Users\\Someone\\", true),
                "*/a.cue\n*/b.cue\n*/c.cue\n*\\d.cue\n*\\e.cue\n*\\f.cue\n*/g.cue\nfile:*/h.cue\n*\\i.cue\n*\\j.cue");
    EXPECT_TEXT(shortenedLog("texture pack: D:/DISCS/ps1 has 3 pictures", windows, "", true), "texture pack: * has 3 pictures");
    EXPECT_TEXT(shortenedLog("texture pack: ~\\Games has 3 pictures", windows, "C:\\Users\\Someone\\", true),
                "texture pack: * has 3 pictures");

    // an older release's names: a controller's own, an online game's host
    EXPECT_TEXT(copy("pad: port 1 is Anna's Controller\npad: port 2 is ps5 (played last)\npad: port 1 is ps5 (054c:0ce6), played last\n"
                     "netplay: cannot resolve anna.example.org\n"),
                "pad: port 1 is *\npad: port 2 is *\npad: port 1 is ps5 (054c:0ce6), played last\nnetplay: cannot resolve *\n");

    EXPECT_TEXT(folderOf("/mnt/Games/PS1/Disc 1.cue", false), "/mnt/Games/PS1");
    EXPECT_TEXT(folderOf("D:\\Discs/a.cue", true), "D:\\Discs");
    EXPECT_TEXT(folderOf("a.cue", false), "");
    EXPECT_TEXT(folderOf("/a.cue", false), "");
}

// No character in a folder's name lets the name through, wherever it stands in it.
void folderNames() {
    for (char c = ' '; c <= '~'; c++) {
        if (c == '/') continue;
        const std::string mark(1, c);
        for (const std::string& name : {mark + "Anna Berg", "Anna" + mark + " Berg", "Anna " + mark + "Berg", "Anna Berg" + mark}) {
            for (const std::string& path : {"/data/" + name + "/PS1/a.cue", "~/" + name + "/a.cue", "D:\\" + name + "\\a.cue"}) {
                for (const std::string& line : {"cd: " + path + " (1 track)", "cd: '" + path + "'", "cd: \"" + path + "\": 1/2"}) {
                    const std::string got = shortenedLog(line, {}, "/home/someone", path[0] == 'D');
                    EXPECTF(got.find("Anna") == std::string::npos && got.find("Berg") == std::string::npos, "%s", got.c_str());
                }
            }
        }
    }
}

} // namespace

int main() {
    usualFacts();
    tooMuch();
    badFacts();
    crashes();
    logs();
    folderNames();
    printf("%d checks, %d failed\n", checks, failures);
    return failures != 0;
}
