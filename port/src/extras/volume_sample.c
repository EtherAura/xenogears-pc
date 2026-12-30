#include "volume_sample.h"

#include <stddef.h>

/* Chosen from the data, in the same places on US and JP. Disc 2 has a
 * different movie with sound there too. A hearing test may change these. */
const XgSample xgSamples[XG_SAMPLE_COUNT] = {
    /* kind            file          bank          effect  sector  ms */
    {XG_SAMPLE_MUSIC,  0x1C, 0x14,  0x1C, 0x13,    -1,       0, 6000},
    {XG_SAMPLE_EFFECT, 0x2C, 0x03,  0x01, 0x02,  0x41,       0, 1000},
    {XG_SAMPLE_VOICE,  0x2C, 0x03,  0x2C, 0x07,  0x52,       0, 1500},
    {XG_SAMPLE_MOVIE,  0x19, 0x03,     0,    0,    -1,    2550, 6000},
};

static float squared(int percent) {
    int p = percent < 0 ? 0 : percent > 100 ? 100 : percent;
    return (float)(p * p) / 10000.0f;
}

float xgSampleGain(int kindPercent, int masterPercent) {
    return squared(kindPercent) * squared(masterPercent);
}

enum { REPEAT_MS = 700, HOLD_MS = 2000, FADE_MS = 250 };

static XgSampleAction startOrStop(XgSampleState* s, uint64_t now, int kind) {
    if (kind < 0 || kind >= XG_SAMPLE_COUNT) {
        *s = (XgSampleState){0};
        return XG_SAMPLE_STOP;
    }
    *s = (XgSampleState){&xgSamples[kind], now, now, 0, 1.0f};
    return XG_SAMPLE_START;
}

XgSampleAction xgSampleStep(XgSampleState* s, uint64_t now, int moved) {
    const XgSample* sample = s->playing;
    int moving = moved != XG_SAMPLE_TICK;
    if (sample == NULL || (moving && moved != sample->kind)) {
        return startOrStop(s, now, moved);
    }
    if (sample->effect >= 0) {
        /* Coalesce moves during the first 700 ms into one more play,
         * even if the slider has stopped by the time it is due. */
        uint64_t age = now - s->started;
        if (moving) s->pending = 1;
        if (s->pending && age >= REPEAT_MS) return startOrStop(s, now, sample->kind);
        if (age >= (uint64_t)sample->lengthMs) return startOrStop(s, now, XG_SAMPLE_END);
    } else {
        /* The score keeps playing and the movie excerpt can loop.
         * A move during the fade brings the same sound back up. */
        if (now - s->moved >= HOLD_MS + FADE_MS) return startOrStop(s, now, moved);
        if (moving) s->moved = now;
        uint64_t idle = now - s->moved;
        s->fade = idle <= HOLD_MS ? 1.0f : (float)(HOLD_MS + FADE_MS - idle) / FADE_MS;
    }
    return XG_SAMPLE_CONTINUE;
}
