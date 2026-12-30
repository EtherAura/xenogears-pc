/* The dialogue settings: text speed, hold to reveal text, auto-advance,
 * which text keeps its own pace, and the auto-advance timer. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "pc_gameplay.h"
#include "system/arena.h"
#include "system/gameplay.h"
#include "system/netplay_core.h"
#include "system/settings.h"
#include "test/env.h"

static int checks;
#include "test/check.h"

/* Remove a variable from the CRT and SDL's snapshot, as testSetEnv sets it. */
static int testUnsetEnv(const char* name) {
#ifdef _WIN32
    if (_putenv_s(name, "")) return -1;
#else
    if (SDL_unsetenv_unsafe(name)) return -1;
#endif
    return SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), name) ? 0 : -1;
}

static int timed(const char* bytes, int n, int lead) {
    unsigned char text[64];
    memset(text, 0, sizeof(text));
    memcpy(text, bytes, (size_t)n);
    return pcGameplayTimedText(text, lead);
}

/* The caller has already dropped the environment override and left the
 * local setting at 4 with no pins. Restore that state after each exchange. */
static int netplayHoldTerms(void) {
    static NpSession host, joiner;
    static const int selections[] = {0, 1, 5, 6, 7, 8};
    CHECK(!pcVersusPartyRulesSetting());
    /* Keep the retired camera switch in its original wire position. A
     * legacy profile cannot send Off, and a peer cannot negotiate it. */
    settingsSetInt("deus_camera_fix", 0);
    npTestCollectSettings(&host);
    npTestCollectSettings(&joiner);
    CHECK(host.terms.settings[2] == 1);
    host.terms.settings[2] = 0;
    uint8_t disabled[NP_PACKET];
    NpTerms rejected = {0};
    int pageIndex;
    npPutSettings(&host, disabled, 0, 0);
    CHECK(!npGetSettings(&joiner, disabled, &rejected, &pageIndex));
    settingsUnset("deus_camera_fix");
    for (size_t i = 0; i < sizeof selections / sizeof selections[0]; i++) {
        int selected = selections[i];
        settingsSetInt("text_hold_fast", selected);
        /* Opposite local party rules. Both settings travel in the host's pages. */
        int equal = selected & 1;
        settingsSetInt("arena_versus_party_rules", equal);
        npTestCollectSettings(&host);
        settingsSetInt("arena_versus_party_rules", !equal);
        settingsSetInt("text_hold_fast", 4);
        CHECK(pcGameplayTextHold() == 4);
        npTestCollectSettings(&joiner);

        NpTerms received = {0};
        for (int page = 0; page < npPages(&host); page++) {
            uint8_t packet[NP_PACKET];
            int receivedPage;
            npPutSettings(&host, packet, page, 0);
            CHECK(npGetSettings(&joiner, packet, &received, &receivedPage));
            CHECK(receivedPage == page);
        }
        settingsSetInt("battle_camera", 1);
        settingsSetInt("chest_messages", 0);
        npTestApplySettings(&received);
        CHECK(settingsPinned("arena_versus_party_rules") && pcVersusPartyRulesSetting() == equal);
        CHECK(settingsPinned("chest_messages") && pcGameplayChestMessages());
        CHECK(settingsPinned("battle_camera") && settingsInt("battle_camera", 1) == 0);
        settingsSetInt("battle_camera", 1);
        CHECK(settingsInt("battle_camera", 1) == 0);
        int applied = pcGameplayTextHold();
        settingsUnpinAll();
        CHECK(!settingsPinned("arena_versus_party_rules") && pcVersusPartyRulesSetting() == !equal);
        CHECK(!settingsPinned("chest_messages") && !pcGameplayChestMessages());
        CHECK(!settingsPinned("battle_camera") && settingsInt("battle_camera", 0) == 1);
        settingsSetInt("arena_versus_party_rules", 0);
        CHECK(applied == selected);
        CHECK(pcGameplayTextHold() == 4);
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    char path[1200]; snprintf(path, sizeof(path), "%s/dialogue.ini", argv[1]);
    testSetEnv("XG_SETTINGS", path);
    if (!strcmp(argv[2], "write")) {
        static const char seeded[] =
            "; Keep this note\n\nfuture_option=alpha=beta\ntext_speed=08\n"
            "text_auto_advance=0x3\ndialogue_test_overflow=4294967299\n"
            "window_width=800\nwindow_height=600\nwindow_width=1024\n";
        CHECK(SDL_SaveFile(path, seeded, sizeof seeded - 1));
        CHECK(pcGameplayTextSpeed() == 8);
        CHECK(pcGameplayTextAutoAdvance() == 3);
        CHECK(pcGameplayChestMessages());
        pcGameplaySetChestMessages(0);
        CHECK(!pcGameplayChestMessages());
        CHECK(settingsInt("dialogue_test_overflow", 7) == 7);
        pcGameplaySetTextSpeed(0);
        /* The setter stores the hold rate itself, clamped to 0..8. */
        static const int holdSet[] = {0, 1, 2, 4, 8, 12, -3, 5};
        static const int holdGot[] = {0, 1, 2, 4, 8, 8, 0, 5};
        for (unsigned i = 0; i < sizeof holdSet / sizeof holdSet[0]; i++) {
            pcGameplaySetTextHold(holdSet[i]);
            CHECK(pcGameplayTextHold() == holdGot[i]);
        }
        pcGameplaySetTextHold(1);
        CHECK(pcGameplayTextHold() == 1);
        CHECK(settingsGet("text_hold_fast") && !strcmp(settingsGet("text_hold_fast"), "1"));
        pcGameplaySetTextAutoAdvance(4);
        CHECK(pcGameplayTextSpeed() == 0 && pcGameplayTextHold() == 1 && pcGameplayTextAutoAdvance() == 4);

        char lock[sizeof path + sizeof ".lock"];
        snprintf(lock, sizeof(lock), "%s.lock", path);
        size_t beforeSize, afterSize;
        void* before = SDL_LoadFile(path, &beforeSize);
        CHECK(before != NULL && beforeSize > 0);
        /* Block just this fixture's next save before it can merge or replace. */
        CHECK(SDL_RemovePath(lock));
        CHECK(SDL_CreateDirectory(lock));
        settingsSet("dialogue_test_retry", "saved");
        int failedSave = settingsSave();
        void* after = SDL_LoadFile(path, &afterSize);
        int unchanged = after != NULL && beforeSize == afterSize && memcmp(before, after, beforeSize) == 0;
        SDL_free(after);
        SDL_free(before);
        int removed = SDL_RemovePath(lock);
        CHECK(failedSave == 0);
        CHECK(unchanged);
        CHECK(removed);
        CHECK(settingsInt("window_width", 0) == 1024);
        settingsSet("window_width", "1280");
        CHECK(settingsSave() == 1);
    } else if (!strcmp(argv[2], "read")) {
        CHECK(!pcGameplayChestMessages());
        pcGameplaySetChestMessages(1);
        CHECK(pcGameplayChestMessages());
        CHECK(pcGameplayTextSpeed() == 0 && pcGameplayTextHold() == 1 && pcGameplayTextAutoAdvance() == 4);
        CHECK(settingsGet("text_speed") && !strcmp(settingsGet("text_speed"), "instant"));
        CHECK(settingsInt("window_width", 0) == 1280);
        CHECK(settingsInt("window_height", 0) == 600);
        static const char preserved[] = "; Keep this note\n\nfuture_option=alpha=beta\n";
        size_t savedSize;
        void* saved = SDL_LoadFile(path, &savedSize);
        CHECK(saved != NULL && savedSize >= sizeof preserved - 1);
        CHECK(memcmp(saved, preserved, sizeof preserved - 1) == 0);
        SDL_free(saved);
        const char* retried = settingsGet("dialogue_test_retry");
        CHECK(retried && !strcmp(retried, "saved"));
        pcGameplaySetTextSpeed(4);
        CHECK(pcGameplayTextSpeed() == 4);
    } else {
        /* Defaults: the original pace, no hold, no auto-advance. */
        CHECK(pcGameplayTextSpeed() == 1 && !pcGameplayTextHold() && pcGameplayTextAutoAdvance() == 0);
        testSetEnv("XG_TEXT_SPEED", "3"); CHECK(pcGameplayTextSpeed() == 3);
        testSetEnv("XG_TEXT_SPEED", "99"); CHECK(pcGameplayTextSpeed() == 8);
        testSetEnv("XG_TEXT_SPEED", "-2"); CHECK(pcGameplayTextSpeed() == 1);
        testSetEnv("XG_TEXT_SPEED", "fast"); CHECK(pcGameplayTextSpeed() == 1);
        testSetEnv("XG_TEXT_SPEED", "instant"); CHECK(pcGameplayTextSpeed() == 0);
        testSetEnv("XG_TEXT_AUTO_ADVANCE", "30"); CHECK(pcGameplayTextAutoAdvance() == 10);
        testSetEnv("XG_TEXT_AUTO_ADVANCE", "-1"); CHECK(pcGameplayTextAutoAdvance() == 0);

        /* Text that paces itself: 0x0F with 0x01, 0x02, 0x0D or 0x0E. A
         * pause (0x0F 0x00) does not; escape arguments and the second byte
         * of a two-byte character are never read as escapes. */
        CHECK(!timed("\x20\x21\x02\x22", 4, 0x80));
        CHECK(!timed("\x20\x0F\x00\x1E\x21", 5, 0x80));
        CHECK(timed("\x20\x0F\x02\x3C", 4, 0x80));
        CHECK(timed("\x20\x0F\x0D\x3C", 4, 0x80));
        CHECK(timed("\x20\x0F\x0E\x04\x21", 5, 0x80));
        CHECK(timed("\x0F\x01\x02\x21", 4, 0x80));
        CHECK(!timed("\x0F\x05\x0F\x02\x21", 5, 0x80));      /* a name: its argument is 0x0F */
        CHECK(!timed("\x0F\x03\x01\x0F\x02", 5, 0x80));      /* 0x0F 0x03 has two arguments */
        CHECK(timed("\x0F\x04\x0F\x02\x10", 5, 0x80));       /* 0x0F 0x04 has none */
        CHECK(!timed("\x85\x0F\x02\x21", 4, 0x80));          /* a two-byte character, then a wait */
        CHECK(timed("\x85\x0F\x02\x21", 4, 0x90));           /* below the lead: single bytes */
        CHECK(pcGameplayTimedText(NULL, 0x80));
        unsigned char endless[9000];
        memset(endless, 0x21, sizeof(endless));
        CHECK(pcGameplayTimedText(endless, 0x80));           /* unterminated: original pace */

        /* Extra printer steps per frame. */
        static const unsigned char plain[] = {0x20, 0x21, 0x02, 0x00};
        static const unsigned char slow[] = {0x0F, 0x0E, 0x04, 0x21, 0x00};
        int windowA, windowB, windowC;
        testSetEnv("XG_TEXT_SPEED", "1");
        pcGameplayDialogueText(&windowA, plain, 0x80);
        pcGameplayDialogueText(&windowB, slow, 0x80);
        CHECK(pcGameplayDialogueSteps(&windowA, 0) == 0 && pcGameplayDialogueSteps(&windowA, 1) == 0);
        testSetEnv("XG_TEXT_HOLD_FAST", "1");
        CHECK(pcGameplayDialogueSteps(&windowA, 0) == 0 && pcGameplayDialogueSteps(&windowA, 1) == 1000);
        CHECK(pcGameplayDialogueSteps(&windowB, 1) == 0);
        CHECK(pcGameplayDialogueSteps(&windowC, 1) == 0); /* never seen starting */
        testSetEnv("XG_TEXT_SPEED", "3");
        CHECK(pcGameplayDialogueSteps(&windowA, 0) == 2 && pcGameplayDialogueSteps(&windowB, 0) == 0);
        testSetEnv("XG_TEXT_SPEED", "instant");
        CHECK(pcGameplayDialogueSteps(&windowA, 0) == 1000);

        static const char* const rates[] = {"2", "3", "4", "5", "6", "7", "8"};
        for (unsigned i = 0; i < sizeof rates / sizeof rates[0]; i++) {
            testSetEnv("XG_TEXT_HOLD_FAST", rates[i]);
            CHECK(pcGameplayTextHold() == (int)i + 2);
            testSetEnv("XG_TEXT_SPEED", "1");
            CHECK(pcGameplayDialogueSteps(&windowA, 1) == (int)i + 1);
            CHECK(pcGameplayDialogueSteps(&windowA, 0) == 0);
            CHECK(pcGameplayDialogueSteps(&windowB, 1) == 0);
            CHECK(pcGameplayDialogueSteps(&windowC, 1) == 0);
        }
        testSetEnv("XG_TEXT_HOLD_FAST", "4");
        testSetEnv("XG_TEXT_SPEED", "2");
        CHECK(pcGameplayDialogueSteps(&windowA, 1) == 3);
        CHECK(pcGameplayDialogueSteps(&windowA, 0) == 1);
        testSetEnv("XG_TEXT_HOLD_FAST", "7");
        CHECK(pcGameplayDialogueSteps(&windowA, 1) == 6);
        CHECK(pcGameplayDialogueSteps(&windowA, 0) == 1);
        testSetEnv("XG_TEXT_SPEED", "8");
        CHECK(pcGameplayDialogueSteps(&windowA, 1) == 7);
        testSetEnv("XG_TEXT_SPEED", "instant");
        CHECK(pcGameplayDialogueSteps(&windowA, 1) == 1000);

        testSetEnv("XG_TEXT_SPEED", "3");
        static const char* const off[] = {"0", "false", "NO", "Off", "-1", "9", "02", "2x", "08", "8x", "+8", "4294967298"};
        for (unsigned i = 0; i < sizeof off / sizeof off[0]; i++) {
            testSetEnv("XG_TEXT_HOLD_FAST", off[i]);
            CHECK(pcGameplayTextHold() == 0);
            CHECK(pcGameplayDialogueSteps(&windowA, 1) == 2);
        }
        static const char* const instant[] = {"1", "TRUE", "Yes", "on"};
        for (unsigned i = 0; i < sizeof instant / sizeof instant[0]; i++) {
            testSetEnv("XG_TEXT_HOLD_FAST", instant[i]);
            CHECK(pcGameplayTextHold() == 1);
            CHECK(pcGameplayDialogueSteps(&windowA, 1) == 1000);
            CHECK(pcGameplayDialogueSteps(&windowA, 0) == 2);
        }

        /* A host term also takes precedence over an active environment override. */
        testSetEnv("XG_TEXT_SPEED", "1");
        const char* priorHold = SDL_getenv("XG_TEXT_HOLD_FAST");
        char savedHold[64] = "";
        int hadHold = priorHold != NULL;
        if (hadHold) snprintf(savedHold, sizeof savedHold, "%s", priorHold);
        CHECK(!hadHold || strlen(priorHold) < sizeof savedHold);
        CHECK(testSetEnv("XG_TEXT_HOLD_FAST", "3") == 0);
        CHECK(pcGameplayTextHold() == 3);
        CHECK(pcGameplayDialogueSteps(&windowA, 1) == 2);
        settingsPin("text_hold_fast", "6");
        CHECK(pcGameplayTextHold() == 6);
        CHECK(pcGameplayDialogueSteps(&windowA, 1) == 5);
        CHECK(pcGameplayDialogueSteps(&windowA, 0) == 0);
        settingsUnpinAll();
        CHECK(pcGameplayTextHold() == 3);
        CHECK(pcGameplayDialogueSteps(&windowA, 1) == 2);
        CHECK((hadHold ? testSetEnv("XG_TEXT_HOLD_FAST", savedHold) : testUnsetEnv("XG_TEXT_HOLD_FAST")) == 0);
        if (hadHold) {
            CHECK(SDL_getenv("XG_TEXT_HOLD_FAST") && !strcmp(SDL_getenv("XG_TEXT_HOLD_FAST"), savedHold));
        } else {
            CHECK(SDL_getenv("XG_TEXT_HOLD_FAST") == NULL);
        }

        /* Session terms pin the host's numeric value over a local setting. */
        settingsSetInt("text_hold_fast", 4);
        static const char* const terms[] = {"0", "1", "2", "3", "4", "5", "6", "7", "8"};
        static const int extraSteps[] = {0, 1000, 1, 2, 3, 4, 5, 6, 7};
        for (int i = 0; i < (int)(sizeof terms / sizeof terms[0]); i++) {
            settingsPin("text_hold_fast", terms[i]);
            CHECK(pcGameplayTextHold() == i);
            CHECK(pcGameplayDialogueSteps(&windowA, 1) == extraSteps[i]);
            CHECK(pcGameplayDialogueSteps(&windowA, 0) == 0);
        }
        settingsSetInt("text_hold_fast", 2);
        CHECK(pcGameplayTextHold() == 8);
        /* Even an invalid pin takes the usual parser fallback. The joiner's
         * bounds check prevents such terms from reaching this path. */
        settingsPin("text_hold_fast", "9");
        CHECK(pcGameplayTextHold() == 0);
        CHECK(pcGameplayDialogueSteps(&windowA, 1) == 0);
        settingsUnpinAll();
        CHECK(pcGameplayTextHold() == 4);
        CHECK(pcGameplayDialogueSteps(&windowA, 1) == 3);

        if (netplayHoldTerms()) return 1;

        settingsSetInt("text_hold_fast", 1);
        testSetEnv("XG_TEXT_SPEED", "instant");
        pcGameplayDialogueText(&windowA, slow, 0x80); /* the window's next string */
        CHECK(pcGameplayDialogueSteps(&windowA, 1) == 0);
        int many[20];
        for (int i = 0; i < 20; i++) pcGameplayDialogueText(&many[i], plain, 0x80); /* table recycles */
        CHECK(pcGameplayDialogueSteps(&many[19], 0) == 1000);

        /* Auto-advance: off, then one second (60 play-time vsyncs) of a
         * page waiting, per context; anything else restarts the wait. */
        testSetEnv("XG_TEXT_AUTO_ADVANCE", "0");
        CHECK(!pcGameplayDialogueAuto(0, 1, 100) && !pcGameplayDialogueAuto(0, 1, 1000));
        testSetEnv("XG_TEXT_AUTO_ADVANCE", "1");
        CHECK(!pcGameplayDialogueAuto(0, 1, 100));
        CHECK(!pcGameplayDialogueAuto(0, 1, 159));
        CHECK(!pcGameplayDialogueAuto(1, 1, 150)); /* battle's own timer starts */
        CHECK(pcGameplayDialogueAuto(0, 1, 160));
        CHECK(!pcGameplayDialogueAuto(0, 1, 161)); /* pressed: a new wait */
        CHECK(!pcGameplayDialogueAuto(0, 0, 200));
        CHECK(!pcGameplayDialogueAuto(0, 1, 205) && !pcGameplayDialogueAuto(0, 1, 264));
        CHECK(pcGameplayDialogueAuto(0, 1, 265));
        CHECK(pcGameplayDialogueAuto(1, 1, 210));
        CHECK(!pcGameplayDialogueAuto(1, 1, 0xFFFFFFF0u));
        CHECK(!pcGameplayDialogueAuto(1, 1, 0xFFFFFFF0u + 30));
        CHECK(pcGameplayDialogueAuto(1, 1, 0xFFFFFFF0u + 60)); /* across the counter's wrap */
    }
    printf("dialogue %s: %d checks passed\n", argv[2], checks);
    return 0;
}
