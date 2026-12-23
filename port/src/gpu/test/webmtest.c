/*
 * The WebM reader (webm.c) on tiny files written here element by element.
 *
 * What it takes from a whole file: the keyframe flags of SimpleBlocks and
 * BlockGroups; the first video track alone, among other tracks' blocks; a time
 * before its cluster's; the frames of Tracks that come after the Cluster; a
 * cluster of unknown size, ended by the next one; a BlockGroup that claims more
 * than its cluster holds, ended with it; the DocTypes webm and matroska.
 * The times by the file's TimestampScale, its Info before the Cluster or after it;
 * by the default one where that is empty, cut or not there; up to the largest and
 * down to the smallest it takes.
 *
 * What it refuses, each with its own reason and nothing left in the Webm:
 * another DocType, no Segment, no video track, a video track without frames or
 * with ContentEncodings, laced video, an element of unknown size in a cluster (a
 * SimpleBlock, a BlockGroup, the Timestamp) or in a BlockGroup (its Block, its
 * ReferenceBlock), a TimestampScale of 0, a time out of range (a cluster's or a
 * video frame's, not another track's block's), a file that is not there.
 *
 * What webmRead gives: each frame's bytes and size, in a buffer that grows for a
 * larger frame, and 0 for an index outside the frames.
 *
 * Lacing, several frames in one block (RFC 9559), which it does not take: only
 * the video track's own laced blocks refuse a file. Files of an AV1 track and
 * an Opus track, each one cluster of a plain video keyframe and a laced block:
 * laced audio, in a SimpleBlock or in a BlockGroup's Block, leaves the video's
 * one frame, its time, its keyframe flag and its bytes; laced video is refused
 * with its reason and nothing left in the Webm. The Tracks element comes
 * before the cluster or after it: the same results.
 *
 * Files cut short: the index holds exactly the frames that are whole in the
 * file. A block that claims far more data than the file has is left out, alone
 * (no frames: refused) or after a good one; and a file of two clusters, cut at
 * every length from the end of its first block to its full size, opens with the
 * SimpleBlocks and BlockGroups that end within the cut, each frame's place,
 * time, keyframe flag and bytes as they were written.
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

/* An element's ID (RFC 8794), whose value here keeps the length marker */
static void putId(Stream* s, uint32_t id) {
    for (int shift = 24; shift >= 0; shift -= 8) {
        if (id >> shift != 0) {
            byte(s, (uint8_t)(id >> shift));
        }
    }
}

/* An EBML element: its ID, its data's size as a variable-length integer of one
 * byte (so 126 at most: all ones is an unknown size), its data. */
static void element(Stream* s, uint32_t id, const uint8_t* data, size_t k) {
    if (k > 126) {
        failures++;
        fprintf(stderr, "webmtest: an element too large for a size of one byte\n");
        return;
    }
    putId(s, id);
    byte(s, (uint8_t)(0x80 | k));
    put(s, data, k);
}

/* The same with a size of eight bytes (0x01, then 56 bits), its data written
 * after it: begin() gives it an unknown size (all ones) and returns where the
 * data starts; setSize() with that place makes the size known, the data's own
 * or whatever the file is to claim. */
static size_t begin(Stream* s, uint32_t id) {
    static const uint8_t unknown[] = {0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    putId(s, id);
    put(s, unknown, sizeof(unknown));
    return s->n;
}

static void setSize(Stream* s, size_t data, uint64_t size) {
    for (size_t i = 1; i <= 7 && i <= data; i++) {
        s->b[data - i] = (uint8_t)(size >> (8 * (i - 1)));
    }
}

enum { VIDEO = 1, AUDIO = 2 }; /* the TrackTypes, and the tracks' numbers where a file has one of each */

/* A TrackEntry: TrackNumber, TrackType, CodecID and, `encoded`, ContentEncodings
 * of one ContentEncoding, empty (its defaults: compressed with zlib) */
static void trackEntry(Stream* s, uint8_t number, uint8_t type, const char* codec, int encoded) {
    static const uint8_t encoding[] = {0x62, 0x40, 0x80};
    Stream e = {{0}, 0};
    element(&e, 0xD7, &number, 1);
    element(&e, 0x83, &type, 1);
    element(&e, 0x86, (const uint8_t*)codec, strlen(codec));
    if (encoded) {
        element(&e, 0x6D80, encoding, sizeof(encoding));
    }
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
    trackEntry(&tracks, VIDEO, VIDEO, "V_AV1", 0);
    trackEntry(&tracks, AUDIO, AUDIO, "A_OPUS", 0);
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

/* The file is refused with exactly the reason `why`, and the Webm is left zeroed. */
static void refused(const Stream* s, const char* why, const char* what) {
    static const Webm zeroed;
    char err[256];
    Webm w;
    int ok = openStream(s, what, &w, err, sizeof(err));
    EXPECTF(!ok && strcmp(err, why) == 0, "refusals: %s: %s, want \"%s\"", what, ok ? "opened" : err, why);
    if (!ok) {
        EXPECTF(memcmp(&w, &zeroed, sizeof(w)) == 0, "refusals: %s: refused (\"%s\"), but the Webm is not zeroed", what,
                err);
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

/* A file of the video track alone and one Cluster (Timestamp 0) whose last block
 * claims 0xFFFFFFF0 bytes where 8 are left, the data of block() above: a
 * SimpleBlock, or a Block in a BlockGroup whose own size is right. With `good`,
 * a plain keyframe comes before it. */
static void largeFile(Stream* s, int good, int group, int laced) {
    static const uint8_t zero[] = {0x00};
    const uint8_t flags = (uint8_t)((group ? 0x00 : 0x80) | (laced ? 0x02 : 0x00));
    const uint8_t data[] = {0x80 | VIDEO, 0x00, 0x00, flags, 0x01, 0x02, 0x03, 0x04};
    Stream header = {{0}, 0}, tracks = {{0}, 0}, large = {{0}, 0}, cluster = {{0}, 0}, segment = {{0}, 0};
    element(&header, 0x4282, (const uint8_t*)"webm", 4);
    trackEntry(&tracks, VIDEO, VIDEO, "V_AV1", 0);
    setSize(&large, begin(&large, group ? 0xA1 : 0xA3), 0xFFFFFFF0u);
    put(&large, data, sizeof(data));
    element(&cluster, 0xE7, zero, sizeof(zero));
    if (good) {
        block(&cluster, VIDEO, 0, 0);
    }
    if (group) {
        element(&cluster, 0xA0, large.b, large.n);
    } else {
        put(&cluster, large.b, large.n);
    }
    element(&segment, 0x1654AE6B, tracks.b, tracks.n);
    element(&segment, 0x1F43B675, cluster.b, cluster.n);
    s->n = 0;
    element(s, 0x1A45DFA3, header.b, header.n);
    element(s, 0x18538067, segment.b, segment.n);
}

/* largeFile() of the SimpleBlock alone, byte by byte */
static const uint8_t largeBlock[] = {
    0x1A, 0x45, 0xDF, 0xA3, 0x87, 0x42, 0x82, 0x84, 'w', 'e', 'b', 'm', /* EBML: DocType */
    0x18, 0x53, 0x80, 0x67, 0xAD,                                       /* Segment, 45 bytes */
    0x16, 0x54, 0xAE, 0x6B, 0x8F,                                       /* Tracks, 15 bytes */
    0xAE, 0x8D, 0xD7, 0x81, 0x01, 0x83, 0x81, 0x01, 0x86, 0x85, 'V', '_', 'A', 'V', '1', //
    0x1F, 0x43, 0xB6, 0x75, 0x94, 0xE7, 0x81, 0x00,       /* Cluster, 20 bytes: Timestamp 0 */
    0xA3, 0x01, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xF0, /* SimpleBlock, 4294967280 bytes */
    0x81, 0x00, 0x00, 0x80, 0x01, 0x02, 0x03, 0x04,       /* track 1, a keyframe */
};

/* A frame as the writer below put it in the file: the element it is in, its
 * data's place, what the index must say of it, and where its SimpleBlock or
 * BlockGroup ends (a file cut before that does not have it whole). */
typedef struct {
    const char* form;
    size_t offset, size, end;
    int key;
    int64_t timeNs;
} Written;

/* A file of Clusters and the frames the index must have of it: those of the video
 * track `track` */
typedef struct {
    Stream s;
    uint8_t track;
    Written frame[6];
    int frames;
    int blocks;              /* every track's so far */
    size_t segment, cluster; /* where the Segment's and the last Cluster's data start */
    uint8_t ms;              /* the last Cluster's Timestamp */
} Clusters;

/* The file up to its first Cluster: the EBML header, the Segment (begun: its size
 * is unknown until endSegment()), the Tracks */
static void beginSegment(Clusters* c, uint8_t track, const Stream* tracks) {
    Stream header = {{0}, 0};
    memset(c, 0, sizeof(*c));
    c->track = track;
    element(&header, 0x4282, (const uint8_t*)"webm", 4);
    element(&c->s, 0x1A45DFA3, header.b, header.n);
    c->segment = begin(&c->s, 0x18538067);
    element(&c->s, 0x1654AE6B, tracks->b, tracks->n);
}

static void endSegment(Clusters* c) {
    setSize(&c->s, c->segment, c->s.n - c->segment);
}

/* A Cluster at ms, its size unknown until endCluster() */
static void beginCluster(Clusters* c, uint8_t ms) {
    c->cluster = begin(&c->s, 0x1F43B675);
    c->ms = ms;
    element(&c->s, 0xE7, &ms, 1);
}

static void endCluster(Clusters* c) {
    setSize(&c->s, c->cluster, c->s.n - c->cluster);
}

/* The next block of the last Cluster, relMs after it (or before, negative): a
 * SimpleBlock, or a BlockGroup of a Block and, for no keyframe, a ReferenceBlock.
 * Every block has a length and bytes of its own. All sizes are known, of eight
 * bytes. */
static void frame(Clusters* c, uint8_t track, int relMs, int key, int group) {
    static const uint8_t back[] = {0xD8}; /* the reference: 40 ms before */
    const uint8_t head[] = {(uint8_t)(0x80 | track), (uint8_t)((unsigned)relMs >> 8), (uint8_t)relMs,
                            key && !group ? 0x80 : 0x00};
    Stream* s = &c->s;
    int k = c->blocks++;
    size_t size = (size_t)k + 3;
    size_t g = group ? begin(s, 0xA0) : 0;
    size_t b = begin(s, group ? 0xA1 : 0xA3);
    put(s, head, sizeof(head));
    size_t offset = s->n;
    for (size_t i = 0; i < size; i++) {
        byte(s, (uint8_t)(0x10 * (k + 1) + (int)i));
    }
    setSize(s, b, s->n - b);
    if (group) {
        if (!key) {
            element(s, 0xFB, back, sizeof(back));
        }
        setSize(s, g, s->n - g);
    }
    if (track == c->track) {
        Written* f = &c->frame[c->frames++];
        f->form = group ? (key ? "a BlockGroup without a ReferenceBlock" : "a BlockGroup with a ReferenceBlock")
                        : (key ? "a SimpleBlock of flags 0x80" : "a SimpleBlock of flags 0x00");
        f->offset = offset;
        f->size = size;
        f->end = s->n;
        f->key = key;
        f->timeNs = (int64_t)(c->ms + relMs) * 1000000; /* (no Info: a tick is 1 ms) */
    }
}

/* The elements of twoClusters() whose size is unknown, a sum */
enum { UNKNOWN_SEGMENT = 1, UNKNOWN_FIRST = 2, UNKNOWN_SECOND = 4 };

/* A file of the video track and two Clusters, each of a keyframe and another
 * frame in SimpleBlocks and one more in a BlockGroup. */
static void twoClusters(Clusters* c, int unknown) {
    static const uint8_t ms[] = {100, 220};
    Stream tracks = {{0}, 0};
    trackEntry(&tracks, VIDEO, VIDEO, "V_AV1", 0);
    beginSegment(c, VIDEO, &tracks);
    for (int i = 0; i < 2; i++) {
        beginCluster(c, ms[i]);
        frame(c, VIDEO, 0, 1, 0);
        frame(c, VIDEO, 40, 0, 0);
        frame(c, VIDEO, 80, 0, 1);
        if (!(unknown & (i == 0 ? UNKNOWN_FIRST : UNKNOWN_SECOND))) {
            endCluster(c);
        }
    }
    if (!(unknown & UNKNOWN_SEGMENT)) {
        endSegment(c);
    }
}

/* The Webm's frames are the first `whole` of c, and each reads back in full. */
static void holds(Webm* w, const Clusters* c, int whole, const char* what) {
    uint8_t* buf = NULL;
    size_t cap = 0;
    EXPECTF(w->frames == whole, "%s: %d frames, want %d", what, w->frames, whole);
    for (int i = 0; i < whole && i < w->frames; i++) {
        const WebmFrame* f = &w->frame[i];
        const Written* want = &c->frame[i];
        int same = f->offset == want->offset && f->size == want->size && f->key == want->key &&
                   f->timeNs == want->timeNs;
        EXPECTF(same, "%s: frame %d, %s: %u bytes at %llu, key %d, time %lld, want %zu at %zu, %d, %lld", what, i,
                want->form, (unsigned)f->size, (unsigned long long)f->offset, f->key, (long long)f->timeNs, want->size,
                want->offset, want->key, (long long)want->timeNs);
        if (same) {
            size_t n = webmRead(w, i, &buf, &cap);
            EXPECTF(n == want->size && memcmp(buf, c->s.b + want->offset, n) == 0,
                    "%s: frame %d: webmRead gave %zu bytes of %zu, or others than written", what, i, n, want->size);
        }
    }
    free(buf);
}

/* c's file, cut to `length` bytes, opens with its video track and the first
 * `whole` of its frames. */
static void indexed(const Clusters* c, size_t length, int whole, const char* what) {
    char err[256];
    Stream s = c->s;
    s.n = length;
    Webm w;
    int ok = openStream(&s, what, &w, err, sizeof(err));
    EXPECTF(ok, "%s: refused: %s", what, err);
    if (ok) {
        EXPECTF(w.track == c->track && strcmp(w.codec, "V_AV1") == 0, "%s: track %d (%s), want %d (V_AV1)", what,
                w.track, w.codec, c->track);
        holds(&w, c, whole, what);
    }
    webmClose(&w);
    EXPECTF(remove(SCRATCH) == 0, "%s: cannot remove %s", what, SCRATCH);
}

/* twoClusters() cut at every length from the end of its first block to its full
 * size: each opens with the frames that end within the cut. */
static void cuts(int unknown, const char* what) {
    Clusters c;
    twoClusters(&c, unknown);
    int lengths = 0, before = failures;
    for (size_t length = c.frame[0].end; length <= c.s.n; length++, lengths++) {
        char at[160];
        snprintf(at, sizeof(at), "%s, cut to %zu of %zu bytes", what, length, c.s.n);
        int whole = 0;
        while (whole < c.frames && c.frame[whole].end <= length) {
            whole++;
        }
        indexed(&c, length, whole, at);
    }
    printf("webmtest: %s: cut at %d lengths, %d checks failed\n", what, lengths, failures - before);
}

/* A file of one Cluster, begun by the caller up to its last block: whole, it
 * opens with all of its frames. */
static void oneCluster(Clusters* c, const char* what) {
    int before = failures;
    endCluster(c);
    endSegment(c);
    indexed(c, c->s.n, c->frames, what);
    printf("webmtest: %s: %d frames, %d checks failed\n", what, c->frames, failures - before);
}

/* A keyframe is a SimpleBlock with bit 7 of its flags, or a BlockGroup without a
 * ReferenceBlock. */
static void keyFlags(void) {
    Clusters c;
    Stream tracks = {{0}, 0};
    trackEntry(&tracks, VIDEO, VIDEO, "V_AV1", 0);
    beginSegment(&c, VIDEO, &tracks);
    beginCluster(&c, 0);
    frame(&c, VIDEO, 0, 1, 0);
    frame(&c, VIDEO, 40, 0, 0);
    frame(&c, VIDEO, 80, 0, 1);
    frame(&c, VIDEO, 120, 1, 1);
    oneCluster(&c, "key flags");
}

/* Of an audio track and two video tracks, the first video track's frames alone */
static void trackChoice(void) {
    Clusters c;
    Stream tracks = {{0}, 0};
    trackEntry(&tracks, 1, AUDIO, "A_OPUS", 0);
    trackEntry(&tracks, 2, VIDEO, "V_AV1", 0);
    trackEntry(&tracks, 3, VIDEO, "V_VP9", 0);
    beginSegment(&c, 2, &tracks);
    beginCluster(&c, 0);
    frame(&c, 1, 0, 1, 0);
    frame(&c, 3, 0, 1, 0);
    frame(&c, 2, 0, 1, 0);
    frame(&c, 1, 40, 1, 0);
    frame(&c, 2, 40, 0, 0);
    frame(&c, 3, 40, 0, 0);
    oneCluster(&c, "track choice: audio track 1, video tracks 2 and 3");
}

/* A block's time is signed: it can lie before its cluster's. */
static void times(void) {
    Clusters c;
    Stream tracks = {{0}, 0};
    trackEntry(&tracks, VIDEO, VIDEO, "V_AV1", 0);
    beginSegment(&c, VIDEO, &tracks);
    beginCluster(&c, 100);
    frame(&c, VIDEO, -5, 1, 0);
    const uint8_t* rel = c.s.b + c.frame[0].offset - 3;
    EXPECTF(rel[0] == 0xFF && rel[1] == 0xFB && c.frame[0].timeNs == 95000000,
            "times: the test's own writer: %02X %02X, %lld ns, want FF FB, 95000000", rel[0], rel[1],
            (long long)c.frame[0].timeNs);
    oneCluster(&c, "times: 5 ms before a cluster at 100 ms");
}

/* An element of an unsigned integer, `value` in `bytes` bytes, the highest first */
static void uintElement(Stream* s, uint32_t id, uint64_t value, size_t bytes) {
    uint8_t data[8] = {0};
    for (size_t i = 0; i < bytes; i++) {
        data[i] = (uint8_t)(value >> (8 * (bytes - 1 - i)));
    }
    element(s, id, data, bytes);
}

/* Where timed() puts its Info: nowhere, before the Cluster, after it */
enum { NO_INFO, INFO_FIRST, INFO_LAST };

/* A file of the video track alone, an Info of a TimestampScale alone (`scale` in
 * `scaleBytes` bytes, none: an empty element) and one Cluster at `ticks` with two
 * SimpleBlocks: a keyframe `rel` ticks after it, another frame 10 ticks later. */
static void timed(Stream* s, int info, uint64_t scale, size_t scaleBytes, uint64_t ticks, int rel) {
    Stream header = {{0}, 0}, tracks = {{0}, 0}, infoData = {{0}, 0}, cluster = {{0}, 0}, segment = {{0}, 0};
    size_t tickBytes = 1;
    while (tickBytes < 8 && ticks >> (8 * tickBytes) != 0) {
        tickBytes++;
    }
    element(&header, 0x4282, (const uint8_t*)"webm", 4);
    trackEntry(&tracks, VIDEO, VIDEO, "V_AV1", 0);
    uintElement(&infoData, 0x2AD7B1, scale, scaleBytes);
    uintElement(&cluster, 0xE7, ticks, tickBytes);
    for (int i = 0; i < 2; i++) {
        int at = rel + 10 * i;
        const uint8_t data[] = {0x80 | VIDEO, (uint8_t)((unsigned)at >> 8), (uint8_t)at, i == 0 ? 0x80 : 0x00,
                                0x01, 0x02, 0x03, 0x04};
        element(&cluster, 0xA3, data, sizeof(data));
    }
    element(&segment, 0x1654AE6B, tracks.b, tracks.n);
    if (info == INFO_FIRST) {
        element(&segment, 0x1549A966, infoData.b, infoData.n);
    }
    element(&segment, 0x1F43B675, cluster.b, cluster.n);
    if (info == INFO_LAST) {
        element(&segment, 0x1549A966, infoData.b, infoData.n);
    }
    s->n = 0;
    element(s, 0x1A45DFA3, header.b, header.n);
    element(s, 0x18538067, segment.b, segment.n);
}

/* timed() with its Info last, a scale of 100000 and a cluster at 100, byte by byte */
static const uint8_t infoLast[] = {
    0x1A, 0x45, 0xDF, 0xA3, 0x87, 0x42, 0x82, 0x84, 'w', 'e', 'b', 'm', /* EBML: DocType */
    0x18, 0x53, 0x80, 0x67, 0xBC,                                       /* Segment, 60 bytes */
    0x16, 0x54, 0xAE, 0x6B, 0x8F,                                       /* Tracks, 15 bytes */
    0xAE, 0x8D, 0xD7, 0x81, 0x01, 0x83, 0x81, 0x01, 0x86, 0x85, 'V', '_', 'A', 'V', '1', //
    0x1F, 0x43, 0xB6, 0x75, 0x97, 0xE7, 0x81, 0x64,             /* Cluster, 23 bytes: Timestamp 100 */
    0xA3, 0x88, 0x81, 0x00, 0x00, 0x80, 0x01, 0x02, 0x03, 0x04, /* track 1, a keyframe */
    0xA3, 0x88, 0x81, 0x00, 0x0A, 0x00, 0x01, 0x02, 0x03, 0x04, /* track 1, 10 ticks later */
    0x15, 0x49, 0xA9, 0x66, 0x87,                               /* Info, 7 bytes */
    0x2A, 0xD7, 0xB1, 0x83, 0x01, 0x86, 0xA0,                   /* TimestampScale 100000 */
};

/* timed()'s file opens with its two frames, at the times `first` and `second` in ns. */
static void opensAt(const Stream* s, int64_t first, int64_t second, const char* what) {
    char err[256];
    Webm w;
    int ok = openStream(s, what, &w, err, sizeof(err));
    EXPECTF(ok, "%s: refused: %s", what, err);
    if (ok) {
        EXPECTF(w.frames == 2, "%s: %d frames, want 2", what, w.frames);
    }
    if (ok && w.frames == 2) {
        EXPECTF(w.frame[0].timeNs == first && w.frame[1].timeNs == second,
                "%s: times %lld and %lld, want %lld and %lld", what, (long long)w.frame[0].timeNs,
                (long long)w.frame[1].timeNs, (long long)first, (long long)second);
    }
    printf("webmtest: %s: %s\n", what, ok ? "opened" : err);
    webmClose(&w);
    EXPECTF(remove(SCRATCH) == 0, "%s: cannot remove %s", what, SCRATCH);
}

/* A frame's time is its ticks (its cluster's and its own) times the file's
 * TimestampScale, wherever the Info with that is. */
static void scales(void) {
    Stream s = {{0}, 0};
    timed(&s, INFO_FIRST, 100000, 3, 100, 0);
    opensAt(&s, 10000000, 11000000, "scale: Info before the Cluster");
    timed(&s, INFO_LAST, 100000, 3, 100, 0);
    EXPECTF(s.n == sizeof(infoLast) && memcmp(s.b, infoLast, sizeof(infoLast)) == 0,
            "the test's own writer: %zu bytes, or others than the %zu written out", s.n, sizeof(infoLast));
    opensAt(&s, 10000000, 11000000, "scale: Info after the Cluster");
    /* (a scale that is not whole in the file is none: the default) */
    for (int left = 2; left >= 0; left--) {
        char what[80];
        snprintf(what, sizeof(what), "scale: Info after the Cluster, cut to %d of its scale's 3 bytes", left);
        s.n = sizeof(infoLast) - 3 + (size_t)left;
        opensAt(&s, 100000000, 110000000, what);
    }
    timed(&s, INFO_FIRST, 0, 0, 100, 0);
    opensAt(&s, 100000000, 110000000, "scale: an empty TimestampScale");
    timed(&s, INFO_FIRST, 0, 1, 100, 0);
    refused(&s, "the timestamp scale is 0", "scale: TimestampScale 0");
    timed(&s, INFO_LAST, 0, 1, 100, 0);
    refused(&s, "the timestamp scale is 0", "scale: TimestampScale 0 after the Cluster");
    timed(&s, NO_INFO, 0, 0, 0, -5);
    opensAt(&s, -5000000, 5000000, "scale: 5 ticks before a cluster at 0, no Info");
}

/* A time is at most a quarter of INT64_MAX ns from 0, on either side, and so is a
 * cluster's in ticks; another track's block has no time to refuse. */
static void timeRange(void) {
    static const char out[] = "a timestamp is out of range";
    const int64_t most = INT64_MAX / 4;
    Stream s = {{0}, 0};
    timed(&s, NO_INFO, 0, 0, (uint64_t)1 << 56, 0);
    refused(&s, out, "range: a cluster at 2^56, no Info");
    timed(&s, NO_INFO, 0, 0, INT64_MAX, 0);
    refused(&s, out, "range: a cluster at INT64_MAX, no Info");
    timed(&s, NO_INFO, 0, 0, UINT64_MAX, 0); /* (-1 were it signed) */
    refused(&s, out, "range: a cluster at UINT64_MAX, no Info");
    timed(&s, INFO_FIRST, UINT64_MAX, 8, 0, 0);
    refused(&s, out, "range: a frame at 10 ticks of a scale of UINT64_MAX");

    timed(&s, INFO_FIRST, 1, 1, (uint64_t)most, -10);
    opensAt(&s, most - 10, most, "range: a last frame at the largest time");
    timed(&s, INFO_FIRST, 1, 1, (uint64_t)most, -9);
    refused(&s, out, "range: a last frame 1 ns after the largest time");
    timed(&s, INFO_FIRST, 1, 1, (uint64_t)most + 1, -20);
    refused(&s, out, "range: a cluster after the largest time, its frames before it");
    timed(&s, INFO_FIRST, (uint64_t)most / 10, 8, 0, -10);
    opensAt(&s, -(most / 10) * 10, 0, "range: a first frame just within the smallest time");
    timed(&s, INFO_FIRST, (uint64_t)most / 10 + 1, 8, 0, -10);
    refused(&s, out, "range: a first frame before the smallest time");

    Clusters c;
    Stream tracks = {{0}, 0}, info = {{0}, 0};
    trackEntry(&tracks, VIDEO, VIDEO, "V_AV1", 0);
    trackEntry(&tracks, AUDIO, AUDIO, "A_OPUS", 0);
    uintElement(&info, 0x2AD7B1, (uint64_t)most, 8);
    beginSegment(&c, VIDEO, &tracks);
    element(&c.s, 0x1549A966, info.b, info.n);
    beginCluster(&c, 0);
    frame(&c, VIDEO, 0, 1, 0); /* (at 0 whatever the scale) */
    frame(&c, AUDIO, 40, 1, 0);
    oneCluster(&c, "range: an audio block out of range after a video frame at 0");
}

/* A file whose EBML header says `docType`, then a Segment of the Tracks (NULL:
 * without) and one Cluster, their data as given */
static void segmentFile(Stream* s, const char* docType, const Stream* tracks, const Stream* cluster) {
    Stream header = {{0}, 0}, segment = {{0}, 0};
    element(&header, 0x4282, (const uint8_t*)docType, strlen(docType));
    if (tracks != NULL) {
        element(&segment, 0x1654AE6B, tracks->b, tracks->n);
    }
    element(&segment, 0x1F43B675, cluster->b, cluster->n);
    s->n = 0;
    element(s, 0x1A45DFA3, header.b, header.n);
    element(s, 0x18538067, segment.b, segment.n);
}

/* segmentFile() of a video track and its one keyframe, byte by byte */
static const uint8_t plain[] = {
    0x1A, 0x45, 0xDF, 0xA3, 0x87, 0x42, 0x82, 0x84, 'w', 'e', 'b', 'm', /* EBML: DocType */
    0x18, 0x53, 0x80, 0x67, 0xA6,                                       /* Segment, 38 bytes */
    0x16, 0x54, 0xAE, 0x6B, 0x8F,                                       /* Tracks, 15 bytes */
    0xAE, 0x8D, 0xD7, 0x81, 0x01, 0x83, 0x81, 0x01, 0x86, 0x85, 'V', '_', 'A', 'V', '1', //
    0x1F, 0x43, 0xB6, 0x75, 0x8D, 0xE7, 0x81, 0x00,             /* Cluster, 13 bytes: Timestamp 0 */
    0xA3, 0x88, 0x81, 0x00, 0x00, 0x80, 0x01, 0x02, 0x03, 0x04, /* track 1, a keyframe */
};

/* The plain file opens, whichever of the two DocTypes it has; with one thing in it
 * changed, it is refused for that. */
static void docTypesAndRefusals(void) {
    static const uint8_t zero[] = {0x00};
    static const uint8_t data[] = {0x80 | VIDEO, 0x00, 0x00, 0x80, 0x01, 0x02, 0x03, 0x04};
    Stream video = {{0}, 0}, audio = {{0}, 0}, both = {{0}, 0}, encoded = {{0}, 0};
    Stream videoBlock = {{0}, 0}, audioBlock = {{0}, 0}, unknownBlock = {{0}, 0}, unknownTime = {{0}, 0};
    Stream s = {{0}, 0};
    trackEntry(&video, VIDEO, VIDEO, "V_AV1", 0);
    trackEntry(&audio, AUDIO, AUDIO, "A_OPUS", 0);
    trackEntry(&both, VIDEO, VIDEO, "V_AV1", 0);
    trackEntry(&both, AUDIO, AUDIO, "A_OPUS", 0);
    trackEntry(&encoded, VIDEO, VIDEO, "V_AV1", 1);
    element(&videoBlock, 0xE7, zero, sizeof(zero));
    block(&videoBlock, VIDEO, 0, 0);
    element(&audioBlock, 0xE7, zero, sizeof(zero));
    block(&audioBlock, AUDIO, 0, 0);
    element(&unknownBlock, 0xE7, zero, sizeof(zero));
    putId(&unknownBlock, 0xA3);
    byte(&unknownBlock, 0xFF); /* (an unknown size of one byte) */
    put(&unknownBlock, data, sizeof(data));
    putId(&unknownTime, 0xE7);
    byte(&unknownTime, 0xFF);
    block(&unknownTime, VIDEO, 0, 0); /* (its first bytes, A3 88..., would be a time out of range) */

    segmentFile(&s, "webm", &video, &videoBlock);
    EXPECTF(s.n == sizeof(plain) && memcmp(s.b, plain, sizeof(plain)) == 0,
            "the test's own writer: %zu bytes, or others than the %zu written out", s.n, sizeof(plain));
    opens(&s, "DocType: webm");
    segmentFile(&s, "matroska", &video, &videoBlock);
    opens(&s, "DocType: matroska");
    segmentFile(&s, "webmx", &video, &videoBlock);
    refused(&s, "not a WebM or Matroska file", "DocType: webmx");

    s.n = 0;
    put(&s, plain, 12);
    refused(&s, "no Segment", "a file that ends after its EBML header");
    element(&s, 0x1F43B675, videoBlock.b, videoBlock.n);
    refused(&s, "no Segment", "a Cluster in the Segment's place");
    segmentFile(&s, "webm", &audio, &audioBlock);
    refused(&s, "no video track", "an audio track alone");
    segmentFile(&s, "webm", NULL, &videoBlock);
    refused(&s, "no video track", "no Tracks");
    segmentFile(&s, "webm", &both, &audioBlock);
    refused(&s, "the video track has no frames", "blocks of the audio track alone");
    segmentFile(&s, "webm", &encoded, &videoBlock);
    refused(&s, "the video track is compressed or encrypted (ContentEncodings)", "a video track with ContentEncodings");
    segmentFile(&s, "webm", &video, &unknownBlock);
    refused(&s, "an element of unknown size inside a cluster", "a SimpleBlock of unknown size");
    segmentFile(&s, "webm", &video, &unknownTime);
    refused(&s, "an element of unknown size inside a cluster", "a Timestamp of unknown size");
}

/* segmentFile() of a video track and a Cluster at 0 of three keyframes 10 ms apart,
 * each with the data 01 02 03 04: a Block in a BlockGroup, whose own size is known
 * or `unknown`, then two SimpleBlocks. */
static void groupFirst(Clusters* c, int unknown) {
    static const uint8_t zero[] = {0x00};
    Stream tracks = {{0}, 0}, cluster = {{0}, 0};
    memset(c, 0, sizeof(*c));
    c->track = VIDEO;
    trackEntry(&tracks, VIDEO, VIDEO, "V_AV1", 0);
    element(&cluster, 0xE7, zero, sizeof(zero));
    for (int i = 0; i < 3; i++) {
        const uint8_t data[] = {0x80 | VIDEO, 0x00, (uint8_t)(10 * i), i == 0 ? 0x00 : 0x80, 0x01, 0x02, 0x03, 0x04};
        if (i == 0) {
            putId(&cluster, 0xA0);
            byte(&cluster, unknown ? 0xFF : (uint8_t)(0x80 | (2 + sizeof(data)))); /* (the Block's ID, size, data) */
        }
        element(&cluster, i == 0 ? 0xA1 : 0xA3, data, sizeof(data));
        Written* f = &c->frame[c->frames++];
        f->form = i == 0 ? "a BlockGroup without a ReferenceBlock" : "a SimpleBlock of flags 0x80";
        f->size = 4;
        f->end = cluster.n; /* (in the Cluster's data; in the file, below) */
        f->key = 1;
        f->timeNs = (int64_t)i * 10000000;
    }
    segmentFile(&c->s, "webm", &tracks, &cluster);
    for (int i = 0; i < c->frames; i++) {
        Written* f = &c->frame[i];
        f->end += c->s.n - cluster.n; /* (the Cluster's data is the file's end) */
        f->offset = f->end - f->size;
    }
}

/* groupFirst() with the BlockGroup's size unknown, byte by byte */
static const uint8_t unknownGroup[] = {
    0x1A, 0x45, 0xDF, 0xA3, 0x87, 0x42, 0x82, 0x84, 'w', 'e', 'b', 'm', /* EBML: DocType */
    0x18, 0x53, 0x80, 0x67, 0xBC,                                       /* Segment, 60 bytes */
    0x16, 0x54, 0xAE, 0x6B, 0x8F,                                       /* Tracks, 15 bytes */
    0xAE, 0x8D, 0xD7, 0x81, 0x01, 0x83, 0x81, 0x01, 0x86, 0x85, 'V', '_', 'A', 'V', '1', //
    0x1F, 0x43, 0xB6, 0x75, 0xA3, 0xE7, 0x81, 0x00,             /* Cluster, 35 bytes: Timestamp 0 */
    0xA0, 0xFF,                                                 /* BlockGroup, unknown size */
    0xA1, 0x88, 0x81, 0x00, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04, /* its Block: track 1 */
    0xA3, 0x88, 0x81, 0x00, 0x0A, 0x80, 0x01, 0x02, 0x03, 0x04, /* track 1, a keyframe at 10 */
    0xA3, 0x88, 0x81, 0x00, 0x14, 0x80, 0x01, 0x02, 0x03, 0x04, /* track 1, a keyframe at 20 */
};

/* A BlockGroup of unknown size, or with a child of one, is refused as any other
 * element of a cluster is; one of a known size ends there, or where its cluster
 * does. */
static void groupSizes(void) {
    static const char why[] = "an element of unknown size inside a cluster";
    static const char known[] = "a BlockGroup of known size, two SimpleBlocks after it";
    static const uint8_t zero[] = {0x00}, back[] = {0xD8}; /* (a reference: 40 before) */
    static const uint8_t data[] = {0x80 | VIDEO, 0x00, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04};
    Clusters c;
    groupFirst(&c, 1);
    EXPECTF(c.s.n == sizeof(unknownGroup) && memcmp(c.s.b, unknownGroup, sizeof(unknownGroup)) == 0,
            "the test's own writer: %zu bytes, or others than the %zu written out", c.s.n, sizeof(unknownGroup));
    refused(&c.s, why, "a BlockGroup of unknown size, two SimpleBlocks after it");
    int before = failures;
    groupFirst(&c, 0);
    indexed(&c, c.s.n, c.frames, known);
    printf("webmtest: %s: %d frames, %d checks failed\n", known, c.frames, failures - before);

    Stream video = {{0}, 0}, group = {{0}, 0}, cluster = {{0}, 0}, s = {{0}, 0};
    trackEntry(&video, VIDEO, VIDEO, "V_AV1", 0);
    putId(&group, 0xA1);
    byte(&group, 0xFF);
    put(&group, data, sizeof(data));
    element(&cluster, 0xE7, zero, sizeof(zero));
    element(&cluster, 0xA0, group.b, group.n);
    segmentFile(&s, "webm", &video, &cluster);
    refused(&s, why, "a Block of unknown size in a BlockGroup");

    group.n = cluster.n = 0;
    element(&group, 0xA1, data, sizeof(data));
    putId(&group, 0xFB);
    byte(&group, 0xFF);
    put(&group, back, sizeof(back));
    element(&cluster, 0xE7, zero, sizeof(zero));
    element(&cluster, 0xA0, group.b, group.n);
    segmentFile(&s, "webm", &video, &cluster);
    refused(&s, why, "a ReferenceBlock of unknown size in a BlockGroup");

    /* (what follows the Cluster is no child of the group: its frame is a keyframe) */
    group.n = cluster.n = 0;
    element(&group, 0xA1, data, sizeof(data));
    element(&cluster, 0xE7, zero, sizeof(zero));
    putId(&cluster, 0xA0);
    byte(&cluster, (uint8_t)(0x80 | (group.n + 3)));
    put(&cluster, group.b, group.n);
    segmentFile(&s, "webm", &video, &cluster);
    element(&s, 0xFB, back, sizeof(back));
    opens(&s, "a BlockGroup 3 bytes larger than its Cluster, a ReferenceBlock of 3 bytes after that");
}

/* A path with no file: refused with a reason that begins "cannot open" (the path
 * follows), the Webm zeroed. */
static void missingFile(void) {
    static const Webm zeroed;
    static const char absent[] = "webmtest-absent.webm";
    char err[256] = "webmOpen was not called";
    Webm w;
    remove(absent); /* (an earlier file of that name; mostly there is none) */
    FILE* f = fopen(absent, "rb");
    EXPECTF(f == NULL, "refusals: a missing file: %s is there and cannot be removed", absent);
    if (f != NULL) {
        fclose(f);
        return;
    }
    memset(&w, 0xFF, sizeof(w));
    int ok = webmOpen(&w, absent, err, sizeof(err));
    EXPECTF(!ok && strncmp(err, "cannot open", 11) == 0, "refusals: a missing file: %s, want \"cannot open...\"",
            ok ? "opened" : err);
    if (!ok) {
        EXPECTF(memcmp(&w, &zeroed, sizeof(w)) == 0, "refusals: a missing file: refused, but the Webm is not zeroed");
    }
    printf("webmtest: a missing file: %s\n", ok ? "opened" : err);
    webmClose(&w);
}

/* webmRead() into one buffer, NULL at first, of frames now larger and now smaller
 * than those before: it holds the largest so far. */
static void reads(void) {
    static const int order[] = {1, 0, 4, 2, 5, 3};
    Clusters c;
    char err[256];
    Webm w;
    uint8_t* buf = NULL;
    size_t cap = 0, largest = 0;
    int before = failures;
    twoClusters(&c, 0);
    int ok = openStream(&c.s, "webmRead", &w, err, sizeof(err));
    EXPECTF(ok && w.frames == c.frames, "webmRead: %s, want the file open with %d frames",
            ok ? "opened with another number of frames" : err, c.frames);
    if (ok && w.frames == c.frames) {
        for (size_t k = 0; k < sizeof(order) / sizeof(order[0]); k++) {
            const Written* want = &c.frame[order[k]];
            largest = want->size > largest ? want->size : largest;
            size_t n = webmRead(&w, order[k], &buf, &cap);
            EXPECTF(n == want->size && memcmp(buf, c.s.b + want->offset, n) == 0,
                    "webmRead: frame %d: %zu bytes of %zu, or others than written", order[k], n, want->size);
            EXPECTF(cap == largest, "webmRead: frame %d: a buffer of %zu bytes, want %zu", order[k], cap, largest);
        }
        /* The index without its first and last frame, for now: a read just outside it
         * would find one of the two, and so give more than 0 bytes. */
        w.frame++;
        w.frames -= 2;
        size_t n = webmRead(&w, -1, &buf, &cap);
        EXPECTF(n == 0, "webmRead: frame -1: %zu bytes, want 0", n);
        n = webmRead(&w, w.frames, &buf, &cap);
        EXPECTF(n == 0, "webmRead: frame %d of %d: %zu bytes, want 0", w.frames, w.frames, n);
        w.frame--;
        w.frames += 2;
    }
    free(buf);
    webmClose(&w);
    EXPECTF(remove(SCRATCH) == 0, "webmRead: cannot remove %s", SCRATCH);
    printf("webmtest: webmRead: %d checks failed\n", failures - before);
}

int main(void) {
    static const char laced[] = "laced blocks are not supported", none[] = "the video track has no frames";
    Stream s = {{0}, 0};

    file(&s, AUDIO, 0, 0);
    EXPECTF(s.n == sizeof(lacedAudio) && memcmp(s.b, lacedAudio, sizeof(lacedAudio)) == 0,
            "the test's own writer: %zu bytes, or others than the %zu written out", s.n, sizeof(lacedAudio));
    opens(&s, "a laced audio SimpleBlock");
    file(&s, AUDIO, 0, 1);
    opens(&s, "order: a laced audio SimpleBlock, Tracks after the Cluster");
    file(&s, AUDIO, 1, 0);
    opens(&s, "a laced audio Block in a BlockGroup");
    file(&s, AUDIO, 1, 1);
    opens(&s, "order: a laced audio Block in a BlockGroup, Tracks after the Cluster");

    file(&s, VIDEO, 0, 0);
    refused(&s, laced, "a laced video SimpleBlock");
    file(&s, VIDEO, 0, 1);
    refused(&s, laced, "a laced video SimpleBlock, Tracks after the Cluster");
    file(&s, VIDEO, 1, 0);
    refused(&s, laced, "a laced video Block in a BlockGroup");
    file(&s, VIDEO, 1, 1);
    refused(&s, laced, "a laced video Block in a BlockGroup, Tracks after the Cluster");

    largeFile(&s, 0, 0, 0);
    EXPECTF(s.n == sizeof(largeBlock) && memcmp(s.b, largeBlock, sizeof(largeBlock)) == 0,
            "the test's own writer: %zu bytes, or others than the %zu written out", s.n, sizeof(largeBlock));
    refused(&s, none, "a SimpleBlock larger than the file");
    largeFile(&s, 1, 0, 0);
    opens(&s, "a SimpleBlock larger than the file after a good one");
    largeFile(&s, 0, 1, 0);
    refused(&s, none, "a Block larger than the file in a BlockGroup");
    largeFile(&s, 1, 1, 0);
    opens(&s, "a Block larger than the file in a BlockGroup, after a good SimpleBlock");
    /* (left out, so its lacing refuses nothing) */
    largeFile(&s, 1, 0, 1);
    opens(&s, "a laced SimpleBlock larger than the file after a good one");
    largeFile(&s, 1, 1, 1);
    opens(&s, "a laced Block larger than the file in a BlockGroup, after a good SimpleBlock");

    /* Damage in a whole file is still an error: the last block a byte shorter, and
     * the byte after it one that no ID starts with. */
    file(&s, AUDIO, 0, 0);
    s.b[s.n - 9] = 0x87;
    s.b[s.n - 1] = 0x00;
    refused(&s, "a cluster is cut short", "a last byte that starts no element");

    cuts(0, "two clusters");
    cuts(UNKNOWN_SEGMENT | UNKNOWN_FIRST | UNKNOWN_SECOND,
         "unknown cluster size: two clusters, their and the Segment's sizes unknown");
    /* (the second one, cut, must still end the first) */
    cuts(UNKNOWN_SEGMENT | UNKNOWN_FIRST,
         "unknown cluster size: two clusters, the first one's and the Segment's sizes unknown");

    keyFlags();
    trackChoice();
    times();
    scales();
    timeRange();
    docTypesAndRefusals();
    groupSizes();
    missingFile();
    reads();

    printf("webmtest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
