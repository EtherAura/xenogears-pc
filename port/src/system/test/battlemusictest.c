/* A random battle that keeps the area's song (battle_music): what a score
 * is by its name (port/src/game/main/songkind.c), when a room's or the world
 * map's song goes on, and the copy the world map leaves (battlemusic.c), with
 * small scores made here in the game's own sound driver. */
#include <stdio.h>
#include <string.h>
#include "common.h"
#include "main/sound.h"
#include "pc_gameplay.h"
#include "system/gameplay.h"
#include "system/settings.h"
#include "test/env.h"

static int checks;
#include "test/check.h"

/* gameplay.c asks (weak there): an online session holds the setting off. */
static int online;
int netplayActive(void) { return online; }

static int settingCases(void) {
    static const struct {
        const char* text;
        int mode;
    } cases[] = {{"0", 0}, {"1", 1}, {"2", 0}, {"-1", 0}, {"11", 0}, {"song", 0}, {"", 0}};

    CHECK(pcGameplayBattleMusic() == 0); /* unset */
    for (unsigned c = 0; c < sizeof(cases) / sizeof(*cases); c++) {
        testSetEnv("XG_BATTLE_MUSIC", cases[c].text);
        CHECK(pcGameplayBattleMusicSetting() == cases[c].mode);
        CHECK(pcGameplayBattleMusic() == cases[c].mode);
    }
    testSetEnv("XG_BATTLE_MUSIC", "1");
    online = 1;
    CHECK(pcGameplayBattleMusic() == 0);
    CHECK(pcGameplayBattleMusicSetting() == 1); /* the menu shows the player's choice */
    online = 0;
    CHECK(pcGameplayBattleMusic() == 1);
    return 0;
}

#ifndef _WIN32
SoundInstance* createMusicInstance(void* data);
void startMusicInstance(SoundInstance* inst, s32 volume, s32 time);
void initSoundArena(u8* buf, s32 size);
void initLoadedSampleTable(void);
void* allocateFromSoundArena(u32 size);
s32 getLargestSoundArenaGap(void);
s32 getSoundInstanceSize(s32 tracks);
u32 isMusicInstancePlaying(SoundInstance* inst);
void saveMusicInstanceSnapshot(SoundInstance* inst);
void setupReverb(s32 mode, s32 depth, s32 delay, s32 feedback);
void stopAllMusicInstances(void);
void resumeMusicInstance(SoundInstance* inst, s32 volume, s32 time);
void interpolateAudioParam(AudioParam* param);

s32 currentlyLoadedMusic, playMusicSubVar0;
SoundInstance *pMusic, *savedMusicInstance;
Wds* worldmapWdsResult;
_Alignas(16) u8 battleMusic[0x3200];

static int gauntlet;
int pcGauntletState(void) { return gauntlet; }

/* The driver's state, which main's data holds in the game, and the calls it
 * makes out of its files. Nothing here is heard: no reverb, no samples. */
s16 musicStatusFlag = 8; /* the error sound has played: an error starts no other */
s16 soundErrorCode;
s32 audioTickEvent, numMaxSoundEffectInstances, soundEffectVoiceCount, playSoundEffectVar0, spuUpdateCounter;
s32 soundArenaSize, reverbWorkAreaBlock, reverbClearSpuAddr, reverbClearBytesLeft;
s32 reverbWorkAreaSizes[10], spuAllocatedBlocks[12][4];
u32 pendingKeyOn, pendingKeyOff;
u16 spuDmaTransertEntry, loadWdsSub0SubVar0;
s16 spuDecodedDataHalf;
u8 soundReverbMode, soundReverbDelay, soundReverbFeedback;
SndVolume soundReverbDepthVolume;
void *reverbClearBuffer, *soundArenaHead;
u8* soundArenaEnd;
u8 errorSoundWds[0x40] = {[0x16] = 0x10}; /* 0x100000 bytes of samples: no room, so an error uploads nothing */
u8 errorSoundSed[0x40];
SpuXfer* loadWdsSub0SubVar1;
SoundVoice* spuVoiceOwners[24];
SoundInstance *pPlayingSoundsLinkedList, *pSoundEffectsInstances;
SeqFile* pLoadedSequencesLinkedList;
Wds* pLoadedWdsLinkedList;

/* The sound clock. A tick can come as soon as it is on again: it must not find
 * a second instance that counts as playing. */
static int clockOn = 1, secondPlays;
void DisableEvent(s32 event) { (void)event; clockOn = 0; }
void EnableEvent(s32 event) {
    (void)event;
    clockOn = 1;
    for (SoundInstance* i = pPlayingSoundsLinkedList; i != NULL; i = i->m0_next) {
        if (i != pMusic && isMusicInstancePlaying(i)) secondPlays = 1;
    }
}
void EnterCriticalSection(void) {}
void ExitCriticalSection(void) {}
void portYield(void) {}
s32 pcHeapRequestType(const char* name, s32 size) { (void)name; return size; }
u32 pcHeapTakeType(void) { return 0; }
enum { ECHO = 3 }; /* the chip has the world scores' kind of echo: only its values change */
void SpuGetReverbModeType(s32* type) { *type = ECHO; }
void SpuSetReverbModeType(s32 type) { (void)type; }
void SpuSetReverbModeDepth(s32 left, s32 right) { (void)left; (void)right; }
void SpuSetReverbModeDelayTime(s32 delay) { (void)delay; }
void SpuSetReverbModeFeedback(s32 feedback) { (void)feedback; }
void* SpuSetTransferCallback(void* func) { return func; }
void SpuSetTransferMode(s32 mode) { (void)mode; }
void SpuSetTransferStartAddr(s32 addr) { (void)addr; }
void SpuWrite(u8* data, s32 size) { (void)data; (void)size; }
void SpuRead(u8* data, s32 size) { (void)data; (void)size; }
s32 SpuReadDecodedData(void* data, s32 mode) { (void)data; (void)mode; return 0; }

/* A score in a larger buffer, which goes on past the score's end with text. */
enum { SCORE_SIZE = 0x60, NAME_AT = 0x30 };
static union {
    SeqFile file;
    char bytes[0x100];
} score;

static void makeScore(const char* name) {
    memset(&score, 'x', sizeof(score));
    memset(&score, 0, sizeof(score.file));
    memcpy(score.bytes, "smds", 4);
    score.file.m8_size = SCORE_SIZE;
    score.file.u14.s.m14_trackCount = 1; /* its offset is 0: a track without notes */
    score.file.u1C.s.m1E = NAME_AT;
    strcpy(score.bytes + NAME_AT, name);
}

static int kindOf(const char* name) {
    makeScore(name);
    return pcScoreKind(&score.file);
}

static const char* const sounds[] = {"yama",   "gesuido", "syounyuudou", "fubuki", "koujyou", "zeboim",
                                     "sabaku", "suijyo",  "suichu",      "musgi",  "zonbi"};
static const char* const shorts[] = {"sleeps", "sleepl", "over", "jin1", "ellie2"};
static const char silent[] = "Movie dammy music";
/* Ordinary names, and ones that only begin or end like a listed one. */
static const char* const songs[] = {"town", "battle1", "yama2", "yam", "ayama", "Yama", "jin", "jin2", "jin11",
                                    "ellie", "ellie22", "overs", "sleep", "sleepsl", "Movie", "Movie dammy musi",
                                    "movie dammy music"};

#define COUNT(list) (sizeof(list) / sizeof(*(list)))

static int kindCases(void) {
    for (unsigned i = 0; i < COUNT(sounds); i++) CHECK(kindOf(sounds[i]) == PC_SCORE_SOUNDS);
    for (unsigned i = 0; i < COUNT(shorts); i++) CHECK(kindOf(shorts[i]) == PC_SCORE_SHORT);
    CHECK(kindOf(silent) == PC_SCORE_SILENT);
    for (unsigned i = 0; i < COUNT(songs); i++) CHECK(kindOf(songs[i]) == PC_SCORE_SONG);

    /* A broken header: other first bytes, an effect bank's among them. */
    CHECK(pcScoreKind(NULL) == PC_SCORE_NONE);
    makeScore("town");
    memcpy(score.bytes, "seds", 4);
    CHECK(pcScoreKind(&score.file) == PC_SCORE_NONE);
    memcpy(score.bytes, "smdS", 4);
    CHECK(pcScoreKind(&score.file) == PC_SCORE_NONE);
    memset(score.bytes, 0, 4);
    CHECK(pcScoreKind(&score.file) == PC_SCORE_NONE);

    /* A name outside the score, though the buffer has one there. */
    makeScore("town");
    strcpy(score.bytes + SCORE_SIZE, "town");
    score.file.u1C.s.m1E = SCORE_SIZE;
    CHECK(pcScoreKind(&score.file) == PC_SCORE_NONE);
    score.file.u1C.s.m1E = 0xFFFF;
    CHECK(pcScoreKind(&score.file) == PC_SCORE_NONE);
    makeScore("town");
    score.file.m8_size = 0;
    CHECK(pcScoreKind(&score.file) == PC_SCORE_NONE);

    /* A name without its zero in the score: the one after the end is not its own. */
    makeScore("town");
    memcpy(score.bytes + SCORE_SIZE - 4, "town", 5);
    score.file.u1C.s.m1E = SCORE_SIZE - 4;
    CHECK(pcScoreKind(&score.file) == PC_SCORE_NONE);
    /* ... and with the zero as the score's last byte it is a name. */
    score.file.m8_size = SCORE_SIZE + 1;
    CHECK(pcScoreKind(&score.file) == PC_SCORE_SONG);
    return 0;
}

static u8 arena[0x4000] __attribute__((aligned(16)));

/* The game's driver plays the score, as a room's song starts. */
static void play(const char* name) {
    makeScore(name);
    initSoundArena(arena, sizeof(arena));
    pPlayingSoundsLinkedList = NULL;
    pMusic = createMusicInstance(&score.file);
    startMusicInstance(pMusic, 0x7F, 0);
    currentlyLoadedMusic = 5;
}

static int musicCases(void) {
    enum { GAME = 0x1D, LOADED = 5 };

    testSetEnv("XG_BATTLE_MUSIC", "0");
    play("town");
    CHECK(pMusic != NULL && pMusic->m8_seq == &score.file);
    CHECK(pcFieldBattleMusic(GAME) == GAME);

    testSetEnv("XG_BATTLE_MUSIC", "1");
    CHECK(pcFieldBattleMusic(GAME) == LOADED);
    CHECK(pcFieldBattleMusic(0) == LOADED);
    currentlyLoadedMusic = 0; /* a song's number like any other */
    CHECK(pcFieldBattleMusic(GAME) == 0);

    /* The other kinds, and no score. */
    for (unsigned i = 0; i < COUNT(sounds); i++) {
        play(sounds[i]);
        CHECK(pcFieldBattleMusic(GAME) == GAME);
    }
    for (unsigned i = 0; i < COUNT(shorts); i++) {
        play(shorts[i]);
        CHECK(pcFieldBattleMusic(GAME) == GAME);
    }
    play(silent);
    CHECK(pcFieldBattleMusic(GAME) == GAME);
    play("town");
    score.bytes[0] = 'S';
    CHECK(pcFieldBattleMusic(GAME) == GAME);

    /* Nothing loaded, and no instance. */
    play("town");
    currentlyLoadedMusic = -1;
    CHECK(pcFieldBattleMusic(GAME) == GAME);
    play("town");
    pMusic = NULL;
    CHECK(pcFieldBattleMusic(GAME) == GAME);

    /* Stopped, or never started, at full volume. */
    play("town");
    startMusicInstanceSub0(pMusic);
    CHECK(pMusic->m70_volume.mA_target > 0 && pcFieldBattleMusic(GAME) == GAME);
    play("town");
    pMusic = createMusicInstance(&score.file);
    playBattleMusic(pMusic, 0x7F, 0);
    CHECK(pMusic->m70_volume.mA_target > 0 && pcFieldBattleMusic(GAME) == GAME);

    /* Turned down to nothing, at once or still on the way; a quiet song goes on. */
    play("town");
    playBattleMusic(pMusic, 0, 0);
    CHECK(pcFieldBattleMusic(GAME) == GAME);
    playBattleMusic(pMusic, 1, 0);
    CHECK(pcFieldBattleMusic(GAME) == LOADED);
    playBattleMusic(pMusic, 0, 0x78);
    CHECK(pMusic->m70_volume.m0_value > 0 && pcFieldBattleMusic(GAME) == GAME);
    playBattleMusic(pMusic, 0x7F, 0x78);
    CHECK(pcFieldBattleMusic(GAME) == LOADED);

    /* A song whose own bank took the second resident one's room: the battle
     * asks for the game's, which loads that bank again. */
    play("town");
    playMusicSubVar0 = 1;
    CHECK(pcFieldBattleMusic(GAME) == GAME);
    CHECK(pcFieldBattleMusic(0) == 0);
    playMusicSubVar0 = 0;
    CHECK(pcFieldBattleMusic(GAME) == LOADED);

    online = 1;
    CHECK(pcFieldBattleMusic(GAME) == GAME);
    online = 0;
    CHECK(pcFieldBattleMusic(GAME) == LOADED);
    return 0;
}

/* ---- the world map ---- */

enum { WORLD_BANK = 0x2E, BATTLE_BANK = 0x26, TRACKS = 4, KIT_AT = 0x50, KIT_SIZE = 0x180, TICK = 777 };
static const u8 kit[2][5] = {{3, 0x11, 0x22, 0x33, 0x44}, {0x5F, 0x55, 0x66, 0x77, 0x88}};
static s32 arenaSize = sizeof(arena), emptyGap;

/* A score where the game has it. Its tracks have data, so each but the first
 * takes a channel. */
static void loadScore(const char* name, int bank, int percussion) {
    makeScore(name);
    score.file.u14.s.m14_trackCount = TRACKS;
    score.file.m16_sampleBank = bank;
    score.file.m1A_reverbMode = ECHO;
    score.file.m1B_reverbDepth = 0x20;
    score.file.u1C.s.m1C = 1;
    score.file.u1C.s.m1D = 2;
    for (u16 t = 0; t < TRACKS; t++) {
        u16 at = SCORE_SIZE + 0x10 * t;
        memcpy(score.bytes + 0x22 + 2 * t, &at, sizeof(at));
    }
    if (percussion) {
        score.file.u14.s.m15_percussionCount = 2;
        score.file.m20_drumKitOffset = KIT_AT;
        memcpy(score.bytes + KIT_AT, kit, sizeof(kit));
    }
    memcpy(battleMusic, score.bytes, sizeof(score));
}

/* The world map's song, some way in: it has changed its echo since it began. */
static void playWorld(const char* name, int percussion) {
    static Wds bank = {.m20_bankNumber = WORLD_BANK};

    loadScore(name, WORLD_BANK, percussion);
    initSoundArena(arena, arenaSize);
    initLoadedSampleTable();
    emptyGap = getLargestSoundArenaGap();
    pLoadedWdsLinkedList = worldmapWdsResult = &bank;
    pPlayingSoundsLinkedList = NULL;
    savedMusicInstance = NULL;
    memset(spuVoiceOwners, 0, sizeof(spuVoiceOwners));
    musicStatusFlag = 0x1000; /* echo on, and an error would be taken */
    soundErrorCode = 0;
    pMusic = createMusicInstance(battleMusic);
    startMusicInstance(pMusic, 0x7F, 0);
    setupReverb(ECHO, 0x1234, 7, 9);
    pendingKeyOn = 2;
    pendingKeyOff = 0x40;
    pMusic->m24_tickCount = TICK;
    for (int t = 0; t < TRACKS; t++) pMusic->m94_tracks[t].m14_pc += t + 1;
}

/* What the song has of the sound chip. */
typedef struct {
    SoundVoice* owners[24];
    u32 keyOn, keyOff;
    SndVolume depth;
    s16 depthValue;
    u8 mode, delay, feedback;
} Chip;

static Chip chipNow(void) {
    Chip c = {.keyOn = pendingKeyOn, .keyOff = pendingKeyOff, .depth = soundReverbDepthVolume,
              .depthValue = g_spuVolumes.m2C_reverbDepth, .mode = soundReverbMode, .delay = soundReverbDelay,
              .feedback = soundReverbFeedback};
    memcpy(c.owners, spuVoiceOwners, sizeof(c.owners));
    return c;
}

static int sameChannels(const Chip* a, const Chip* b) {
    return memcmp(a->owners, b->owners, sizeof(a->owners)) == 0 && a->keyOn == b->keyOn && a->keyOff == b->keyOff;
}

static int sameEcho(const Chip* a, const Chip* b) {
    return a->depth.left == b->depth.left && a->depth.right == b->depth.right && a->depthValue == b->depthValue &&
           a->mode == b->mode && a->delay == b->delay && a->feedback == b->feedback;
}

static int undisturbed(const Chip* before) {
    Chip now = chipNow();
    return sameChannels(before, &now) && sameEcho(before, &now);
}

static int noError(void) { return soundErrorCode == 0 && !(musicStatusFlag & 8); }

static int instances(void) {
    int n = 0;
    for (SoundInstance* i = pPlayingSoundsLinkedList; i != NULL; i = i->m0_next) n++;
    return n;
}

static int listed(const SoundInstance* inst) {
    for (SoundInstance* i = pPlayingSoundsLinkedList; i != NULL; i = i->m0_next) {
        if (i == inst) return 1;
    }
    return 0;
}

/* The battle's own song is to play, and nothing has changed. */
static int worldRefused(void) {
    Chip before = chipNow();
    int count = instances();

    return pcWorldBattleMusicKeep() == 0 && savedMusicInstance == NULL && instances() == count &&
           undisturbed(&before) && clockOn && noError();
}

/* The checks below can fail: a second instance takes the channels and sets
 * the score's first echo, and an error is seen. */
static int worldControlCases(void) {
    playWorld("town", 1);
    Chip before = chipNow();
    CHECK(before.owners[0] != NULL && before.owners[TRACKS - 2] != NULL && before.delay == 7);
    createMusicInstance(battleMusic);
    Chip after = chipNow();
    CHECK(!sameChannels(&before, &after) && !sameEcho(&before, &after));
    CHECK(noError());
    startMusicInstanceSub0(NULL);
    CHECK(!noError());
    return 0;
}

static int worldLeaveCases(void) {
    testSetEnv("XG_BATTLE_MUSIC", "0");
    playWorld("town", 1);
    CHECK(worldRefused());

    testSetEnv("XG_BATTLE_MUSIC", "1");
    playWorld("town", 1);
    for (gauntlet = 1; gauntlet <= 2; gauntlet++) CHECK(worldRefused());
    gauntlet = 0;
    online = 1;
    CHECK(worldRefused());
    online = 0;
    CHECK(pcWorldBattleMusicKeep() == 1);

    /* The other kinds, no score, and no instance. */
    for (unsigned i = 0; i < COUNT(sounds); i++) {
        playWorld(sounds[i], 0);
        CHECK(worldRefused());
    }
    for (unsigned i = 0; i < COUNT(shorts); i++) {
        playWorld(shorts[i], 0);
        CHECK(worldRefused());
    }
    playWorld(silent, 0);
    CHECK(worldRefused());
    playWorld("town", 0);
    battleMusic[0] = 'S';
    CHECK(worldRefused());
    playWorld("town", 0);
    pMusic = NULL;
    CHECK(worldRefused());

    /* Stopped, and turned down to nothing, also while it is still heard. */
    playWorld("town", 0);
    startMusicInstanceSub0(pMusic);
    CHECK(worldRefused());
    playWorld("town", 0);
    playBattleMusic(pMusic, 0, 0x78);
    CHECK(pMusic->m70_volume.m0_value > 0 && worldRefused());
    playBattleMusic(pMusic, 1, 0);
    CHECK(pcWorldBattleMusicKeep() == 1);

    /* Room for just one more instance with its percussion, and 16 bytes less. */
    playWorld("town", 1);
    s32 one = emptyGap - getLargestSoundArenaGap();
    CHECK(one > getSoundInstanceSize(TRACKS) + KIT_SIZE);
    arenaSize = (s32)sizeof(arena) - emptyGap + 2 * one;
    playWorld("town", 1);
    CHECK(pcWorldBattleMusicKeep() == 1);
    arenaSize -= 0x10;
    playWorld("town", 1);
    CHECK(pMusic != NULL && worldRefused());
    arenaSize = sizeof(arena);
    return 0;
}

/* Leaves for a battle with a song that has a loop marked (the driver's own
 * snapshot), and checks the song and its copy. */
static int worldKeep(int percussion) {
    static u8 songBefore[0x2000];
    s32 tracksEnd = getSoundInstanceSize(TRACKS);
    s32 size = tracksEnd + (percussion ? KIT_SIZE : 0);

    playWorld("town", percussion);
    saveMusicInstanceSnapshot(pMusic);
    CHECK(pMusic->m4_snapshot != NULL && size <= (s32)sizeof(songBefore));
    SoundInstance* song = pMusic;
    Chip before = chipNow();
    memcpy(songBefore, song, size);
    secondPlays = 0;

    CHECK(pcWorldBattleMusicKeep() == 1);
    SoundInstance* copy = savedMusicInstance;
    CHECK(pMusic == song && copy != NULL && copy != song);
    CHECK(undisturbed(&before));
    CHECK(memcmp(songBefore, song, size) == 0 && isMusicInstancePlaying(song));
    CHECK(clockOn && !secondPlays && noError());

    CHECK(!isMusicInstancePlaying(copy) && instances() == 2 && listed(copy) && listed(song));
    CHECK(copy->m4_snapshot == NULL && !(copy->m10_flags & 0x10));
    CHECK(copy->m8_seq == song->m8_seq && copy->m24_tickCount == TICK);
    CHECK(copy->m94_tracks[TRACKS - 1].m14_pc == song->m94_tracks[TRACKS - 1].m14_pc);
    if (percussion) {
        CHECK(copy->mC_percussion == (u8*)copy + tracksEnd);
        CHECK(memcmp(copy->mC_percussion, song->mC_percussion, KIT_SIZE) == 0);
        for (unsigned k = 0; k < COUNT(kit); k++) {
            CHECK(memcmp(copy->mC_percussion + 4 * kit[k][0], kit[k] + 1, 4) == 0);
        }
    } else {
        CHECK(copy->mC_percussion == NULL);
    }
    return 0;
}

static int worldKeepCases(void) {
    for (int percussion = 0; percussion <= 1; percussion++) {
        /* Back in this build: only the copy goes, and the song plays on. */
        CHECK(worldKeep(percussion) == 0);
        SoundInstance* song = pMusic;
        Chip before = chipNow();
        CHECK(pcWorldMusicKept() == 1);
        freeSoundInstance(savedMusicInstance);
        CHECK(undisturbed(&before) && isMusicInstancePlaying(song));
        CHECK(instances() == 1 && listed(song) && noError());
        freeSoundInstance(song);
        CHECK(instances() == 0 && getLargestSoundArenaGap() == emptyGap && noError());

        /* Back as the game itself does it (an older build with a state from
         * the fight): the song is freed, and the copy goes on in its place. */
        CHECK(worldKeep(percussion) == 0);
        SoundInstance* copy = savedMusicInstance;
        stopAllMusicInstances();
        freeSoundInstance(pMusic);
        pMusic = savedMusicInstance;
        savedMusicInstance = NULL;
        CHECK(instances() == 1 && listed(copy) && noError());
        resumeMusicInstance(pMusic, 0x7F, 0xF0);
        CHECK(isMusicInstancePlaying(copy) && copy->m24_tickCount == TICK && copy->m70_volume.mA_target == 0x7F00);
        CHECK(copy->m94_tracks[1].m2C_wds == worldmapWdsResult && noError());
        if (percussion) {
            CHECK(memcmp(copy->mC_percussion + 4 * kit[1][0], kit[1] + 1, 4) == 0);
        }
        freeSoundInstance(pMusic);
        CHECK(instances() == 0 && getLargestSoundArenaGap() == emptyGap && noError());
    }
    return 0;
}

enum { FULL = 0x7F, RAISE_TIME = 0xF0 /* the game's resume of the world map's song */ };

/* The sound clock's part in a volume that is on its way. */
static void volumeTicks(int n) {
    while (n-- > 0 && pMusic->m70_volume.m8_counter != 0) interpolateAudioParam(&pMusic->m70_volume);
}

/* The volume climbs from where it is to full, in the resume's time. */
static int climbs(void) {
    s32 last = pMusic->m70_volume.m0_value;

    CHECK(pMusic->m70_volume.mA_target == FULL << 8 && pMusic->m70_volume.m8_counter == RAISE_TIME);
    for (int t = 1; t <= RAISE_TIME; t++) {
        volumeTicks(1);
        CHECK(pMusic->m70_volume.m0_value > last && pMusic->m70_volume.m8_counter == RAISE_TIME - t);
        last = pMusic->m70_volume.m0_value;
    }
    CHECK(last == FULL << 24);
    return 0;
}

/* Back from a fight with a song that was turned down to volume over time, of
 * which some ticks have passed: all but its volume stays as it was. */
static int raiseFrom(int volume, int time, int ticks) {
    static _Alignas(16) u8 songBefore[0x2000];
    s32 size = getSoundInstanceSize(TRACKS) + KIT_SIZE;

    playWorld("town", 1);
    CHECK(pcWorldBattleMusicKeep() == 1 && size <= (s32)sizeof(songBefore));
    SoundInstance* song = pMusic;
    playBattleMusic(song, volume, time);
    volumeTicks(ticks);
    s32 low = song->m70_volume.m0_value;
    CHECK(low > 0 && low < FULL << 24);
    CHECK(pcWorldMusicKept() == 1);
    freeSoundInstance(savedMusicInstance);
    savedMusicInstance = NULL;
    Chip before = chipNow();
    memcpy(songBefore, song, size);

    pcWorldMusicRaise();
    CHECK(pMusic == song && song->m70_volume.m0_value == low); /* no jump, and not from silence */
    ((SoundInstance*)songBefore)->m70_volume = song->m70_volume;
    CHECK(memcmp(songBefore, song, size) == 0 && song->m24_tickCount == TICK);
    CHECK(undisturbed(&before) && isMusicInstancePlaying(song));
    CHECK(instances() == 1 && listed(song) && savedMusicInstance == NULL && clockOn && noError());
    CHECK(climbs() == 0);
    return 0;
}

static int worldRaiseCases(void) {
    static u8 songBefore[0x2000];
    s32 size = getSoundInstanceSize(TRACKS) + KIT_SIZE;

    CHECK(size <= (s32)sizeof(songBefore));
    testSetEnv("XG_BATTLE_MUSIC", "1");
    CHECK(raiseFrom(0x60, 0, 0) == 0);
    CHECK(raiseFrom(0x60, 0x78, 0x78) == 0); /* an attack's */
    CHECK(raiseFrom(0x60, 0x78, 0x20) == 0); /* ... still on its way down */
    CHECK(raiseFrom(1, 0, 0) == 0);
    CHECK(raiseFrom(0, 0x78, 0x77) == 0); /* one tick from silence */

    for (int mode = 0; mode <= 1; mode++) { /* a loaded state comes back whatever the switch says */
        testSetEnv("XG_BATTLE_MUSIC", mode ? "1" : "0");

        /* Silent: the sound clock has stopped the song and marked it, and it
         * goes on from there. */
        playWorld("town", 1);
        playBattleMusic(pMusic, 0, 0x78);
        volumeTicks(0x78);
        CHECK(pMusic->m70_volume.m0_value == 0);
        startMusicInstanceSub0(pMusic);
        pMusic->m10_flags |= 0x100;
        SoundInstance* song = pMusic;
        u8* at = song->m94_tracks[TRACKS - 1].m14_pc;
        CHECK(!isMusicInstancePlaying(song));
        pcWorldMusicRaise();
        CHECK(pMusic == song && isMusicInstancePlaying(song) && !(song->m10_flags & 0x100));
        CHECK(song->m24_tickCount == TICK && song->m94_tracks[TRACKS - 1].m14_pc == at);
        CHECK(instances() == 1 && clockOn && noError());
        CHECK(climbs() == 0);

        /* At full volume there is nothing to do. */
        playWorld("town", 1);
        Chip before = chipNow();
        memcpy(songBefore, pMusic, size);
        pcWorldMusicRaise();
        CHECK(memcmp(songBefore, pMusic, size) == 0 && undisturbed(&before) && noError());

        /* A song that was stopped, not faded out, is not started. */
        playWorld("town", 1);
        startMusicInstanceSub0(pMusic);
        pcWorldMusicRaise();
        CHECK(!isMusicInstancePlaying(pMusic) && noError());

        /* No instance: nothing, and no error. */
        playWorld("town", 1);
        before = chipNow();
        pMusic = NULL;
        pcWorldMusicRaise();
        CHECK(pMusic == NULL && instances() == 1 && undisturbed(&before) && clockOn && noError());
    }
    return 0;
}

/* Coming back asks the score that is loaded, not the switch. */
static int worldBackCases(void) {
    playWorld("town", 0);
    testSetEnv("XG_BATTLE_MUSIC", "1");
    loadScore("battle1", BATTLE_BANK, 0);
    CHECK(pcWorldMusicKept() == 0);
    testSetEnv("XG_BATTLE_MUSIC", "0");
    CHECK(pcWorldMusicKept() == 0);
    loadScore("town", WORLD_BANK, 0);
    CHECK(pcWorldMusicKept() == 1);
    testSetEnv("XG_BATTLE_MUSIC", "1");
    CHECK(pcWorldMusicKept() == 1);
    worldmapWdsResult = NULL;
    CHECK(pcWorldMusicKept() == 0);
    return 0;
}
#endif

/* The row's choice. Last: a stored choice takes the place of XG_BATTLE_MUSIC, which the cases above set. */
static int storedCases(void) {
    testSetEnv("XG_BATTLE_MUSIC", "0");
    pcGameplaySetBattleMusic(1);
    CHECK(pcGameplayBattleMusic() == 1 && settingsInt("battle_music", 0) == 1);
    pcGameplaySetBattleMusic(2); /* no such choice: the game's */
    CHECK(pcGameplayBattleMusic() == 0 && settingsInt("battle_music", 1) == 0);
    return 0;
}

int main(void) {
    CHECK(settingCases() == 0);
#ifndef _WIN32
    CHECK(kindCases() == 0);
    CHECK(musicCases() == 0);
    CHECK(worldControlCases() == 0);
    CHECK(worldLeaveCases() == 0);
    CHECK(worldKeepCases() == 0);
    CHECK(worldRaiseCases() == 0);
    CHECK(worldBackCases() == 0);
#endif
    CHECK(storedCases() == 0);
    printf("battlemusic: %d checks passed\n", checks);
    return 0;
}
