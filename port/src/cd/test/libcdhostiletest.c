/* LIBCD's (libcd.c) and the streaming library's (stream.c) saved numbers from a hostile state
 * (system/test/statehostile.h), on the drive itself (drive.c, xa.c), whose own come from the same state: a file being
 * read by callbacks, a movie's ring. The ring lies in the game's memory, whose contents are the game's own business and
 * stay as they were saved. */
#include "../libcd.c"
#include "../stream.c"

#include "system/test/statehostile.h"
#include "statesame.h"
#include "hostilecd.h"

static int checks, failures;
static uint64_t seed;
static int situation;
#define CHECK_CONTEXT \
    fprintf(stderr, "situation %d, seed %llu, %s changed: ", situation, (unsigned long long)seed, hostileChanged)
#include "test/check.h"

unsigned char portSpuRegisters[0x200];
void slowdownCdDelivered(void) {}
void slowdownCdComplete(int status) { (void)status; }

/* ---- the game ------------------------------------------------------------------------------------------------ */

enum { SLOTS = 32, RING_BYTES = SLOTS * (ST_HEADER + ST_DATA) };

/* Its memory: something, the movie's ring, a file's buffer. */
static union {
    u32 words[(4096 + RING_BYTES + 65536) / 4];
    u8 bytes[4096 + RING_BYTES + 65536];
} game, gameWas;
static u32* const ringAt = game.words + 4096 / 4;
static u8* const fileAt = game.bytes + 4096 + RING_BYTES;

static int fileSectors; /* still to come */
static int transfers;   /* the data callbacks */
static int frames;      /* the frame callbacks */

static void onData(void) { transfers++; }
static void onFrame(void) { frames++; }
static void onEnd(void) {}

/* A file's sectors: 12 bytes of header, then the data; the last one ends the read. */
static void onReady(u8 intr, u8* result) {
    u32 header[3];
    (void)result;
    if (intr != CDL_DATAREADY || fileSectors <= 0) return;
    CdGetSector(header, 3);
    CdGetSector(fileAt + (fileSectors - 1) % 32 * 2048, 512);
    if (--fileSectors == 0) CdControlF(CDC_PAUSE, NULL);
}

static void seekTo(int lba) {
    CdlLOC loc;
    CdControl(CDC_SETLOC, (u8*)CdIntToPos(lba, &loc), NULL);
}

static void readFile(int lba, int count) {
    u8 mode[4] = {0xA0};
    CdControlB(CDC_SETMODE, mode, NULL);
    CdReadyCallback(onReady);
    CdDataCallback(onData);
    seekTo(lba);
    fileSectors = count;
    CdControl(CDC_READN, NULL, NULL);
}

static void playMovie(int lba, int mode) {
    u8 filter[4] = {1, 1};
    CdControlB(CDC_SETFILTER, filter, NULL);
    StSetRing(ringAt, SLOTS);
    StSetStream(0, 1, 0xFFFFFFFF, onFrame, onEnd);
    seekTo(lba);
    CdRead2(mode);
}

/* What the movie player does with the frames that are in; the first frame's number. */
static int takeFrames(int most) {
    int first = 0;
    while (most-- > 0) {
        u32 *data = NULL, *header = NULL;
        if (StGetNext(&data, &header) != 0) break;
        EXPECT(xgStateMemory(header, ST_HEADER) && xgStateMemory(data, ST_DATA));
        const StSlot* h = (const StSlot*)header;
        if (first == 0) first = (int)h->m8_frameCount;
        u32 at = (u32)(h - ring), n = h->m6_nSectors, sum = 0;
        if (at >= ringSize || n == 0 || n >= ringSize - at) break; /* (the game's memory says so: not a frame) */
        for (u32 i = 0; i < n * ST_DATA / 4; i++) sum += data[i];
        transfers += (int)(sum & 1);
        StFreeRing(data);
    }
    return first;
}

/* ---- the situations ------------------------------------------------------------------------------------------ */

enum {
    IDLE,       /* Setloc after CdInit; the ring of a movie seen before still set */
    FILE_READ,  /* a file read by the ready callback, halfway */
    MOVIE,      /* a movie: frames taken and given back, one waiting, one being filled */
    ENDLESS,    /* a frame that never ends has filled the ring to its last slot */
    HEADERLESS, /* a movie's sectors of 800h bytes, without the CD header */
    SITUATIONS
};

static void play(void) {
    waitingCount = 0;
    clockNow = 5;
    memset(&game, 0, sizeof game);
    ring = NULL;
    irqDepth = 0;
    EXPECT(cdOpenDisc("a disc"));
    EXPECT(CdInit() == 1);
    switch (situation) {
    case IDLE:
        StSetRing(ringAt, SLOTS);
        StUnSetRing();
        seekTo(3000);
        break;
    case FILE_READ:
        readFile(200, 200);
        pass(1);
        EXPECT(fileSectors > 0 && fileSectors < 150 && transfers > 0);
        break;
    case MOVIE:
        frames = 0;
        playMovie(MOVIE_LBA, 0x1E8);
        while (frames < 1 && clockNow < 20) hwYield();
        EXPECT(takeFrames(1) == 1);
        while ((frames < 2 || writeSlot - frameStart < 3) && clockNow < 20) hwYield();
        EXPECT(readSlot > 0 && frameStart > readSlot && writeSlot > frameStart && xaHeard != 0);
        break;
    case ENDLESS:
        playMovie(ENDLESS_LBA, 0x1E8);
        while (writeSlot < SLOTS && clockNow < 20) hwYield();
        EXPECT(writeSlot == SLOTS && frameStart == 0);
        break;
    default: /* HEADERLESS */
        playMovie(MOVIE_LBA, 0x1C0);
        pass(0.5);
        EXPECT(frames >= 2 && headerless);
    }
}

static void io(XgState* s) {
    driveStateIo(s);
    libcdStateIo(s);
    streamStateIo(s);
    xaStateIo(s);
}

/* ---- the checks ---------------------------------------------------------------------------------------------- */

static void ranges(void) {
    EXPECT(irqDepth >= 0 && irqDepth <= 64);
    EXPECT(expectSector >= 0 && expectSector <= 0xFFFF);
    if (ring == NULL) return;
    EXPECT(ringSize > 0 && xgStateMemory(ring, (size_t)ringSize * (ST_HEADER + ST_DATA)));
    EXPECT(writeSlot >= 0 && writeSlot <= (int)ringSize);
    EXPECT(frameStart >= 0 && frameStart <= writeSlot && frameStart < (int)ringSize);
    EXPECT(readSlot >= 0 && readSlot < (int)ringSize);
}

static void run(void) {
    u8 result[8];
    CdlLOC loc;
    fileSectors = 1 + (int)hostileBelow(40);
    if (hostileBelow(4)) {
        for (int i = 0; i < 3; i++) { /* the movie or the file goes on */
            takeFrames(40);
            pass(0.04);
            hwYield();
        }
    }
    if (hostileBelow(8) == 0) StClearRing();
    CdGetSector(fileAt, (s32)hostileBelow(1200)); /* what is left of a sector, and more */
    StGetBackloc(&loc);
    CdReady(1, result);
    CdSync(1, result);
    CdSync(0, result);
    switch (hostileBelow(5)) {
    case 0: CdControl(CDC_GETLOCP, NULL, result); break;
    case 1: CdControlB(CDC_SEEKL, NULL, result); break;
    case 2: CdControlF(CDC_READS, NULL); break;
    case 3: CdFlush(); break;
    default: CdControlB(CDC_PAUSE, NULL, result);
    }
    takeFrames(40);
    StUnSetRing();
    CdControlB(CDC_PAUSE, NULL, NULL);
    pass(61); /* whatever the drive's state had queued has passed */
    hwYield();
    StCdInterrupt();
    takeFrames(40);
    CdReady(1, result); /* a data end among it stays until it is read: the movie's first sector would read it */

    /* LIBCD works as ever: a file, then a movie from its first frame on. (With the shell open it asks for a disc.) */
    if (CdControlB(CDC_NOP, NULL, NULL) != 1 && (CdStatus() & CDS_SHELLOPEN)) return;
    readFile(100, 3);
    double from = clockNow;
    while (fileSectors > 0 && clockNow < from + 60) hwYield();
    EXPECT(fileSectors == 0 && memcmp(fileAt, (const u8[]){102, 0}, 2) == 0);
    CdControlB(CDC_PAUSE, NULL, NULL);
    playMovie(MOVIE_LBA, 0x1E0);
    for (int next = 1; next <= 9; next++) {
        from = clockNow;
        int got = 0;
        while (got == 0 && clockNow < from + 10) {
            hwYield();
            got = takeFrames(1);
        }
        EXPECTF(got == next, "frame %d, not %d", got, next);
    }
    StUnSetRing();
    EXPECT(CdControlB(CDC_PAUSE, NULL, NULL) == 1);
}

/* The state loaded: looked at, used. */
static void loaded(int in) {
    if (!in) return;
    memcpy(&game, &gameWas, sizeof game);
    backWaiting();
    ranges();
    run();
}

/* A frame given back whose place or length the game's memory has wrong: nothing past the ring is touched. */
static void strangeFrames(void) {
    static const int lengths[] = {0, 1, SLOTS - 2, SLOTS - 1, SLOTS, 1000, 65535};
    situation = MOVIE;
    for (int slot = 0; slot < SLOTS; slot++) {
        for (int i = 0; i < (int)(sizeof lengths / sizeof lengths[0]); i++) {
            seed = (uint64_t)(slot * 100 + i);
            memset(&game, 0x5A, sizeof game);
            StSetRing(ringAt, SLOTS);
            gameWas = game;
            ring[slot].m0_status = 4;
            ring[slot].m6_nSectors = (u16)lengths[i];
            EXPECT(StFreeRing((u32*)slotData(slot)) == 0);
            EXPECT(readSlot == (lengths[i] < SLOTS - 1 - slot ? slot + lengths[i] : SLOTS - 1));
            EXPECT(memcmp(game.bytes + 4096 + SLOTS * ST_HEADER, gameWas.bytes + 4096 + SLOTS * ST_HEADER,
                          sizeof game - 4096 - SLOTS * ST_HEADER) == 0);
        }
    }
    int stood = readSlot;
    u8* const strangers[] = {NULL, game.bytes, (u8*)ringAt, slotData(0) - 1, slotData(SLOTS), slotData(SLOTS) + 4096,
                             (u8*)(uintptr_t)-16};
    for (int i = 0; i < (int)(sizeof strangers / sizeof strangers[0]); i++) {
        for (int k = 0; k < SLOTS; k++) ring[k].m0_status = 4;
        EXPECT(StFreeRing((u32*)strangers[i]) == 1 && readSlot == stood);
    }
    StSetRing(NULL, 0);
}

/* A game's own states, taken at every step of a file and of movies with a player slower than the drive. */
static void sound(void) {
    static const int movies[][2] = {{MOVIE_LBA, 0x1E8}, {ENDLESS_LBA, 0x1E0}, {MOVIE_LBA + 80, 0x1C0}};
    situation = IDLE;
    play();
    for (int part = 0; part < 4; part++) {
        if (part == 0) readFile(300, 120);
        else playMovie(movies[part - 1][0], movies[part - 1][1]);
        for (int i = 0; i < 600; i++) {
            seed = (uint64_t)(part * 1000 + i);
            hwYield();
            EXPECT(stateSame(io));
            hostileState = seed;
            if (part > 0 && hostileBelow(30) == 0) takeFrames(1 + (int)hostileBelow(3));
            if (part > 0 && hostileBelow(200) == 0) StClearRing();
        }
        StUnSetRing();
        CdControlB(CDC_PAUSE, NULL, NULL);
        EXPECT(stateSame(io));
    }
}

int main(void) {
    static const int numbers[] = {INT32_MIN, -100000, -1, 0, SLOTS - 1, SLOTS, SLOTS + 1, 100000, INT32_MAX};
    static const char* const names[] = {"irqDepth", "ringSize", "writeSlot", "frameStart", "readSlot"};
    enum { NUMBERS = sizeof numbers / sizeof numbers[0], NAMES = sizeof names / sizeof names[0] };
    hostileMemory(&game, sizeof game);
    hostilePointer("ring", 0, 0);
    hostileFunction("cbSync", 0, 0);
    hostileFunction("cbReady", 0, 0);
    hostileFunction("cbRead", 0, 0);
    hostileFunction("cbData", 0, 0);
    hostileFunction("frameCallback", 0, 0);
    hostileFunction("endCallback", 0, 0);
    sound();
    strangeFrames();
    for (situation = 0; situation < SITUATIONS; situation++) {
        seed = 0;
        play();
        hostileTake(io);
        keepWaiting();
        gameWas = game;
        EXPECT(hostileLoad(io, 0));
        double was = clockNow;
        for (int i = 0; i < 400; i++) {
            seed = (uint64_t)situation << 32 | (uint64_t)(i + 1);
            clockNow = was;
            loaded(hostileLoad(io, seed));
        }
        for (int i = 0; i < NUMBERS * NAMES * 3; i++) {
            seed = (uint64_t)situation << 32 | (uint64_t)(1000 + i);
            clockNow = was;
            int in = stateWith(io, names[i % NAMES], 0, &numbers[i / NAMES % NUMBERS], sizeof(int));
            hostileState = seed;
            loaded(in);
        }
        /* writeSlot == frameStart == ringSize must not leave StCdInterrupt permanently stalled. */
        if (situation == MOVIE) {
            const int full = SLOTS, hugeSec = 0x123456;
            int wasWrite, wasStart, wasExpect;
            clockNow = was;
            statePut("writeSlot", 0, &full, &wasWrite, sizeof full);
            statePut("frameStart", 0, &full, &wasStart, sizeof full);
            statePut("expectSector", 0, &hugeSec, &wasExpect, sizeof hugeSec);
            loaded(hostileLoad(io, 0));
            statePut("writeSlot", 0, &wasWrite, NULL, sizeof wasWrite);
            statePut("frameStart", 0, &wasStart, NULL, sizeof wasStart);
            statePut("expectSector", 0, &wasExpect, NULL, sizeof wasExpect);
        }
        /* The ring just past the game's memory, with no slots. */
        const u8* end = game.bytes + sizeof game;
        const u32 none = 0;
        clockNow = was;
        statePut("ring", 0, &end, NULL, sizeof end);
        statePut("ringSize", 0, &none, NULL, sizeof none);
        loaded(hostileLoad(io, 0));
    }
    printf("libcdhostiletest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
