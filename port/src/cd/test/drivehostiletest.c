/* The CD drive's saved numbers (drive.c) from a hostile state (system/test/statehostile.h): its queued events, the
 * head's places and the data FIFO; the XA decoder's history (xa.c) with them, where any sample will do.
 *
 * The drive is taken as a game leaves it (situations), loaded with other numbers and used as LIBCD and a ready callback
 * use it. It may touch no memory but its own, reads no more of the disc in one go than a minute holds, and once the
 * loaded events' minute has passed it answers every command and reads again. */
#include "../drive.c"

#include "system/test/statehostile.h"
#include "statesame.h"
#include "hostilecd.h"

#include <math.h>

static int checks, failures;
static uint64_t seed;
static int situation;
#define CHECK_CONTEXT \
    fprintf(stderr, "situation %d, seed %llu, %s changed: ", situation, (unsigned long long)seed, hostileChanged)
#include "test/check.h"

/* ---- LIBCD's place: its interrupt handler and the game's ready callback -------------------------------------- */

static int answers, sectors; /* the acknowledges and errors; the sectors that came */
static int pauseAfter;       /* the callback pauses the drive after so many (a file is in), 0: never (a movie) */
static int readBytes;        /* what it takes of each from the FIFO */

int cdReadyCallbackSet(void) { return 1; }

void cdInterrupt(int type, const uint8_t* response, int count) {
    uint8_t r[8] = {0}, data[CD_RAW_SECTOR];
    memcpy(r, response, (size_t)(count < 8 ? count : 8));
    if (type == CDI_ACKNOWLEDGE || type == CDI_DISKERROR) answers++;
    if (type != CDI_DATAREADY) return;
    sectors++;
    driveReadFifo(data, 12);
    driveReadFifo(data, readBytes);
    if (pauseAfter > 0 && --pauseAfter == 0) driveCommand(CDC_PAUSE, NULL, 0);
}

static void command(uint8_t com, int count, uint8_t a, uint8_t b, uint8_t c) {
    uint8_t param[3] = {a, b, c};
    driveCommand(com, count ? param : NULL, count);
}

static void setloc(int lba) {
    int a = lba + 150;
    command(CDC_SETLOC, 3, bcd(a / 4500), bcd(a / 75 % 60), bcd(a % 75));
}

/* ---- a game's use of the drive ------------------------------------------------------------------------------- */

enum {
    POSITIONED, /* Setloc, nothing read yet */
    SEEK,       /* a read begun: its acknowledge and the seek queued */
    DATA,       /* reading at double speed, a sector half taken from the FIFO */
    MOVIE,      /* ReadS, the XA sectors to the decoder */
    PAUSED,     /* Pause while reading: its two answers queued */
    MUSIC,      /* a CD-DA track plays */
    SWAPPED,    /* another disc put in: the shell open */
    STOPPED,    /* the motor off, MotorOn under way */
    HELD,       /* a sector the replay holds back */
    SITUATIONS
};

static void start(void) {
    waitingCount = eventCount = 0;
    clockNow = situation == DATA ? 100 : 5; /* (what is out of range goes a minute back, or to 0) */
    lastAckAt = 0;
    shellOpen = shellLatch = 0;
    motorOn = 1;
    disc = NULL;
    heldLba = -1;
    pauseAfter = 0;
    readBytes = 1000;
    EXPECT(cdOpenDisc("a disc"));
    command(CDC_INIT, 0, 0, 0, 0);
    pass(0.5);
    command(CDC_SETMODE, 1, 0x80, 0, 0);
    pass(0.1);
}

static void play(void) {
    start();
    switch (situation) {
    case POSITIONED:
        setloc(5000);
        pass(0.1);
        break;
    case SEEK:
        setloc(500);
        pass(0.01);
        command(CDC_READN, 0, 0, 0, 0);
        break;
    case DATA:
        setloc(100);
        pass(0.01);
        command(CDC_READN, 0, 0, 0, 0);
        pass(1);
        EXPECT(sectors > 100 && fifoPos == 1012);
        break;
    case MOVIE:
        command(CDC_SETMODE, 1, 0xE8, 0, 0);
        pass(0.01);
        command(CDC_SETFILTER, 2, 1, 1, 0);
        pass(0.01);
        setloc(MOVIE_LBA);
        pass(0.01);
        command(CDC_READS, 0, 0, 0, 0);
        pass(1.5);
        EXPECT(xaHeard != 0 && activity == READING);
        break;
    case PAUSED:
        setloc(100);
        pass(0.01);
        command(CDC_READN, 0, 0, 0, 0);
        pass(1);
        command(CDC_PAUSE, 0, 0, 0, 0);
        break;
    case MUSIC:
        setloc(AUDIO_LBA + 50);
        pass(0.01);
        command(CDC_PLAY, 0, 0, 0, 0);
        pass(3);
        EXPECT(activity == PLAYING && headLba > AUDIO_LBA + 50);
        break;
    case SWAPPED:
        setloc(100);
        pass(0.01);
        command(CDC_READN, 0, 0, 0, 0);
        pass(1);
        EXPECT(cdChangeDisc("another disc"));
        break;
    case STOPPED:
        command(CDC_STOP, 0, 0, 0, 0);
        pass(1);
        EXPECT(!motorOn);
        command(CDC_MOTORON, 0, 0, 0, 0);
        break;
    default: /* HELD */
        heldLba = 120;
        heldFor = 5;
        setloc(100);
        pass(0.01);
        command(CDC_READN, 0, 0, 0, 0);
        pass(1);
        EXPECT(headLba == 120 && eventCount == 1 && events[0].at > events[0].due + 4);
        heldLba = -1;
    }
}

static void io(XgState* s) {
    driveStateIo(s);
    xaStateIo(s);
}

/* ---- the checks ---------------------------------------------------------------------------------------------- */

static void ranges(void) {
    EXPECT(eventCount >= 0 && eventCount <= MAX_EVENTS);
    for (int i = 0; i < eventCount && i < MAX_EVENTS; i++) {
        EXPECT(events[i].at >= clockNow - 60 && events[i].at <= clockNow + 60);
        EXPECT(events[i].due >= 0 && events[i].due <= clockNow + 60);
    }
    EXPECT(lastAckAt >= 0 && lastAckAt <= clockNow + 60);
    EXPECT(setlocTarget >= -150 && setlocTarget <= 0xFFFFFF);
    EXPECT(headLba >= -150 && headLba <= 0xFFFFFF);
    EXPECT(seekTarget >= -150 && seekTarget <= 0xFFFFFF);
    EXPECT(lastReadLba >= -1 && lastReadLba <= 0xFFFFFF);
    EXPECT(fifoStart >= 0 && fifoSize >= 0 && fifoSize <= CD_RAW_SECTOR - fifoStart);
    EXPECT(fifoPos >= 0 && fifoPos <= fifoSize);
}

/* What a game may do next: a read from where the head stands, a position asked, a pause... */
static void use(void) {
    static const struct {
        uint8_t com, count, a, b, c;
    } next[] = {
        {CDC_READN, 0, 0, 0, 0},    {CDC_GETLOCP, 0, 0, 0, 0}, {CDC_PAUSE, 0, 0, 0, 0},
        {CDC_PLAY, 0, 0, 0, 0},     {CDC_GETLOCL, 0, 0, 0, 0}, {CDC_SEEKL, 0, 0, 0, 0},
        {CDC_STOP, 0, 0, 0, 0},     {CDC_READS, 0, 0, 0, 0},   {CDC_SETSESSION, 1, 1, 0, 0},
        {CDC_NOP, 0, 0, 0, 0},      {CDC_SEEKP, 0, 0, 0, 0},   {CDC_SETLOC, 3, 0x99, 0x59, 0x74},
        {CDC_PLAY, 1, 2, 0, 0},     {CDC_INIT, 0, 0, 0, 0},    {CDC_SETMODE, 1, 0xA0, 0, 0},
        {CDC_MOTORON, 0, 0, 0, 0},  {CDC_GETTD, 1, 2, 0, 0},   {CDC_GETPARAM, 0, 0, 0, 0},
        {CDC_GETTN, 0, 0, 0, 0},    {CDC_GETID, 0, 0, 0, 0},   {CDC_READTOC, 0, 0, 0, 0},
        {CDC_MUTE, 0, 0, 0, 0},     {CDC_DEMUTE, 0, 0, 0, 0},  {CDC_TEST, 1, 0x20, 0, 0},
        {CDC_FORWARD, 0, 0, 0, 0},  {CDC_RESET, 0, 0, 0, 0},   {CDC_SETFILTER, 2, 1, 1, 0},
        {CDC_SETLOC, 3, 0, 2, 0},
    };
    size_t i = hostileBelow(sizeof next / sizeof next[0]);
    command(next[i].com, next[i].count, next[i].a, next[i].b, next[i].c);
}

/* No event lies further off than the drive's own times take it, and none of a time that never comes. */
static void nothingFar(void) {
    for (int i = 0; i < eventCount; i++) EXPECT(events[i].at <= clockNow + 60);
}

static void run(void) {
    uint8_t data[CD_RAW_SECTOR];
    if (hostileBelow(4)) driveReadFifo(data, (int)hostileBelow(sizeof data + 1)); /* the rest of the sector loaded */
    if (hostileBelow(4) == 0) use();
    hwEvent((void*)(uintptr_t)hostileRandom());
    unsigned long before = discReads;
    pauseAfter = situation == MOVIE ? 0 : 1 + (int)hostileBelow(40);
    drivePoll();
    EXPECT(discReads - before <= 60 * 150 + 1);
    if (hostileBelow(4)) { /* the read or the seek under way goes on by itself */
        pass(0.5);
        drivePoll(); /* (LIBCD's wait, for what no interrupt brings) */
        nothingFar();
    }
    for (int i = 0; i < 6; i++) {
        use();
        pass(hostileBelow(4) ? 0.02 : 0.3);
        drivePoll();
        if (hostileBelow(8) == 0) driveFlush();
        driveOverdue(0.002);
    }
    command(CDC_PAUSE, 0, 0, 0, 0);
    pass(61);
    drivePoll();
    nothingFar();
    EXPECT(eventCount <= TIMELINE_KINDS);

    /* What the state had queued has passed. */
    for (int i = 0; i < 4; i++) {
        int was = answers;
        use();
        pass(0.01);
        EXPECT(answers > was);
    }
    if (shellOpen) return; /* (no event closes it: a disc is asked for) */
    pauseAfter = 0;
    command(CDC_PAUSE, 0, 0, 0, 0);
    pass(1);
    command(CDC_SETMODE, 1, 0x80, 0, 0);
    pass(0.01);
    setloc(777);
    pass(0.01);
    command(CDC_READN, 0, 0, 0, 0);
    int was = sectors;
    pauseAfter = 3;
    pass(60); /* (the head may stand far past the disc's end) */
    EXPECT(sectors == was + 3 && lastReadLba == 779);
    EXPECT(memcmp(driveCurrentSector() + 12, (const uint8_t[]){0x00, 0x12, 0x29}, 3) == 0);
    nothingFar();
}

/* A game's own states, a command, a wait or a stall of the PC after another: they go in as they are. */
static void sound(void) {
    situation = POSITIONED;
    start();
    pauseAfter = 0;
    for (int i = 0; i < 3000; i++) {
        seed = (uint64_t)i;
        hostileState = seed * 977 + 5;
        switch (hostileBelow(6)) {
        case 0: setloc((int)hostileBelow(DISC_SECTORS + 500)); break;
        case 1: clockNow += (double)hostileBelow(2000) * 0.001; break; /* (nothing delivered meanwhile) */
        case 2: pass((double)hostileBelow(1500) * 0.001); break;
        case 3:
            if (hostileBelow(20) == 0) cdChangeDisc("another disc");
            heldLba = hostileBelow(3) ? -1 : headLba + 2;
            heldFor = (double)hostileBelow(10);
            break;
        default: use();
        }
        EXPECT(stateSame(io));
        if (i % 7 == 0) pass(0.05);
    }
    heldLba = -1;
}

/* The state loaded: looked at, used. */
static void loaded(int in) {
    if (!in) return;
    backWaiting();
    ranges();
    run();
}

int main(void) {
    static const double times[] = {0, -1, 1e9, 1e300, -1e300, INFINITY, -INFINITY, NAN};
    sound();
    for (situation = 0; situation < SITUATIONS; situation++) {
        seed = 0;
        play();
        hostileTake(io);
        keepWaiting();
        EXPECT(hostileLoad(io, 0));
        double was = clockNow;
        int queued = eventCount;
        for (int i = 0; i < 500; i++) {
            seed = (uint64_t)situation << 32 | (uint64_t)(i + 1);
            clockNow = was;
            loaded(hostileLoad(io, seed));
        }
        /* The queued events' own times: few of the loads above leave an event whole but for one of them. */
        for (int i = 0; i < queued * 2 * (int)(sizeof times / sizeof times[0]) * 4; i++) {
            size_t field = i & 1 ? offsetof(Event, at) : offsetof(Event, due);
            seed = (uint64_t)situation << 32 | (uint64_t)(1000 + i);
            clockNow = was;
            int in = stateWith(io, "events", sizeof(Event) * (size_t)(i / 2 % queued) + field,
                               &times[i / 2 / queued % (int)(sizeof times / sizeof times[0])], sizeof(double));
            hostileState = seed;
            loaded(in);
        }
    }
    printf("drivehostiletest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
