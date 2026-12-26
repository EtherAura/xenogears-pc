/* The memory cards' driver (bu.c, with image.c) from a hostile state (system/test/statehostile.h): the accesses, the
 * slot whose turn it is, the one that timed out, the open files, the search.
 *
 * A state's queue of interrupts (hw.c) may hold the driver's own event too, at any time and for any slot: here some are
 * put in with each load. The card in the slot is the player's. Nothing outside it is read or written, a load changes
 * nothing on it, and the game's own calls still end, with the right bytes. */
#include "../bu.c"

#include "system/test/statehostile.h"
#include "cd/test/statesame.h"

static int checks, failures;
static uint64_t seed;
static int situation;
#define CHECK_CONTEXT \
    fprintf(stderr, "situation %d, seed %llu, %s changed: ", situation, (unsigned long long)seed, hostileChanged)
#include "test/check.h"

/* ---- the clock and its queue ------------------------------------------------------------------------------------ */

static struct {
    double at;
    HwEvent fn;
    void* arg;
} queue[64];
static int queued, yields;
static double now, nextVBlank;
static uint32_t vblanks;

double hwNow(void) { return now; }
double hwVSyncPeriod(void) { return 1.0 / 60; }
uint32_t hwVSyncCount(void) { return vblanks; }
int slowdownBiosMissed(void) { return 0; }
void hwEventHandler(HwEvent fn) { (void)fn; }
void hwScheduleAt(double at, HwEvent fn, void* arg) {
    if (queued == 64) hostileStop("too many events", "");
    queue[queued].at = at;
    queue[queued].fn = fn;
    queue[queued++].arg = arg;
}

/* What is due by now, the first one first. */
static void deliver(void) {
    for (;;) {
        int first = -1;
        for (int i = 0; i < queued; i++) {
            if (queue[i].at <= now && (first < 0 || queue[i].at < queue[first].at)) first = i;
        }
        if (first < 0) return;
        HwEvent fn = queue[first].fn;
        void* arg = queue[first].arg;
        queue[first] = queue[--queued];
        fn(arg);
    }
}

void hwSafePoint(void) { deliver(); }

/* The game waits: on to the next event or vblank. */
void hwYield(void) {
    if (++yields > 20000) hostileStop("the game waits for ever after a change of", hostileChanged);
    double at = nextVBlank;
    for (int i = 0; i < queued; i++) at = queue[i].at < at ? queue[i].at : at;
    now = at > now ? at : now;
    if (now >= nextVBlank) {
        nextVBlank += hwVSyncPeriod();
        vblanks++;
        cardVBlank();
    }
    deliver();
}

static int answers, answer; /* the card events, and the last one */
void DeliverEvent(uint32_t ev, int32_t spec) { (void)ev, answers++, answer = spec; }

/* ---- the settings: no card's file, and never a player's folder --------------------------------------------------- */

const char* settingsGet(const char* key) { return (void)key, "none"; }
void settingsSet(const char* key, const char* value) { (void)key, (void)value; }
void settingsDescribe(const char* key, const char* comment) { (void)key, (void)comment; }
int settingsSave(void) { return 1; }
char* userFolder(void) { return hostileStop("the cards' folder is asked for", ""), NULL; }
static int speedup;
int speedupEnabled(void) { return speedup; }

/* ---- the game ---------------------------------------------------------------------------------------------------- */

enum {
    SCANNED, /* the cards' directories read, as at the start */
    SEARCH,  /* two files on the card, the search at the first */
    WRITTEN, /* a file written and closed: the last access was a write */
    EMPTY,   /* no card in slot 2, and that was asked for */
    SWAPPED, /* a card just put in: it answers so until it is written */
    FAST,    /* Speedup: each access at once */
    SITUATIONS
};

static u8 content[4][CARD_FRAME]; /* the file's first frames, as the game last wrote them */

static void any(void* p, size_t n) {
    for (u8* b = p; n; n--) *b++ = (u8)hostileRandom();
}

static int info(s32 chan) {
    int was = answers;
    _card_info(chan);
    while (answers == was) hwYield();
    return answers == was + 1;
}

/* A file read and compared, written with other bytes and read again. */
static void file(char* name, int write) {
    u8 got[4][CARD_FRAME];
    s32 fd = func_80040534(name, 0);
    EXPECT(fd >= 2);
    EXPECT(func_80040544(fd, got, sizeof got) == sizeof got && memcmp(got, content, sizeof got) == 0);
    EXPECT(func_80040564(fd) == fd);
    if (!write) return;
    any(content, sizeof content);
    fd = func_80040534(name, 0);
    EXPECT(fd >= 2 && func_80040554(fd, content, sizeof content) == sizeof content);
    EXPECT(func_80040564(fd) == fd);
}

static void play(void) {
    u8 entry[64];
    s32 fd;
    queued = yields = speedup = 0;
    now = 1;
    nextVBlank = 1 + hwVSyncPeriod();
    hostileState = (uint64_t)situation + 7;
    cardQuiet = 1;
    InitCARD(1);
    for (int i = 0; i < 2; i++) {
        cardFormatImage(cards[i].data);
        cards[i].present = 1;
        cards[i].flagNew = cards[i].dirty = 0;
        cards[i].path[0] = '\0'; /* (in no file: never written to a disk) */
    }
    StartCARD();
    _bu_init();
    fd = func_80040534("bu00:ONE", 0x200 | 1 << 16);
    any(content, sizeof content);
    EXPECT(fd >= 2 && func_80040554(fd, content, sizeof content) == sizeof content);
    EXPECT(func_80040564(fd) == fd);
    fd = func_80040534("bu00:TWO", 0x200 | 2 << 16);
    EXPECT(fd >= 2 && func_80040564(fd) == fd);
    switch (situation) {
    case SEARCH: EXPECT(func_80040584("bu00:", entry) == entry && strcmp((char*)entry, "ONE") == 0); break;
    case WRITTEN: file("bu00:ONE", 1); break;
    case EMPTY:
        cards[1].present = 0;
        EXPECT(info(0x10) && answer == EV_SPEC_TIMEOUT);
        break;
    case SWAPPED:
        cards[0].flagNew = 1;
        EXPECT(info(0) && answer == EV_SPEC_NEW);
        break;
    case FAST: speedup = 1, file("bu00:ONE", 1); break;
    default: break;
    }
    EXPECT(!cardBusy(0) && !cardBusy(1) && queued == 0);
}

/* The parts in the game's order. */
static void io(XgState* s) {
    cardStateIo(s);
    cardImageStateIo(s);
}

static void ranges(void) {
    EXPECT(turn == 0 || turn == 1);
    EXPECT(timeoutSlot == -1);
    EXPECT(!cardBusy(0) && !cardBusy(1));
    EXPECT((search.slot == 0 || search.slot == 1) && search.next >= 1 && search.next <= CARD_BLOCKS);
}

/* The driver's event as a state's queue may have it: for a slot, or for none. */
static void strangers(void) {
    for (size_t k = hostileBelow(4); k; k--) {
        void* arg = (void*)(uptr)(hostileBelow(4) ? hostileBelow(2) : hostileNumber());
        hwScheduleAt(now + (double)hostileBelow(20) / 240, complete, arg);
    }
}

static void run(void) {
    static u8 was[2][CARD_SIZE];
    u8 entry[64] = {0};
    int dirty[2] = {cards[0].dirty, cards[1].dirty};
    yields = 0;
    strangers();
    for (int i = 0; i < 2; i++) memcpy(was[i], cards[i].data, CARD_SIZE);
    for (int i = 0; i < 6; i++) hwYield(); /* the game asks for nothing */
    for (int i = 0; i < 2; i++) EXPECT(memcmp(was[i], cards[i].data, CARD_SIZE) == 0 && cards[i].dirty == dirty[i]);

    strangers();
    if (hostileBelow(2)) EXPECT(info(hostileBelow(2) ? 0x10 : 0));
    if (func_80040594(entry) != NULL) EXPECT(memchr(entry, '\0', CARD_NAME_MAX + 1) != NULL);
    file("bu00:ONE", hostileBelow(2) != 0);
    strangers();
    if (hostileBelow(2)) StartCARD();
    EXPECT(func_80040584("bu00:T*", entry) == entry && strcmp((char*)entry, "TWO") == 0 && func_80040594(entry) == NULL);
    if (hostileBelow(8) == 0) _bu_init();
    EXPECT(!cardBusy(0) && !cardBusy(1));
}

/* One of the driver's own numbers made any at all, or one of the values it knows. */
static int change(void) {
    size_t a = hostileBelow(2) * sizeof(Access), f = hostileBelow(MAX_FILES) * sizeof(File);
    const struct {
        const char* tag;
        size_t off;
    } places[] = {
        {"accesses", a + offsetof(Access, state)}, {"accesses", a + offsetof(Access, op)},
        {"accesses", a + offsetof(Access, sector)}, {"accesses", a + offsetof(Access, result)},
        {"accesses", a + offsetof(Access, frame) + hostileBelow(CARD_FRAME / 4) * 4},
        {"turn", 0}, {"timeoutSlot", 0}, {"started", 0}, {"instant", 0}, {"powerOnScanDone", 0},
        {"search", 0}, {"search", 4}, {"files", f + offsetof(File, used)}, {"files", f + offsetof(File, slot)},
    };
    size_t i = hostileBelow(sizeof places / sizeof places[0]);
    uint32_t v = hostileBelow(4) ? (uint32_t)hostileNumber() : (uint32_t)hostileBelow(4);
    return stateWith(io, places[i].tag, places[i].off, &v, sizeof v);
}

int main(void) {
    static u8 kept[2][CARD_SIZE], keptContent[sizeof content];
    for (situation = 0; situation < SITUATIONS; situation++) {
        seed = 0;
        play();
        /* A game's own state goes in as it is. */
        EXPECT(stateSame(io));
        ranges();
        hostileTake(io);
        double then = now, vblank = nextVBlank;
        for (int i = 0; i < 2; i++) memcpy(kept[i], cards[i].data, CARD_SIZE);
        memcpy(keptContent, content, sizeof content);
        for (int i = 0; i < 700; i++) {
            seed = (uint64_t)situation * 1000 + (uint64_t)i;
            now = then;
            nextVBlank = vblank;
            queued = 0; /* (the queue is the state's: hw.c) */
            for (int k = 0; k < 2; k++) memcpy(cards[k].data, kept[k], CARD_SIZE);
            memcpy(content, keptContent, sizeof content);
            hostileState = seed * UINT64_C(0xD1342543DE82EF95) + 1;
            int in = i % 3 ? change() : hostileLoad(io, seed);
            EXPECT(in);
            if (!in) continue;
            ranges();
            run();
        }
    }
    printf("cardhostiletest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
