#ifndef PORT_EXTRAS_VOLUME_SAMPLE_H
#define PORT_EXTRAS_VOLUME_SAMPLE_H

/* The volume sliders' samples. The choices, clock and gain here need
 * neither a disc nor an audio device. volume_play.cpp does the playing. */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    XG_SAMPLE_TICK = -2, /* no move this frame */
    XG_SAMPLE_END = -1,
    XG_SAMPLE_MUSIC,
    XG_SAMPLE_EFFECT,
    XG_SAMPLE_VOICE,
    XG_SAMPLE_MOVIE,
    XG_SAMPLE_COUNT
};

typedef struct {
    int kind;
    int dir, file;
    int bankDir, bankFile; /* zero for a movie */
    int effect;            /* -1 for music and movies */
    int sector;            /* movie start, relative to the file */
    int lengthMs;
} XgSample;

extern const XgSample xgSamples[XG_SAMPLE_COUNT];

float xgSampleGain(int kindPercent, int masterPercent);

typedef struct {
    const XgSample* playing; /* NULL when quiet, start with the state zeroed */
    uint64_t started, moved;
    int pending;             /* a move since the last hit or cry */
    float fade;              /* multiplier on the stream's gain */
} XgSampleState;

typedef enum { XG_SAMPLE_STOP, XG_SAMPLE_START, XG_SAMPLE_CONTINUE } XgSampleAction;

/* now in milliseconds. moved is the slider's kind, XG_SAMPLE_TICK or
 * XG_SAMPLE_END. START replaces any previous sound, including its queue. */
XgSampleAction xgSampleStep(XgSampleState* s, uint64_t now, int moved);

#ifdef __cplusplus
}

namespace extras {
bool volumeSampleTick(); // true while the jukebox should wait
void volumeSampleEnd();
}
#endif

#endif
