/* Save states from the gamepad (system/statepad.c), disc-free: with the
 * setting off the chords do nothing and Select is the game's; on, Select+R1
 * asks for a save to the selected slot and Select+L1 for its load, once a
 * press, in either order of the two buttons; not inside the game's soft
 * reset (Start+Select+L1+R1), not with both shoulders; and Select is then
 * kept from the game as a chord's (selectchord.c): alone it arrives as the
 * player lets go, in a chord neither it nor the shoulder does. */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "../selectchord.c"
#include "../statepad.c"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

#define L1 PAD_L1
#define R1 PAD_R1
#define SEL PAD_SELECT
#define START PAD_START

/* savestate.c's side. */
static int saves, loads, lastSlot, selectedSlot = 7, available = 1;
void stateRequestSave(int slot) { saves++; lastSlot = slot; }
void stateRequestLoad(int slot) { loads++; lastSlot = slot; }
int stateSelectedSlot(void) { return selectedSlot; }
int stateAvailable(const char** why) {
    if (why != NULL) *why = NULL;
    return available;
}

static void feed(unsigned buttons, int vblanks) {
    for (int i = 0; i < vblanks; i++) statePad(buttons);
}

static void checkShoulderRepress(unsigned shoulder, const int* requests, const int* otherRequests) {
    const unsigned chord = SEL | shoulder;
    const unsigned samples[] = {SEL, chord, chord, chord, SEL, chord, chord, 0};
    const int expected[] = {0, 1, 1, 1, 1, 2, 2, 2};

    statePad(0);
    const int initialRequests = *requests;
    const int initialOtherRequests = *otherRequests;
    for (int i = 0; i < (int)(sizeof(samples) / sizeof(samples[0])); i++) {
        statePad(samples[i]);
        CHECK(*requests - initialRequests == expected[i]);
        CHECK(*otherRequests - initialOtherRequests == 0);
        if (i > 0 && expected[i] != expected[i - 1]) CHECK(lastSlot == 7);
    }
}

/* Re-pressing Select while the shoulder stays held fires the chord again. */
static void checkSelectRepress(unsigned shoulder, const int* requests, const int* otherRequests) {
    const unsigned chord = SEL | shoulder;
    const unsigned samples[] = {0, chord, chord, shoulder, chord, chord, 0};
    const int expected[] = {0, 1, 0, 0, 1, 0, 0};
    const int initialLastSlot = lastSlot;

    const int initialOtherRequests = *otherRequests;
    for (int i = 0; i < (int)(sizeof(samples) / sizeof(samples[0])); i++) {
        const int before = *requests;
        lastSlot = -1;
        statePad(samples[i]);
        CHECK(*requests - before == expected[i]);
        CHECK(*otherRequests - initialOtherRequests == 0);
        if (expected[i]) CHECK(lastSlot == 7);
    }
    lastSlot = initialLastSlot;
}

static void checkStartRelease(unsigned shoulder, const int* requests, const int* otherRequests) {
    const unsigned chord = SEL | shoulder;
    const int initialOtherRequests = *otherRequests;

    feed(0, 1);
    feed(START | chord, 1);
    const int requestsWithStart = *requests;
    CHECK(*otherRequests == initialOtherRequests);

    const unsigned samples[] = {chord, chord, SEL};
    for (size_t i = 0; i < sizeof(samples) / sizeof(samples[0]); i++) {
        feed(samples[i], 1);
        CHECK(*requests == requestsWithStart);
        CHECK(*otherRequests == initialOtherRequests);
    }

    lastSlot = -1;
    feed(chord, 1);
    CHECK(*requests == requestsWithStart + 1);
    CHECK(*otherRequests == initialOtherRequests);
    CHECK(lastSlot == selectedSlot);
}

static void checkShoulderHandoff(unsigned firstShoulder, unsigned secondShoulder) {
    const unsigned samples[] = {SEL | firstShoulder, SEL | secondShoulder, SEL | secondShoulder, 0};

    statePad(0);
    for (int i = 0; i < (int)(sizeof(samples) / sizeof(samples[0])); i++) {
        const int previousSaves = saves;
        const int previousLoads = loads;
        const int expectedSaves = i < 2 && samples[i] == (SEL | R1);
        const int expectedLoads = i < 2 && samples[i] == (SEL | L1);

        statePad(samples[i]);
        CHECK(saves - previousSaves == expectedSaves);
        CHECK(loads - previousLoads == expectedLoads);
        if (expectedSaves || expectedLoads) CHECK(lastSlot == 7);
    }
}

static void checkOverlapRelease(void) {
    const struct {
        unsigned buttons;
        int saves, loads;
    } samples[] = {
        {0,                   0, 0},
        {SEL | R1,            1, 0},
        {SEL | L1 | R1,       0, 0},
        {SEL | L1,            0, 0},
        {0,                   0, 0},
        {SEL | L1,            0, 1},
        {SEL | L1 | R1,       0, 0},
        {SEL | R1,            0, 0},
    };

    for (size_t i = 0; i < sizeof(samples) / sizeof(samples[0]); i++) {
        const int previousSaves = saves;
        const int previousLoads = loads;

        statePad(samples[i].buttons);
        CHECK(saves - previousSaves == samples[i].saves);
        CHECK(loads - previousLoads == samples[i].loads);
        if (samples[i].saves || samples[i].loads) CHECK(lastSlot == 7);
    }
}

static void checkHeldChordOnEnable(void) {
    const unsigned shoulders[] = {R1, L1};
    const int initialSaves = saves;
    const int initialLoads = loads;
    const int initialLastSlot = lastSlot;
    const int initialOption = stateButtonsOn();

    for (size_t i = 0; i < sizeof(shoulders) / sizeof(shoulders[0]); i++) {
        const unsigned chord = SEL | shoulders[i];
        const struct {
            unsigned buttons;
            int enabled, saves, loads;
        } samples[] = {
            {0,     0, 0, 0},
            {chord, 0, 0, 0},
            {chord, 1, 0, 0},
            {SEL,   1, 0, 0},
            {chord, 1, shoulders[i] == R1, shoulders[i] == L1},
            {0,     1, 0, 0},
        };

        lastSlot = -1;
        for (size_t j = 0; j < sizeof(samples) / sizeof(samples[0]); j++) {
            const int previousSaves = saves;
            const int previousLoads = loads;

            if (stateButtonsOn() != samples[j].enabled) stateButtonsSet(samples[j].enabled);
            statePad(samples[j].buttons);
            CHECK(saves - previousSaves == samples[j].saves);
            CHECK(loads - previousLoads == samples[j].loads);
            if (samples[j].saves || samples[j].loads) CHECK(lastSlot == selectedSlot);
        }
    }

    stateButtonsSet(initialOption);
    saves = initialSaves;
    loads = initialLoads;
    lastSlot = initialLastSlot;
}

static void checkSelectFilterToggle(void) {
    const int initialOption = stateButtonsOn();

    /* Enabling during a hold leaves the Select press with the game. */
    stateButtonsSet(0);
    CHECK(selectChordFilter(0) == 0);
    CHECK(selectChordFilter(SEL) == SEL);
    stateButtonsSet(1);
    CHECK(selectChordFilter(SEL) == SEL);
    CHECK(selectChordFilter(0) == 0);
    CHECK(selectChordFilter(0) == 0);

    /* Disabling during a hold gives Select to the game immediately. */
    CHECK(selectChordFilter(0) == 0);
    CHECK(selectChordFilter(SEL) == 0);
    stateButtonsSet(0);
    CHECK(selectChordFilter(SEL) == SEL);
    CHECK(selectChordFilter(0) == 0);
    CHECK(selectChordFilter(0) == 0);

    stateButtonsSet(initialOption);
}

static void checkDirectSettingsChanges(void) {
    const unsigned chord = SEL | R1;
    const int initialSaves = saves;
    const int initialLoads = loads;

    /* Warm the cache before each write through the settings API. */
    CHECK(!stateButtonsOn());
    settingsSetInt("state_buttons", 1);
    statePad(0);
    CHECK(selectChordFilter(0) == 0);
    CHECK(selectChordFilter(chord) == 0);
    statePad(chord);
    CHECK(saves == initialSaves + 1 && loads == initialLoads);
    feed(chord, 3);
    CHECK(saves == initialSaves + 1 && loads == initialLoads);
    statePad(0);
    CHECK(selectChordFilter(0) == 0);

    CHECK(stateButtonsOn());
    settingsSetInt("state_buttons", 0);
    CHECK(selectChordFilter(chord) == chord);
    feed(chord, 3);
    CHECK(saves == initialSaves + 1 && loads == initialLoads);
    statePad(0);
    CHECK(selectChordFilter(0) == 0);
}

static void checkCurrentSlot(void) {
    const struct {
        unsigned buttons;
        int slot, saves, loads;
    } samples[] = {
        {0,        0, 0, 0},
        {SEL | R1, 2, 1, 0},
        {0,        0, 0, 0},
        {SEL | L1, 4, 0, 1},
        {0,        0, 0, 0},
        {SEL | R1, 6, 1, 0},
        {0,        0, 0, 0},
        {SEL | L1, 8, 0, 1},
        {0,        0, 0, 0},
    };
    const int initialSaves = saves;
    const int initialLoads = loads;
    const int initialLastSlot = lastSlot;

    for (size_t i = 0; i < sizeof(samples) / sizeof(samples[0]); i++) {
        const int previousSaves = saves;
        const int previousLoads = loads;
        if (samples[i].buttons) selectedSlot = samples[i].slot;
        statePad(samples[i].buttons);
        CHECK(saves - previousSaves == samples[i].saves);
        CHECK(loads - previousLoads == samples[i].loads);
        if (samples[i].buttons) CHECK(lastSlot == samples[i].slot);
    }

    selectedSlot = 7;
    saves = initialSaves;
    loads = initialLoads;
    lastSlot = initialLastSlot;
}

static void checkSavedSetting(const char* path, const char* expected) {
    FILE* file = fopen(path, "r");
    char line[128];
    int found = 0;

    if (file != NULL) {
        while (fgets(line, sizeof(line), file) != NULL) {
            if (strcmp(line, expected) == 0) found = 1;
        }
        CHECK(!ferror(file));
        fclose(file);
    }
    if (!found) {
        printf("FAIL %s: expected line %s", path, expected);
        failures++;
    }
}

static int checkPersistence(const char* mode, const char* path) {
    CHECK(SDL_setenv_unsafe("XG_SETTINGS", path, 1) == 0);
    CHECK(SDL_unsetenv_unsafe("XG_STATE_BUTTONS") == 0);
    if (failures) return 1;

    if (strcmp(mode, "write-on") == 0) {
        FILE* file = fopen(path, "r");
        CHECK(file == NULL && errno == ENOENT);
        if (file != NULL) fclose(file);
        CHECK(stateButtonsOn() == 0);
        if (failures) return 1;
        stateButtonsSet(1);
        checkSavedSetting(path, "state_buttons=1\n");
    } else if (strcmp(mode, "read-on") == 0) {
        CHECK(stateButtonsOn() == 1);
    } else if (strcmp(mode, "write-off") == 0) {
        stateButtonsSet(0);
        checkSavedSetting(path, "state_buttons=0\n");
    } else if (strcmp(mode, "read-off") == 0) {
        CHECK(stateButtonsOn() == 0);
    } else {
        printf("FAIL unknown statepadtest mode: %s\n", mode);
        return 1;
    }

    printf(failures ? "statepadtest: %d FAILED\n" : "statepadtest: ok\n", failures);
    return failures != 0;
}

int main(int argc, char** argv) {
    if (argc == 3) return checkPersistence(argv[1], argv[2]);
    if (argc != 1) {
        printf("FAIL usage: statepadtest [mode settings-path]\n");
        return 1;
    }

    SDL_setenv_unsafe("XG_SETTINGS", "none", 1);
    SDL_unsetenv_unsafe("XG_STATE_BUTTONS");

    /* Off (the default): nothing asked for, Select the game's at once. */
    CHECK(!stateButtonsOn() && !statePadHoldsSelect());
    feed(SEL, 2); feed(SEL | R1, 2); feed(SEL | L1, 2); feed(0, 1);
    CHECK(saves == 0 && loads == 0);
    CHECK(selectChordFilter(SEL) == SEL && selectChordFilter(0) == 0);

    stateButtonsSet(1);
    CHECK(stateButtonsOn() && statePadHoldsSelect());

    /* Select, then R1: one save to the selected slot, however long they are held. */
    feed(SEL, 3); feed(SEL | R1, 5);
    CHECK(saves == 1 && loads == 0 && lastSlot == 7);
    feed(SEL, 2); feed(0, 2);
    CHECK(saves == 1 && loads == 0);
    /* R1 first, then Select: a save too. */
    feed(R1, 3); feed(R1 | SEL, 3); feed(0, 1);
    CHECK(saves == 2 && loads == 0);
    /* Select+L1: the load. */
    feed(SEL, 1); feed(SEL | L1, 4); feed(0, 1);
    CHECK(saves == 2 && loads == 1 && lastSlot == 7);
    /* Both down in one vblank. */
    feed(SEL | L1, 2); feed(0, 1);
    CHECK(loads == 2);
    /* The game's soft reset, and both shoulders: neither. */
    feed(START | SEL | L1 | R1, 3); feed(0, 1);
    feed(SEL, 1); feed(SEL | L1 | R1, 3); feed(0, 1);
    feed(START | SEL, 1); feed(START | SEL | R1, 3); feed(0, 1);
    CHECK(saves == 2 && loads == 2);
    /* A shoulder alone, Select alone: neither. */
    feed(R1, 3); feed(0, 1); feed(L1, 3); feed(0, 1); feed(SEL, 3); feed(0, 1);
    CHECK(saves == 2 && loads == 2);

    /* What the game is handed meanwhile: a lone Select as it is let go, a chord not at all. */
    CHECK(selectChordFilter(0) == 0);
    CHECK(selectChordFilter(SEL) == 0 && selectChordFilter(SEL) == 0);
    for (int i = 0; i < SELECT_TAP; i++) CHECK(selectChordFilter(0) == SEL);
    CHECK(selectChordFilter(0) == 0);
    CHECK(selectChordFilter(SEL) == 0 && selectChordFilter(SEL | R1) == 0 && selectChordFilter(R1) == 0);
    CHECK(selectChordFilter(0) == 0 && selectChordFilter(0) == 0);
    /* Start overrides an already suppressed chord, even when released first. */
    CHECK(selectChordFilter(0) == 0);
    CHECK(selectChordFilter(SEL) == 0);
    CHECK(selectChordFilter(SEL | R1) == 0);
    CHECK(selectChordFilter(START | SEL | R1) == (START | SEL | R1));
    CHECK(selectChordFilter(SEL | R1) == (SEL | R1));
    CHECK(selectChordFilter(0) == 0);
    for (int i = 0; i < SELECT_TAP; i++) CHECK(selectChordFilter(0) == 0);
    /* R1 held first is the game's; Select joining it is not. */
    CHECK(selectChordFilter(R1) == R1 && selectChordFilter(R1 | SEL) == R1 && selectChordFilter(0) == 0);
    /* Square is a partner too (the dialogue backlog): Select+Square is a chord, Square kept
     * from the game until it is let go and no Select tap afterwards. */
    CHECK(selectChordFilter(0) == 0);
    CHECK(selectChordFilter(SEL) == 0 && selectChordFilter(SEL | PAD_SQUARE) == 0);
    CHECK(selectChordFilter(PAD_SQUARE) == 0 && selectChordFilter(0) == 0);
    CHECK(selectChordFilter(0) == 0 && selectChordFilter(0) == 0);
    /* Square held first is the game's; Select joining it is not. */
    CHECK(selectChordFilter(PAD_SQUARE) == PAD_SQUARE);
    CHECK(selectChordFilter(PAD_SQUARE | SEL) == PAD_SQUARE && selectChordFilter(0) == 0);
    CHECK(selectChordFilter(0) == 0);
    /* Triangle is no partner: it reaches the game while held with Select, and the
     * Select let go is still handed over as a tap. */
    {
        const unsigned triangle = 0x0010u;
        CHECK(selectChordFilter(0) == 0);
        CHECK(selectChordFilter(SEL) == 0 && selectChordFilter(SEL | triangle) == triangle);
        CHECK(selectChordFilter(SEL | triangle) == triangle);
        for (int i = 0; i < SELECT_TAP; i++) CHECK(selectChordFilter(0) == SEL);
        CHECK(selectChordFilter(0) == 0 && selectChordFilter(0) == 0);
    }

    /* States unavailable (an online session, a suspended game): Select is the game's again. */
    available = 0;
    CHECK(!statePadHoldsSelect());
    CHECK(selectChordFilter(SEL) == SEL && selectChordFilter(0) == 0);
    available = 1;

    stateButtonsSet(0);
    CHECK(!stateButtonsOn() && !statePadHoldsSelect());
    feed(SEL, 1); feed(SEL | R1, 2); feed(0, 1);
    CHECK(saves == 2 && loads == 2);

    /* A chord held while shortcuts were off needs a new press after enabling. */
    checkHeldChordOnEnable();
    checkSelectFilterToggle();
    checkDirectSettingsChanges();

    /* Releasing only the shoulder lets the same chord fire again. */
    stateButtonsSet(1);
    checkShoulderRepress(R1, &saves, &loads);
    checkShoulderRepress(L1, &loads, &saves);

    /* Releasing only Select, shoulder held, lets the same chord fire again. */
    checkSelectRepress(R1, &saves, &loads);
    checkSelectRepress(L1, &loads, &saves);

    /* Releasing Start with the chord held queues nothing until the shoulder is re-pressed. */
    checkStartRelease(R1, &saves, &loads);
    checkStartRelease(L1, &loads, &saves);

    /* Changing shoulders with Select held fires the new chord immediately. */
    checkShoulderHandoff(R1, L1);
    checkShoulderHandoff(L1, R1);

    /* Releasing the original shoulder after overlap leaves the other press blocked. */
    checkOverlapRelease();

    checkCurrentSlot();

    printf(failures ? "statepadtest: %d FAILED\n" : "statepadtest: ok\n", failures);
    return failures != 0;
}
