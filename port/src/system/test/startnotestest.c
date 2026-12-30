/*
 * The start's notes (system/startnotes.h): how to open the settings, at a new player's first three starts until
 * the menu was opened, "Updated to ..." at the first start of a newer release, and what a chosen texture pack was
 * switched on for (ui/packs.cpp); in no other run. Each start here
 * reads its settings.ini anew (settings.c is included whole for that), and the notes go to a list instead of the
 * corner.
 */
#include "system/settings.c"
#include "system/startnotes.c"

#include <stdarg.h>

static int checks, failures;
#include "test/check.h"

static struct {
    int seconds;
    char why[128], text[128];
} posted[8];
static int posts;
static unsigned ended;
static int input;

unsigned presentNoticeInTurn(int seconds, const char* why, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(posted[posts].text, sizeof posted[0].text, fmt, ap);
    va_end(ap);
    snprintf(posted[posts].why, sizeof posted[0].why, "%s", why != NULL ? why : "");
    posted[posts].seconds = seconds;
    return 100 + (unsigned)++posts;
}
void presentNoticeEnd(unsigned number) { ended = number; }
int uiPlayerInput(void) { return input; }
static struct { int given, resolution, asked; } pack;
int uiPackGiveOnce(int* resolution) {
    pack.asked++;
    *resolution = pack.resolution;
    return pack.given;
}

static char iniPath[1024], releasePath[1024];

static void setVar(const char* name, const char* value) {
    if (value != NULL) {
        SDL_setenv_unsafe(name, value, 1);
        SDL_SetEnvironmentVariable(SDL_GetEnvironment(), name, value, true);
    } else {
        SDL_unsetenv_unsafe(name);
        SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), name);
    }
}

static void writeFile(const char* path, const char* text) {
    SDL_RemovePath(path);
    if (text != NULL && !SDL_SaveFile(path, text, strlen(text))) {
        fprintf(stderr, "startnotestest: cannot write %s\n", path);
        exit(1);
    }
}

/* The process is new: settings.ini not read yet, nothing said. */
static void process(void) {
    saveAtExit(); /* what the one before had not written goes as it ends */
    memset(&st, 0, sizeof st);
    due = 0;
    howTo = 0;
    posts = 0;
    ended = 0;
}

/* settings.ini as this text; NULL: none, a new player's. */
static void profile(const char* text) {
    process(); /* (the one before writes its own first) */
    writeFile(iniPath, text);
}

/* This copy of the port: the release of that version, or a development build (NULL). */
static void copyOf(const char* version) {
    char text[128], legacy[16];
    if (version != NULL) {
        releaseLegacyVersion(version, legacy, sizeof legacy);
        snprintf(text, sizeof text, "version=%s\nrelease=%s\nkind=tarball\n", legacy, version);
    }
    writeFile(releasePath, version != NULL ? text : NULL);
    releaseForget();
}

/* A start as far as the game's first pictures. */
static void start(void) {
    process();
    startNotesBegin();
    startNotesPost(1);
    EXPECT(posts == 0 || strncmp(posted[0].text, "Updated", 7) == 0); /* the other one: with the first of them */
    for (int i = 0; i < 3; i++) startNotesPicture();
}

static int said(const char* text) { return posts == 1 && strcmp(posted[0].text, text) == 0; }

/* A new player: three starts say it, for 8 s, by the way they play. */
static void newPlayer(void) {
    profile(NULL);
    startNotesBegin();
    process(); /* left at the setup */
    EXPECT(settingsFirstRun());

    input = UI_INPUT_KEYS;
    start();
    EXPECT(said("F1: settings") && posted[0].seconds == 8);
    EXPECT(strcmp(posted[0].why, "Picture, speed, save states and more") == 0);
    input = UI_INPUT_PAD;
    start();
    EXPECT(said("Both stick clicks: settings"));
    input = UI_INPUT_TOUCH;
    start();
    EXPECT(said("Menu button: settings"));
    start();
    EXPECT(posts == 0);
    EXPECT(settingsFirstRun()); /* started with a disc each time: the setup's first question is still for them */
    input = UI_INPUT_KEYS;

    profile("# Xenogears PC port settings\n\n"); /* a settings.ini that holds no setting */
    start();
    EXPECT(posts == 1);
    profile("setup_request_seen=20261225-140000\n"); /* nor does this one: left at the setup an installer had opened */
    start();
    EXPECT(posts == 1 && settingsFirstRun());
}

/* Opening the menu ends it: the note in the corner, one that would come yet, and the next starts'. */
static void menuOpened(void) {
    profile(NULL);
    start();
    EXPECT(posts == 1);
    startNotesMenuOpened();
    EXPECT(ended == 101);
    start();
    EXPECT(posts == 0 && settingsInt("menu_note", -1) == 0);
    startNotesMenuOpened(); /* later on: nothing to end, nothing to write */
    EXPECT(ended == 0 && !st.dirty);

    profile(NULL);
    startNotesBegin();
    startNotesPost(1);
    startNotesMenuOpened(); /* before the first picture */
    startNotesPicture();
    EXPECT(posts == 0);
}

/* A player from before the note was there knows the menu; the setup screen's own save makes nobody one. */
static void oldPlayer(void) {
    profile("aspect=16:9\n");
    start();
    EXPECT(posts == 0);
    settingsSet("upscale", "4");
    start();
    EXPECT(posts == 0 && settingsInt("menu_note", -1) == 0 && !settingsFirstRun());

    /* The setup saves the disc and hands over to the other release's or engine's part, which reads settings.ini anew. */
    copyOf("2026.12.25.1");
    profile(NULL);
    startNotesBegin();
    settingsSet("disc", "disc.cue");
    EXPECT(settingsSave());
    settingsAbandon();
    start();
    EXPECT(said("F1: settings")); /* and no update either */
    copyOf(NULL);
}

/* Runs that are no start of a player's: nothing said, nothing counted. */
static void otherRuns(void) {
    static const char* const vars[] = {"XG_HEADLESS", "XG_PAD_SCRIPT", "XG_PAD_SCRIPT2", "XG_CAMERA_SCRIPT",
                                       "XG_TOUCH_SCRIPT", "XG_UI_SCRIPT", "XG_SLOWDOWN"};
    static const char both[] = "menu_note=2\nversion_seen=2026.12.24.1\n";
    copyOf("2026.12.25.1");
    profile(both);
    for (size_t i = 0; i < sizeof vars / sizeof vars[0]; i++) {
        setVar(vars[i], "1");
        start();
        startNotesMenuOpened();
        EXPECTF(posts == 0 && settingsInt("menu_note", 0) == 2 && !st.dirty, "%s", vars[i]);
        EXPECTF(strcmp(settingsGet("version_seen"), "2026.12.24.1") == 0, "%s", vars[i]);
        profile(NULL);
        start();
        EXPECTF(posts == 0 && settingsGet("menu_note") == NULL && settingsGet("version_seen") == NULL,
                "%s, a new player's", vars[i]);
        setVar(vars[i], NULL);
        profile(both);
    }
    startNotesBegin();
    startNotesPost(0); /* --extras, --state, an online session */
    startNotesPicture();
    EXPECT(posts == 0 && settingsInt("menu_note", 0) == 2 && !st.dirty);
    start();
    EXPECT(posts == 2 && strcmp(posted[0].text, "Updated to 2026.12.25.1") == 0 &&
           strcmp(posted[1].text, "F1: settings") == 0);

    /* No settings are kept: they would be said at every start. */
    setVar("XG_SETTINGS", "none");
    setVar("XG_MENU_NOTE", "3");
    start();
    EXPECT(posts == 0);
    setVar("XG_MENU_NOTE", NULL);
    setVar("XG_SETTINGS", iniPath);
    copyOf(NULL);
}

static void updated(void) {
    /* The first start ever is no update; the next release is one, once. */
    profile(NULL);
    copyOf("2026.12.25.1");
    start();
    EXPECT(said("F1: settings"));
    startNotesMenuOpened();
    start();
    EXPECT(posts == 0 && settingsFirstRun()); /* the start's own keys are no sign of a setting */
    copyOf("2027.01.02.0");
    start();
    EXPECT(said("Updated to 2027.01.02.0") && posted[0].seconds == 0);
    EXPECT(strcmp(posted[0].why, "What changed: F1 > System > Engine and updates") == 0);
    start();
    EXPECT(posts == 0);
    /* Back to the older release, then to the newer one again: neither is news. */
    copyOf("2026.12.25.1");
    start();
    EXPECT(posts == 0);
    copyOf("2027.01.02.0");
    start();
    EXPECT(posts == 0);

    /* A player from before the version was kept, and one whose settings.ini names none. */
    profile("aspect=16:9\n");
    start();
    EXPECT(said("Updated to 2027.01.02.0"));
    start();
    EXPECT(posts == 0);
    static const char* const wrong[] = {"yesterday", "9999.01.01.0"};
    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++) {
        char text[64];
        snprintf(text, sizeof text, "menu_note=0\nversion_seen=%s\n", wrong[i]);
        profile(text);
        start();
        EXPECTF(said("Updated to 2027.01.02.0"), "%s", wrong[i]);
    }

    /* A development build has no version: it says nothing and keeps the one seen. */
    copyOf(NULL);
    profile("menu_note=0\nversion_seen=2026.12.24.1\n");
    start();
    EXPECT(posts == 0 && strcmp(settingsGet("version_seen"), "2026.12.24.1") == 0);
    profile(NULL);
    start();
    EXPECT(said("F1: settings") && settingsGet("version_seen") == NULL);
}

/* A texture pack was switched on for more pictures, or Resolution raised for it: said after the update, each with
 * the way back. */
static void packSwitched(void) {
    static const char on[] = "Your texture pack is now on for the pictures that were still on Original",
                      raised[] = "Resolution is now 4x, so the pack shows";
    copyOf("2026.12.25.1");
    profile("menu_note=0\nversion_seen=2026.12.24.1\n");
    pack.asked = 0;
    pack.given = 1;
    pack.resolution = 4;
    start();
    EXPECT(pack.asked == 1 && posts == 3 && strcmp(posted[0].text, "Updated to 2026.12.25.1") == 0);
    EXPECT(strcmp(posted[1].text, on) == 0 && posted[1].seconds == 10 &&
           strcmp(posted[1].why, "To change this: F1 > Display > Textures and art") == 0);
    EXPECT(strcmp(posted[2].text, raised) == 0 && posted[2].seconds == 10 &&
           strcmp(posted[2].why, "To change this: F1 > Display > Quality") == 0);
    static const struct { int given, resolution; const char* text; } one[] = {{1, 0, on}, {0, 4, raised}, {0, 0, NULL}};
    for (size_t i = 0; i < sizeof one / sizeof one[0]; i++) {
        process();
        pack.given = one[i].given;
        pack.resolution = one[i].resolution;
        startNotesBegin();
        startNotesPost(1);
        startNotesPicture();
        EXPECT(one[i].text != NULL ? said(one[i].text) : posts == 0);
    }
    /* A script plays: switched on as for a player, nothing said. A state, an extra or an online session: not now. */
    pack.asked = 0;
    pack.given = 1;
    setVar("XG_UI_SCRIPT", "1");
    start();
    EXPECT(pack.asked == 1 && posts == 0);
    setVar("XG_UI_SCRIPT", NULL);
    process();
    startNotesBegin();
    startNotesPost(0);
    EXPECT(pack.asked == 1 && posts == 0);
    pack.given = pack.resolution = 0;
    copyOf(NULL);
}

int main(int argc, char** argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: startnotestest FOLDER\n");
        return 2;
    }
    SDL_CreateDirectory(argv[1]);
    snprintf(iniPath, sizeof iniPath, "%s/settings.ini", argv[1]);
    snprintf(releasePath, sizeof releasePath, "%s/release.txt", argv[1]);
    setVar("XG_HEADLESS", NULL); /* (port_tests.py sets it for every test) */
    setVar("XG_SETTINGS", iniPath);
    setVar("XG_RELEASE_FILE", releasePath);
    newPlayer();
    menuOpened();
    oldPlayer();
    otherRuns();
    updated();
    packSwitched();
    if (failures) {
        fprintf(stderr, "startnotestest: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("startnotestest: %d checks passed\n", checks);
    return 0;
}
