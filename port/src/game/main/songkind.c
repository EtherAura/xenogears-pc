/* What a score is, by the short name every score carries: a song, or one of
 * the few that a battle cannot go on with. */
#include "common.h"
#include "main/sound.h"
#include "pc_gameplay.h"

#define SCORE_MAGIC 0x73646D73 /* "smds" */

/* Every other name is a song. */
static const struct {
    const char* name;
    s32 kind;
} scoreNames[] = {
    {"yama", PC_SCORE_SOUNDS},
    {"gesuido", PC_SCORE_SOUNDS},
    {"syounyuudou", PC_SCORE_SOUNDS},
    {"fubuki", PC_SCORE_SOUNDS},
    {"koujyou", PC_SCORE_SOUNDS},
    {"zeboim", PC_SCORE_SOUNDS},
    {"sabaku", PC_SCORE_SOUNDS},
    {"suijyo", PC_SCORE_SOUNDS},
    {"suichu", PC_SCORE_SOUNDS},
    {"musgi", PC_SCORE_SOUNDS},
    {"zonbi", PC_SCORE_SOUNDS},
    {"sleeps", PC_SCORE_SHORT},
    {"sleepl", PC_SCORE_SHORT},
    {"over", PC_SCORE_SHORT},
    {"jin1", PC_SCORE_SHORT},
    {"ellie2", PC_SCORE_SHORT},
    {"Movie dammy music", PC_SCORE_SILENT}, /* spelled so */
};

/* The score's name, NULL when it does not end inside the score. */
static const char* scoreName(const SeqFile* score) {
    const char* bytes = (const char*)score;
    u32 at;

    if (score == NULL || score->m0_magic != SCORE_MAGIC) {
        return NULL;
    }
    for (at = score->u1C.s.m1E; at < score->m8_size; at++) {
        if (bytes[at] == 0) {
            return bytes + score->u1C.s.m1E;
        }
    }
    return NULL;
}

static s32 sameName(const char* a, const char* b) {
    while (*a != 0 && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

s32 pcScoreKind(const SeqFile* score) {
    const char* name = scoreName(score);
    u32 i;

    if (name == NULL) {
        return PC_SCORE_NONE;
    }
    for (i = 0; i < sizeof(scoreNames) / sizeof(scoreNames[0]); i++) {
        if (sameName(name, scoreNames[i].name)) {
            return scoreNames[i].kind;
        }
    }
    return PC_SCORE_SONG;
}
