/* A random battle that starts without a change of music. The game loads a
 * battle's song only when it is not the one already loaded, so a battle that
 * names the loaded song lets it run on, with nothing to put back afterwards. */
#include "common.h"
#include "main/sound.h"
#include "pc_gameplay.h"

extern s32 currentlyLoadedMusic; /* src/main/kernel.c, -1 none */
u32 isMusicInstancePlaying(SoundInstance* inst);

s32 pcFieldBattleMusic(s32 id) {
    if (pcGameplayBattleMusic() != 1 || currentlyLoadedMusic == -1 || pMusic == NULL) {
        return id;
    }
    /* A room can stop its song or turn it down to nothing: the battle's own plays then. */
    if (!isMusicInstancePlaying(pMusic) || pMusic->m70_volume.mA_target <= 0) {
        return id;
    }
    return pcScoreKind(pMusic->m8_seq) == PC_SCORE_SONG ? currentlyLoadedMusic : id;
}
