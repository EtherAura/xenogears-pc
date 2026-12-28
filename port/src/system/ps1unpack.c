/* Inspect the public stream formats in a PS1 save state (ps1unpack.h). */
#include "ps1unpack.h"

#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

#include "../../third_party/libchdr/deps/zstd-1.6.0/zstd.h"
#include "../../third_party/puff/puff.h"

enum { PREFIX = 64 * 1024, GAP = 64, MAX_STREAMS = 64, MAX_OUTPUT = 256 * 1024 * 1024 };
static const char unknown[] = "This save state is packed in a way the port does not know.";

typedef struct {
    size_t left;
    int stopped;
} Allowance;

/* A checksum must fit in full. A scan can use the last few bytes. */
static int charge(Allowance* work, size_t n) {
    if (work->stopped) return 0;
    if (n > work->left) {
        work->stopped = 1;
        return 0;
    }
    work->left -= n;
    if (!work->left) work->stopped = 1;
    return 1;
}

typedef struct {
    Allowance* headers;  /* shared by all attempts, including failed ones */
    Ps1StateBytes bytes; /* size is charged even on failure */
    size_t used;         /* input through the trailer of this stream alone */
    int badHeader;
} Decoded;

typedef struct {
    const char* name;
    int (*starts)(const uint8_t* p, size_t n);
    const char* (*decode)(const uint8_t* p, size_t n, size_t limit, Decoded* out);
} Packing;

static uint16_t rd16(const uint8_t* p) {
    return (uint16_t)(p[0] | p[1] << 8);
}

static uint32_t rd32(const uint8_t* p) {
    return rd16(p) | (uint32_t)rd16(p + 2) << 16;
}

static int gzipStart(const uint8_t* p, size_t n) {
    return n >= 2 && p[0] == 0x1F && p[1] == 0x8B;
}

static int gzipPrefix(const uint8_t* p, size_t n) {
    return gzipStart(p, n) && (n < 3 || p[2] == 8) && (n < 4 || !(p[3] & 0xE0));
}

static int zlibStart(const uint8_t* p, size_t n) {
    return n >= 2 && p[0] == 0x78 && !(p[1] & 0x20) && (256 * p[0] + p[1]) % 31 == 0;
}

static int zstdStart(const uint8_t* p, size_t n) {
    return n >= 4 && rd32(p) == 0xFD2FB528u;
}

/* Both arguments fit even a 32-bit unsigned long. Never use puff's
 * count-only mode. On input or output exhaustion puff leaves made at the
 * full allowance, which is a safe upper bound on the work already done. */
static const char* deflateBody(const uint8_t* p, size_t n, size_t limit, Decoded* out) {
    if (!n) return ps1Cut;
    /* A length and distance take at least two bits for at most 258 bytes. */
    if (n < limit / (4 * 258)) limit = n * (4 * 258);
    out->bytes.data = malloc(limit);
    if (!out->bytes.data) return ps1Unreadable;
    unsigned long made = (unsigned long)limit, used = (unsigned long)n;
    int err = puff(out->bytes.data, &made, p, &used);
    out->bytes.size = made;
    if (err) return err == 1 ? ps1TooLarge : err == 2 ? ps1Cut : ps1Unreadable;
    out->used = used;
    return NULL;
}

/* RFC 1952. Leave space for the trailer at every step. The stored-block
 * walk and the decoder each pay for their own scans and checksums. */
static const char* gzipHeader(const uint8_t* p, size_t n, size_t* start, Allowance* work) {
    if (n < 10 + 8) return ps1Cut;
    if (!gzipPrefix(p, n)) return ps1Unreadable;
    unsigned flags = p[3];
    size_t at = 10, end = n - 8;
    if (flags & 4) { /* extra */
        if (end - at < 2) return ps1Cut;
        size_t extra = rd16(p + at);
        at += 2;
        if (extra > end - at) return ps1Cut;
        at += extra;
    }
    for (unsigned flag = 8; flag <= 16; flag <<= 1) { /* name, comment */
        if (flags & flag) {
            if (work->stopped) return unknown;
            size_t span = end - at;
            if (span > work->left) span = work->left;
            const uint8_t* zero = memchr(p + at, 0, span);
            charge(work, zero ? (size_t)(zero - (p + at)) + 1 : span);
            if (!zero) return work->stopped ? unknown : ps1Cut;
            at = (size_t)(zero - p) + 1;
        }
    }
    if (flags & 2) { /* header CRC */
        if (end - at < 2) return ps1Cut;
        if (!charge(work, at)) return unknown;
        if (rd16(p + at) != (uint16_t)SDL_crc32(0, p, at)) return ps1Unreadable;
        at += 2;
    }

    *start = at;
    return NULL;
}

/* Both the stored-block walk and the packed search require a complete,
 * checked trailer before following a decoded stream to the next piece. */
static const char* deflateEnd(const uint8_t* p, size_t n, size_t start, size_t trailer, Decoded* out) {
    size_t at = start + out->used;
    if (n - at < trailer) return ps1Cut;
    out->used = at + trailer;
    if (trailer == 8) {
        if (rd32(p + at + 4) > PS1_STATE_LIMIT) return ps1TooLarge;
        if (rd32(p + at + 4) != out->bytes.size ||
            rd32(p + at) != SDL_crc32(0, out->bytes.data, out->bytes.size)) return ps1Unreadable;
        return NULL;
    }

    /* RFC 1950. Reduce both sums before the second can overflow 32 bits. */
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < out->bytes.size;) {
        size_t end = i + 4096;
        if (end > out->bytes.size) end = out->bytes.size;
        while (i < end) {
            a += out->bytes.data[i++];
            b += a;
        }
        a %= 65521;
        b %= 65521;
    }
    if (b != (unsigned)(p[at] << 8 | p[at + 1]) || a != (unsigned)(p[at + 2] << 8 | p[at + 3]))
        return ps1Unreadable;
    return NULL;
}

static const char* gzipMember(const uint8_t* p, size_t n, size_t limit, Decoded* out) {
    size_t start;
    const char* why = gzipHeader(p, n, &start, out->headers);
    if (why) {
        /* A short header is still evidence unless a field already rules it out. */
        out->badHeader = why == ps1Unreadable || !gzipPrefix(p, n);
        return why;
    }
    why = deflateBody(p + start, n - start, limit, out);
    return why ? why : deflateEnd(p, n, start, 8, out);
}

static const char* zlibStream(const uint8_t* p, size_t n, size_t limit, Decoded* out) {
    const char* why = deflateBody(p + 2, n - 2, limit, out);
    return why ? why : deflateEnd(p, n, 2, 4, out);
}

static const char* zstdError(size_t result) {
    switch (ZSTD_getErrorCode(result)) {
    case ZSTD_error_srcSize_wrong: return ps1Cut;
    case ZSTD_error_frameParameter_windowTooLarge:
    case ZSTD_error_dstSize_tooSmall: return ps1TooLarge;
    default: return ps1Unreadable;
    }
}

/* RFC 8878. Check both 64-bit claims before allocating or narrowing.
 * A size can be absent only in a non-single-segment frame with size flag 0. */
static const char* zstdFrame(const uint8_t* p, size_t n, size_t limit, Decoded* out) {
    ZSTD_FrameHeader header;
    size_t result = ZSTD_getFrameHeader(&header, p, n);
    if (ZSTD_isError(result)) return zstdError(result);
    if (result) return ps1Cut;
    if (header.windowSize > limit) return ps1TooLarge;
    if (p[4] & 0xE0) {
        if (header.frameContentSize > limit) return ps1TooLarge;
        limit = (size_t)header.frameContentSize;
    }
    result = ZSTD_findFrameCompressedSize(p, n);
    if (ZSTD_isError(result)) return zstdError(result);
    out->used = result;
    out->bytes.data = malloc(limit ? limit : 1);
    if (!out->bytes.data) return ps1Unreadable;
    result = ZSTD_decompress(out->bytes.data, limit, p, out->used);
    /* A failed one-shot decode reports no byte count. Charge its bound. */
    out->bytes.size = ZSTD_isError(result) ? limit : result;
    return ZSTD_isError(result) ? zstdError(result) : NULL;
}

static const Packing formats[] = {
    {"gzip", gzipStart, gzipMember},
    {"zlib", zlibStart, zlibStream},
    {"Zstandard", zstdStart, zstdFrame},
};

static const Packing* packingAt(const uint8_t* p, size_t n) {
    for (size_t i = 0; i < SDL_arraysize(formats); i++)
        if (formats[i].starts(p, n)) return &formats[i];
    return NULL;
}

typedef struct {
    size_t left;
    unsigned tries;
    int exhausted;
    Allowance walk, headers, verify;
    Ps1StateBytes scratch; /* reused for DEFLATE checks, never searched as another layer */
} Budget;

static Budget newBudget(void) {
    return (Budget){.left = MAX_OUTPUT, .walk.left = PS1_WALK_LIMIT, .headers.left = PS1_HEADER_LIMIT,
                    .verify.left = PS1_VERIFY_LIMIT};
}

typedef struct {
    const Packing* format;
    size_t start, end;
    Ps1StateBytes bytes;
    const char* why;
    int stray, continuation;
} Piece;

typedef struct {
    const Ps1StateBytes* file;
    Budget* budget;
    Piece pieces[MAX_STREAMS];
    unsigned count;
} Layer;

static void releaseLayer(Layer* layer) {
    for (unsigned i = 0; i < layer->count; i++) free(layer->pieces[i].bytes.data);
}

/* Keep the results, including misses, so a piece in the first 64 KB is
 * tried just once even if we later want to join it to its neighbour. */
static Piece* unpackAt(Layer* layer, const Packing* format, size_t at, size_t limit) {
    for (unsigned i = 0; i < layer->count; i++)
        if (layer->pieces[i].start == at) return &layer->pieces[i];

    Budget* budget = layer->budget;
    if (budget->tries == MAX_STREAMS || !budget->left) {
        budget->exhausted = 1;
        return NULL;
    }
    budget->tries++;
    if (limit > budget->left) limit = budget->left;
    Piece* piece = &layer->pieces[layer->count++];
    piece->start = at;
    piece->format = format;
    Decoded out = {.headers = &budget->headers};
    piece->why = format->decode(layer->file->data + at, layer->file->size - at, limit, &out);
    budget->left -= out.bytes.size;
    piece->end = at + out.used;
    piece->stray = at && (out.badHeader || (format->starts == zlibStart && !out.used));
    if (!piece->why) {
        /* Keep only the actual output while looking for later streams. */
        uint8_t* data = realloc(out.bytes.data, out.bytes.size ? out.bytes.size : 1);
        if (data) piece->bytes = (Ps1StateBytes){data, out.bytes.size};
        else piece->why = ps1Unreadable;
    }
    if (piece->why) free(out.bytes.data);
    return piece;
}

/* A state packed in pieces may have a size or padding between streams.
 * Follow the consumed input past the prefix, stopping at ordinary padding.
 * A single piece stays in the layer. Only a join needs a new allocation.
 * The search can check an interrupted run for memory and keep the reason
 * for stopping. Whole-file unpacking (stopped == NULL) needs every piece. */
static const char* join(Layer* layer, Piece* first, Ps1StateBytes* joined, unsigned* count,
                        const char** stopped) {
    Piece* pieces[MAX_STREAMS] = {first};
    const Ps1StateBytes* file = layer->file;
    const Packing* format = first->format;
    size_t total = first->bytes.size;
    *count = 1;
    size_t end = first->end;
    const char* blocked = NULL;
    for (size_t at = end; at < file->size && at - end <= GAP; at++) {
        if (!format->starts(file->data + at, file->size - at)) continue;
        if (total == PS1_STATE_LIMIT) {
            blocked = ps1TooLarge;
            break;
        }
        Piece* next = unpackAt(layer, format, at, PS1_STATE_LIMIT - total);
        if (!next) {
            blocked = unknown;
            break;
        }
        if (next->why) {
            if (next->why == ps1TooLarge || next->why == unknown) blocked = next->why;
            continue;
        }
        if (next->bytes.size > PS1_STATE_LIMIT - total) {
            blocked = ps1TooLarge;
            break;
        }
        blocked = NULL;
        pieces[(*count)++] = next;
        next->continuation = 1;
        total += next->bytes.size;
        end = next->end;
        at = end - 1;
    }
    if (*count == 1 || (blocked && !stopped)) return blocked;
    if (stopped) *stopped = blocked;
    joined->data = malloc(total ? total : 1);
    if (!joined->data) return ps1Unreadable;
    for (unsigned i = 0; i < *count; i++) {
        memcpy(joined->data + joined->size, pieces[i]->bytes.data, pieces[i]->bytes.size);
        joined->size += pieces[i]->bytes.size;
    }
    return NULL;
}

const char* ps1StateUnpack(Ps1StateBytes* file) {
    if (file->size > PS1_STATE_LIMIT) return ps1TooLarge;
    if (!file->size || (file->size == 1 && file->data[0] == 0x1F)) return ps1Cut;
    const Packing* format = packingAt(file->data, file->size);
    if (!format) return NULL;
    Budget budget = newBudget();
    Layer layer = {.file = file, .budget = &budget};
    Piece* first = unpackAt(&layer, format, 0, PS1_STATE_LIMIT);
    const char* why = first->why;
    Ps1StateBytes joined = {0};
    unsigned count;
    if (!why) why = join(&layer, first, &joined, &count, NULL);
    if (!why) {
        free(file->data);
        if (count == 1) {
            *file = first->bytes;
            first->bytes.data = NULL;
        } else *file = joined;
    }
    releaseLayer(&layer);
    return why;
}

/* A compressed block has no byte length. Decode from the first block
 * (back-references can reach earlier blocks), using the header already
 * checked by the walk. A cut stream or a wrong trailer can be a chance
 * start in plain RAM. Only a complete, checked stream rules that out. */
static int mixedPiece(const uint8_t* p, size_t n, size_t start, size_t trailer, size_t program,
                      size_t* used, Budget* budget) {
    Allowance* work = &budget->verify;
    /* On exhaustion puff leaves both counts at their supplied bounds.
     * Grow both together, retrying only if we stopped it before EOF or
     * it filled the output. Empty blocks can consume input alone. */
    for (size_t size = 4 * 1024 * 1024; size <= PS1_STATE_LIMIT; size *= 4) {
        if (!charge(work, 4096) || work->stopped) return 1;
        size_t limit = size < work->left ? size : work->left;
        if (budget->scratch.size < limit) {
            uint8_t* data = realloc(budget->scratch.data, limit);
            if (!data) return 1;
            budget->scratch = (Ps1StateBytes){data, limit};
        }
        unsigned long read = (unsigned long)(n - start < limit ? n - start : limit);
        unsigned long made = (unsigned long)limit;
        int err = puff(budget->scratch.data, &made, p + start, &read);
        charge(work, read > made ? read : made);
        if (work->stopped) return 1;
        if (err == 1 || (err == 2 && read < n - start)) continue;
        if (err) return 0;
        Decoded out = {.bytes = {budget->scratch.data, made}, .used = read};
        if (deflateEnd(p, n, start, trailer, &out)) return 0;
        *used = out.used;
        return start + read > program;
    }
    return 1; /* Over the state limit, so we cannot rule out packing. */
}

/* Walk block lengths where possible. If this piece ends before the
 * program, give the caller the position past its trailer. */
static int storedPiece(const uint8_t* p, size_t n, size_t program, size_t* used, Budget* budget, int inRam) {
    Allowance* walk = &budget->walk;
    if (zstdStart(p, n)) {
        ZSTD_FrameHeader header;
        if (ZSTD_getFrameHeader(&header, p, n) != 0) return 0;
        size_t at = header.headerSize;
        while (at <= program && at + 3 <= n && charge(walk, 1)) {
            unsigned block = rd16(p + at) | (unsigned)p[at + 2] << 16;
            unsigned type = (block >> 1) & 3;
            unsigned len = block >> 3;
            if (type == 3 || len > header.blockSizeMax) break;
            at += 3 + (type == 1 ? 1 : len);
            if (at > program && type == 0 && len) return 1; /* raw */
            if (block & 1) {
                *used = at + (header.checksumFlag ? 4 : 0);
                break;
            }
        }
        return 0;
    }
    size_t at = 2, trailer = 4;
    if (gzipStart(p, n)) {
        if (gzipHeader(p, n, &at, walk)) return 0;
        trailer = 8;
    } else {
        /* Even a bad FCHECK or a dictionary we cannot use may leave
         * the program visible after the header. */
        if (n < 2 || p[0] != 0x78) return 0;
        if (p[1] & 0x20) at += 4;
    }
    size_t start = at;
    while (at <= program && at + 5 <= n && charge(walk, 1)) {
        if (p[at] & 6) {
            if ((p[at] & 6) == 6 || (trailer == 4 && !zlibStart(p, n))) return 0;
            return mixedPiece(p, n, start, trailer, program, used, budget);
        }
        unsigned len = rd16(p + at + 1);
        if (len + rd16(p + at + 3) != 65535) break;
        int last = p[at] & 1;
        at += 5 + len;
        /* Inside apparent RAM even a plausible stored length can be
         * incidental. Require the same proof as for a compressed block. */
        if (at > program && len) return !inRam || mixedPiece(p, n, start, trailer, program, used, budget);
        if (last) {
            *used = at + trailer;
            break;
        }
    }
    return 0;
}

/* A stored block must reach the visible program to disqualify plain RAM.
 * The program may be in a later piece beyond the header search window.
 * Follow only the same signature within a gap of a complete piece.
 * If we cannot finish checking, plain memory is unsafe too. */
static int insideStoredData(const Ps1StateBytes* file, size_t offset, uint32_t loadAddress, Budget* budget) {
    Allowance* walk = &budget->walk;
    size_t program = offset + (loadAddress & (PS1_RAM_SIZE - 1));
    for (size_t i = 0; i < program && i < PREFIX; i++) {
        /* Compression before a stored block can move the apparent RAM
         * start before the wrapper. In that part of the prefix, check
         * only plausible DEFLATE headers and charge the extra scan. */
        int inRam = i >= offset;
        if (inRam) {
            if (!charge(&budget->verify, 1)) return 1;
            const uint8_t* p = file->data + i;
            size_t n = file->size - i;
            if (!zlibStart(p, n) && !gzipPrefix(p, n)) continue;
        }
        size_t through = i;
        for (size_t at = i; at <= through && at < program;) {
            if (!charge(walk, 1)) return 1;
            size_t used = 0;
            if (file->data[at] == file->data[i] &&
                storedPiece(file->data + at, file->size - at, program - at, &used, budget, inRam)) return 1;
            if (walk->stopped) return 1;
            if (used) {
                at += used;
                through = at + GAP;
            } else at++;
        }
    }
    return 0;
}

typedef struct {
    Budget budget;
    const uint8_t* program;
    size_t programSize;
    uint32_t loadAddress;
    Ps1StateFacts* out;
    Ps1Packing path[2];
    const char* reason;  /* disc, program or memory evidence */
    const char* damaged; /* a recognizable stream if nothing fits */
    int fullSize;
} Search;

/* Return true once the memory has been identified, even if its game
 * fields are invalid. Never pick a later copy to hide that refusal. */
static int probe(Search* search, const Ps1StateBytes* bytes) {
    Ps1Memory memory = ps1StateFindMemory(bytes->data, bytes->size, search->program,
                                          search->programSize, search->loadAddress);
    if (memory.ram) {
        size_t offset = (size_t)(memory.ram - bytes->data);
        if (insideStoredData(bytes, offset, search->loadAddress, &search->budget)) return 0;
        search->reason = ps1StateFacts(memory.ram, PS1_RAM_SIZE, search->out);
        if (!search->reason) {
            memcpy(search->out->packing, search->path, sizeof search->path);
            search->out->memoryOffset = offset;
        }
        return 1;
    }
    if (memory.why == ps1NoGame) {
        if (bytes->size >= PS1_RAM_SIZE) search->fullSize = 1;
        return 0;
    }
    if (memory.why == ps1Cut) {
        if (!search->reason) search->reason = ps1Cut;
        return 0;
    }
    search->reason = memory.why;
    /* A serial of the other release is evidence, but keep looking for
     * the program of this release. */
    return memory.why == ps1BadProgram || memory.why == ps1Unreadable || memory.why == ps1TooLarge;
}

static int streams(Search* search, const Ps1StateBytes* file, unsigned depth) {
    Layer layer = {.file = file, .budget = &search->budget};
    Ps1Packing* how = &search->path[depth];
    int done = 0;
    /* First try individual streams in file order. A stream inside a
     * decoded payload belongs to the next layer, even for stored blocks. */
    for (size_t at = 0; at < file->size && at < PREFIX;) {
        const Packing* format = packingAt(file->data + at, file->size - at);
        if (!format) {
            at++;
            continue;
        }
        Piece* piece = unpackAt(&layer, format, at, PS1_STATE_LIMIT);
        if (!piece) break;
        if (piece->why) {
            if (!search->damaged && !piece->stray) search->damaged = piece->why;
            at++;
            continue;
        }
        *how = (Ps1Packing){format->name, at, 1};
        if ((done = probe(search, &piece->bytes))) goto finish;
        at = piece->end;
    }

    unsigned starts = layer.count;
    for (unsigned i = 0; i < starts; i++) {
        Piece* first = &layer.pieces[i];
        if (first->why || first->continuation) continue;
        Ps1StateBytes joined = {0};
        unsigned count;
        const char* stopped = NULL;
        const char* why = join(&layer, first, &joined, &count, &stopped);
        if (why) {
            search->damaged = why;
            continue;
        }
        if (count == 1) continue;
        const char* reason = search->reason;
        *how = (Ps1Packing){first->format->name, first->start, count};
        done = probe(search, &joined);
        if (!done && !depth) done = streams(search, &joined, 1);
        free(joined.data);
        if (done) goto finish;
        if (stopped) {
            /* A partial run can look cut short. Keep the original refusal
             * unless the extra probe identified the memory. */
            search->reason = reason;
            search->damaged = stopped;
        }
    }

    if (!depth) {
        for (unsigned i = 0; i < starts; i++) {
            Piece* piece = &layer.pieces[i];
            if (piece->why) continue;
            *how = (Ps1Packing){piece->format->name, piece->start, 1};
            if ((done = streams(search, &piece->bytes, 1))) break;
        }
    }
finish:
    *how = (Ps1Packing){0};
    releaseLayer(&layer);
    return done;
}

const char* ps1StateSearchCounted(const Ps1StateBytes* file, const uint8_t* program, size_t programSize,
                                  uint32_t loadAddress, Ps1StateFacts* out, size_t* walked, size_t* headers,
                                  size_t* verified) {
    *walked = *headers = *verified = 0;
    if (!file->size) return ps1Cut;
    Search search = {.budget = newBudget(), .program = program, .programSize = programSize,
                     .loadAddress = loadAddress, .out = out, .path[0].kind = "plain"};
    int done = probe(&search, file) || streams(&search, file, 0);
    free(search.budget.scratch.data);
    *walked = PS1_WALK_LIMIT - search.budget.walk.left;
    *headers = PS1_HEADER_LIMIT - search.budget.headers.left;
    *verified = PS1_VERIFY_LIMIT - search.budget.verify.left;
    /* Only a short image or the other release's serial can leave a
     * reason while the search continues. The serial is conclusive. */
    if (done || (search.reason && search.reason != ps1Cut)) return search.reason;
    if (search.budget.walk.stopped || search.budget.headers.stopped || search.budget.verify.stopped) return unknown;
    if (search.reason) return search.reason;
    if (search.budget.exhausted) return unknown;
    if (search.damaged) return search.damaged;
    return search.fullSize ? ps1NoGame : unknown;
}

const char* ps1StateSearch(const Ps1StateBytes* file, const uint8_t* program, size_t programSize,
                           uint32_t loadAddress, Ps1StateFacts* out) {
    size_t walked, headers, verified;
    return ps1StateSearchCounted(file, program, programSize, loadAddress, out, &walked, &headers, &verified);
}
