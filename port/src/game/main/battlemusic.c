/* A random battle that starts without a change of music.
 *
 * Rooms: the game loads a battle's song only when it is not the one already
 * loaded, so a battle that names the loaded song lets it run on, with nothing
 * to put back afterwards. Loading the battle's song also loads the second
 * resident sample bank again where the room's song took its place, and a sound
 * of the battle's plays from that bank: in such a room the battle's own song
 * plays, as in the game.
 *
 * The world map swaps the songs itself: it holds its own in savedMusicInstance
 * while the battle's plays, and takes it back afterwards. A song that goes on
 * leaves a stopped copy there, so a state saved in the fight holds what every
 * build looks for on the way back. */
#include "common.h"
#include "main/sound.h"
#include "pc_gameplay.h"

extern s32 currentlyLoadedMusic; /* src/main/kernel.c, -1 none */
extern s32 playMusicSubVar0;     /* src/main/kernel.c, 1 while the second resident bank is unloaded */
extern u8 battleMusic[0x3200];   /* main: the score of the field's or the world map's music */
extern s32 audioTickEvent;       /* the sound clock */

void DisableEvent(s32 event);
void EnableEvent(s32 event);
void* allocateFromSoundArena(u32 size); /* src/main/sound.c */
void copySoundMemory(void* dst, void* src, s32 size);
u32 isMusicInstancePlaying(SoundInstance* inst); /* src/main/sequencer.c */
s32 getSoundInstanceSize(s32 tracks);
void initPercussions(SoundInstance* inst, SeqFile* seq);
void addActiveSoundInstance(SoundInstance* inst);

enum {
    FLAG_SNAPSHOT = 0x10, /* SoundInstance m10_flags */
    FLAG_PLAYING = 0x8000,
    PERCUSSION_SIZE = 0x180 /* the table createMusicInstance() asks for after the tracks */
};

/* The music is a song that can be heard. A room can stop its song or turn it
 * down to nothing: the battle's own plays then. */
static s32 songPlays(void) {
    return pMusic != NULL && isMusicInstancePlaying(pMusic) && pMusic->m70_volume.mA_target > 0 &&
           pcScoreKind(pMusic->m8_seq) == PC_SCORE_SONG;
}

s32 pcFieldBattleMusic(s32 id) {
    if (pcGameplayBattleMusic() != 1 || currentlyLoadedMusic == -1 || playMusicSubVar0 != 0) {
        return id;
    }
    return songPlays() ? currentlyLoadedMusic : id;
}

/* A stopped copy of a song that plays, in the list of instances, made as
 * saveMusicInstanceSnapshot() makes its own: the song keeps its channels and
 * its echo, which createMusicInstance() would take. NULL without room. */
static SoundInstance* stoppedCopy(SoundInstance* song) {
    SeqFile* score = song->m8_seq;
    s32 tracksEnd = getSoundInstanceSize(score->u14.s.m14_trackCount);
    s32 size = tracksEnd;
    SoundInstance* copy;

    if (score->u14.s.m15_percussionCount != 0) {
        size += PERCUSSION_SIZE;
    }
    copy = allocateFromSoundArena(PC_HEAP_OF(SoundInstance, size));
    if (copy == NULL) {
        EnableEvent(audioTickEvent); /* without room the allocation leaves the clock off */
        return NULL;
    }
    DisableEvent(audioTickEvent); /* no tick moves the song on half way through the copy */
    copySoundMemory(copy, song, tracksEnd);
    copy->m4_snapshot = NULL;
    copy->m10_flags &= ~(FLAG_PLAYING | FLAG_SNAPSHOT);
    if (score->u14.s.m15_percussionCount != 0) {
        initPercussions(copy, score); /* its own table, not the song's */
    }
    addActiveSoundInstance(copy); /* turns the clock on again */
    return copy;
}

s32 pcWorldBattleMusicKeep(void) {
    SoundInstance* copy;

    if (pcGameplayBattleMusic() != 1 || pcGauntletState() != 0 || !songPlays()) {
        return 0;
    }
    copy = stoppedCopy(pMusic);
    if (copy == NULL) {
        return 0;
    }
    savedMusicInstance = copy;
    return 1;
}

s32 pcWorldMusicKept(void) {
    const SeqFile* score = (const SeqFile*)battleMusic;

    return worldmapWdsResult != NULL && score->m16_sampleBank == worldmapWdsResult->m20_bankNumber;
}

/* Back at full volume, over the time the game takes to bring its own song back.
 * A script can have turned the song down before the fight, and an attack in it
 * can turn it down for good. The volume moves from where it is and the song
 * plays on; one that reached silence, where the driver stops it, goes on from
 * there. */
void pcWorldMusicRaise(void) {
    if (pMusic != NULL) {
        playBattleMusic(pMusic, 0x7F, 0xF0);
    }
}
