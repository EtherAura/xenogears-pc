/* A random battle that keeps the area's song (XG_BATTLE_MUSIC): what a score
 * is by its name (port/src/game/main/songkind.c), and when the loaded song
 * goes on (battlemusic.c), with small scores made here in the game's own
 * sound driver. */
#include <stdio.h>
#include <string.h>
#include "common.h"
#include "main/sound.h"
#include "pc_gameplay.h"
#include "test/env.h"

static int checks;
#include "test/check.h"

/* gameplay.c asks (weak there): an online session holds the switch off. */
static int online;
int netplayActive(void) { return online; }

static int switchCases(void) {
    static const struct {
        const char* text;
        int mode;
    } cases[] = {{"0", 0}, {"1", 1}, {"2", 0}, {"-1", 0}, {"11", 0}, {"song", 0}, {"", 0}};

    CHECK(pcGameplayBattleMusic() == 0); /* unset */
    for (unsigned c = 0; c < sizeof(cases) / sizeof(*cases); c++) {
        testSetEnv("XG_BATTLE_MUSIC", cases[c].text);
        CHECK(pcGameplayBattleMusic() == cases[c].mode);
    }
    testSetEnv("XG_BATTLE_MUSIC", "1");
    online = 1;
    CHECK(pcGameplayBattleMusic() == 0);
    online = 0;
    CHECK(pcGameplayBattleMusic() == 1);
    return 0;
}

#ifndef _WIN32
SoundInstance* createMusicInstance(void* data);
void startMusicInstance(SoundInstance* inst, s32 volume, s32 time);
void initSoundArena(u8* buf, s32 size);

s32 currentlyLoadedMusic;
SoundInstance* pMusic;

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
u8 errorSoundWds[0x40], errorSoundSed[0x40];
SpuXfer* loadWdsSub0SubVar1;
SoundVoice* spuVoiceOwners[24];
SoundInstance *pPlayingSoundsLinkedList, *pSoundEffectsInstances;
SeqFile* pLoadedSequencesLinkedList;
Wds* pLoadedWdsLinkedList;

void DisableEvent(s32 event) { (void)event; }
void EnableEvent(s32 event) { (void)event; }
void EnterCriticalSection(void) {}
void ExitCriticalSection(void) {}
void portYield(void) {}
s32 pcHeapRequestType(const char* name, s32 size) { (void)name; return size; }
u32 pcHeapTakeType(void) { return 0; }
void SpuGetReverbModeType(s32* type) { *type = 0; }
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

/* The game's driver plays the score, as a room's song starts. */
static void play(const char* name) {
    static u8 arena[0x4000] __attribute__((aligned(16)));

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

    online = 1;
    CHECK(pcFieldBattleMusic(GAME) == GAME);
    online = 0;
    CHECK(pcFieldBattleMusic(GAME) == LOADED);
    return 0;
}
#endif

int main(void) {
    CHECK(switchCases() == 0);
#ifndef _WIN32
    CHECK(kindCases() == 0);
    CHECK(musicCases() == 0);
#endif
    printf("battlemusic: %d checks passed\n", checks);
    return 0;
}
