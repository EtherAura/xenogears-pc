/*
 * The WebM reader (webm.c) and lacing, several frames in one block (RFC 9559),
 * which it does not take: only the video track's own laced blocks refuse a
 * file. Tiny files of an AV1 track and an Opus track, written here element by
 * element, each one cluster of a plain video keyframe and a laced block:
 * laced audio, in a SimpleBlock or in a BlockGroup's Block, leaves the video's
 * one frame, its time, its keyframe flag and its bytes; laced video is refused
 * with its reason and nothing left in the Webm. The Tracks element comes
 * before the cluster or after it: the same results.
 *
 *   webmtest   (its files go through webmtest.webm in the current directory, removed again)
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gpu/webm.h"

static int checks, failures;
#include "test/check.h"

#define SCRATCH "webmtest.webm"

typedef struct {
    uint8_t b[256];
    size_t n;
} Stream;

static void put(Stream* s, const uint8_t* p, size_t k) {
    if (s->n + k > sizeof(s->b)) {
        failures++;
        fprintf(stderr, "webmtest: a test stream longer than its buffer\n");
        return;
    }
    memcpy(s->b + s->n, p, k);
    s->n += k;
}

static void byte(Stream* s, uint8_t v) {
    put(s, &v, 1);
}

/* An EBML element (RFC 8794): its ID, whose value here keeps the length marker,
 * its data's size as a variable-length integer of one byte (so 126 at most: all
 * ones is an unknown size), its data. */
static void element(Stream* s, uint32_t id, const uint8_t* data, size_t k) {
    if (k > 126) {
        failures++;
        fprintf(stderr, "webmtest: an element too large for a size of one byte\n");
        return;
    }
    for (int shift = 24; shift >= 0; shift -= 8) {
        if (id >> shift != 0) {
            byte(s, (uint8_t)(id >> shift));
        }
    }
    byte(s, (uint8_t)(0x80 | k));
    put(s, data, k);
}

enum { VIDEO = 1, AUDIO = 2 }; /* the tracks' numbers, and their TrackTypes */

/* A TrackEntry: TrackNumber, TrackType, CodecID */
static void trackEntry(Stream* s, uint8_t track, const char* codec) {
    Stream e = {{0}, 0};
    element(&e, 0xD7, &track, 1);
    element(&e, 0x83, &track, 1);
    element(&e, 0x86, (const uint8_t*)codec, strlen(codec));
    element(s, 0xAE, e.b, e.n);
}

/* A block at its cluster's time with the data 01 02 03 04: a SimpleBlock (flags
 * bit 7: a keyframe), or a BlockGroup of a Block alone (no ReferenceBlock: a
 * keyframe). Laced (flags bits 1-2, 01: Xiph lacing), that data is two frames:
 * 01 their number less one, 02 the first one's size, 03 04 the first one, and
 * nothing left for the second. */
static void block(Stream* s, uint8_t track, int laced, int group) {
    uint8_t flags = (uint8_t)((group ? 0x00 : 0x80) | (laced ? 0x02 : 0x00));
    const uint8_t data[] = {(uint8_t)(0x80 | track), 0x00, 0x00, flags, 0x01, 0x02, 0x03, 0x04};
    if (group) {
        Stream g = {{0}, 0};
        element(&g, 0xA1, data, sizeof(data));
        element(s, 0xA0, g.b, g.n);
    } else {
        element(s, 0xA3, data, sizeof(data));
    }
}

/* The file: the EBML header (DocType webm) and a Segment of the Tracks and one
 * Cluster (Timestamp 0, a plain video SimpleBlock, a laced block of `laced`),
 * the Tracks first or last. */
static void file(Stream* s, uint8_t laced, int group, int tracksLast) {
    static const uint8_t zero[] = {0x00};
    Stream header = {{0}, 0}, tracks = {{0}, 0}, cluster = {{0}, 0}, segment = {{0}, 0};
    element(&header, 0x4282, (const uint8_t*)"webm", 4);
    trackEntry(&tracks, VIDEO, "V_AV1");
    trackEntry(&tracks, AUDIO, "A_OPUS");
    element(&cluster, 0xE7, zero, sizeof(zero));
    block(&cluster, VIDEO, 0, 0);
    block(&cluster, laced, 1, group);
    if (!tracksLast) {
        element(&segment, 0x1654AE6B, tracks.b, tracks.n);
    }
    element(&segment, 0x1F43B675, cluster.b, cluster.n);
    if (tracksLast) {
        element(&segment, 0x1654AE6B, tracks.b, tracks.n);
    }
    s->n = 0;
    element(s, 0x1A45DFA3, header.b, header.n);
    element(s, 0x18538067, segment.b, segment.n);
}

/* s as a file, opened: webmOpen's result */
static int openStream(const Stream* s, const char* what, Webm* w, char* err, size_t errCap) {
    memset(w, 0xFF, sizeof(*w)); /* so that what webmOpen leaves in it is its own */
    snprintf(err, errCap, "webmOpen was not called");
    FILE* f = fopen(SCRATCH, "wb");
    size_t n = f != NULL ? fwrite(s->b, 1, s->n, f) : 0;
    int written = f != NULL && fclose(f) == 0 && n == s->n;
    EXPECTF(written, "%s: cannot write %s", what, SCRATCH);
    if (!written) {
        memset(w, 0, sizeof(*w));
        return 0;
    }
    return webmOpen(w, SCRATCH, err, errCap);
}

/* The file opens with the video's one frame: track 1, time 0, a keyframe, 01 02 03 04. */
static void opens(const Stream* s, const char* what) {
    static const uint8_t want[] = {0x01, 0x02, 0x03, 0x04};
    char err[256];
    Webm w;
    int ok = openStream(s, what, &w, err, sizeof(err));
    EXPECTF(ok, "%s: refused: %s", what, err);
    if (ok) {
        EXPECTF(w.track == VIDEO && strcmp(w.codec, "V_AV1") == 0, "%s: track %d (%s), want 1 (V_AV1)", what, w.track,
                w.codec);
        EXPECTF(w.frames == 1, "%s: %d frames, want 1", what, w.frames);
    }
    if (ok && w.frames == 1) {
        const WebmFrame* f = &w.frame[0];
        EXPECTF(f->timeNs == 0 && f->key == 1 && f->size == 4, "%s: time %lld, key %d, size %u, want 0, 1, 4", what,
                (long long)f->timeNs, f->key, (unsigned)f->size);
        uint8_t* buf = NULL;
        size_t cap = 0;
        size_t n = webmRead(&w, 0, &buf, &cap);
        EXPECTF(n == sizeof(want) && memcmp(buf, want, sizeof(want)) == 0,
                "%s: webmRead gave %zu bytes, or others than 01 02 03 04", what, n);
        free(buf);
    }
    printf("webmtest: %s: %s\n", what, ok ? "opened" : err);
    webmClose(&w);
    EXPECTF(remove(SCRATCH) == 0, "%s: cannot remove %s", what, SCRATCH);
}

/* The file is refused for its lacing, and the Webm is left zeroed. */
static void refused(const Stream* s, const char* what) {
    static const Webm zeroed;
    char err[256];
    Webm w;
    int ok = openStream(s, what, &w, err, sizeof(err));
    EXPECTF(!ok && strcmp(err, "laced blocks are not supported") == 0,
            "%s: %s, want \"laced blocks are not supported\"", what, ok ? "opened" : err);
    if (!ok) {
        EXPECTF(memcmp(&w, &zeroed, sizeof(w)) == 0, "%s: refused, but the Webm is not zeroed", what);
    }
    printf("webmtest: %s: %s\n", what, ok ? "opened" : err);
    webmClose(&w);
    /* (on Windows this also fails for a file webmOpen left open) */
    EXPECTF(remove(SCRATCH) == 0, "%s: cannot remove %s", what, SCRATCH);
}

/* The first case's file, byte by byte: what file() must give for it. */
static const uint8_t lacedAudio[] = {
    0x1A, 0x45, 0xDF, 0xA3, 0x87, 0x42, 0x82, 0x84, 'w', 'e', 'b', 'm', /* EBML: DocType */
    0x18, 0x53, 0x80, 0x67, 0xC0,                                       /* Segment, 64 bytes */
    0x16, 0x54, 0xAE, 0x6B, 0x9F,                                       /* Tracks, 31 bytes */
    0xAE, 0x8D, 0xD7, 0x81, 0x01, 0x83, 0x81, 0x01, 0x86, 0x85, 'V', '_', 'A', 'V', '1', //
    0xAE, 0x8E, 0xD7, 0x81, 0x02, 0x83, 0x81, 0x02, 0x86, 0x86, 'A', '_', 'O', 'P', 'U', 'S', //
    0x1F, 0x43, 0xB6, 0x75, 0x97, 0xE7, 0x81, 0x00,             /* Cluster, 23 bytes: Timestamp 0 */
    0xA3, 0x88, 0x81, 0x00, 0x00, 0x80, 0x01, 0x02, 0x03, 0x04, /* track 1, a keyframe */
    0xA3, 0x88, 0x82, 0x00, 0x00, 0x82, 0x01, 0x02, 0x03, 0x04, /* track 2, laced */
};

int main(void) {
    Stream s = {{0}, 0};

    file(&s, AUDIO, 0, 0);
    EXPECTF(s.n == sizeof(lacedAudio) && memcmp(s.b, lacedAudio, sizeof(lacedAudio)) == 0,
            "the test's own writer: %zu bytes, or others than the %zu written out", s.n, sizeof(lacedAudio));
    opens(&s, "a laced audio SimpleBlock");
    file(&s, AUDIO, 0, 1);
    opens(&s, "a laced audio SimpleBlock, Tracks after the Cluster");
    file(&s, AUDIO, 1, 0);
    opens(&s, "a laced audio Block in a BlockGroup");
    file(&s, AUDIO, 1, 1);
    opens(&s, "a laced audio Block in a BlockGroup, Tracks after the Cluster");

    file(&s, VIDEO, 0, 0);
    refused(&s, "a laced video SimpleBlock");
    file(&s, VIDEO, 0, 1);
    refused(&s, "a laced video SimpleBlock, Tracks after the Cluster");
    file(&s, VIDEO, 1, 0);
    refused(&s, "a laced video Block in a BlockGroup");
    file(&s, VIDEO, 1, 1);
    refused(&s, "a laced video Block in a BlockGroup, Tracks after the Cluster");

    printf("webmtest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
