/* Save state files (system/statefile.c), disc-free: a header with every field
 * set (the engine id among them: savestate.c's usable() refuses a state from
 * the other engine by it), a thumbnail and a body written and read back; the
 * engine as the file holds it at H_ENGINE (byte 220); a file with another
 * magic and one of another format refused. A portable slot's trailer
 * (StatePortable): written after the body with its flag, read back, unseen by
 * the plain reader, refused when damaged or cut; its strings table sorted and
 * served by address; a schema filed in the "XGSCHEMA" form and read back. A
 * slot saved between safe points (STATE_FLAG_EXACT): the portable state and
 * the moment of the save both read back, the file still an ordinary portable
 * slot to a reader that skips the header's thumbnail size, a damaged section
 * costing the moment and the picture only. This installation's MAC (xg-89ft.5):
 * a state it writes carries it and reads back trusted; a changed byte, a
 * damaged tag, a state without one or another installation's (a key of its
 * own) is not trusted; the key file is the user's alone, one cut short is
 * replaced, and processes making the first key at once all keep the one that
 * wins; a filed schema's MAC beside it, trusted until it changes. A key file,
 * a slots' folder or a name in it too long for its buffer is refused, and no
 * file or folder at the cut name is made or changed. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>
#ifndef _WIN32
#include <sys/stat.h>
#include <sys/resource.h>
#include <signal.h>
#include <unistd.h>
#endif

#include "system/statecodec.h"
#include "system/statefile.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

enum { THUMB_W = 16, THUMB_H = 12, BODY_SIZE = 70000 };
enum { H_LABEL = 84, H_THUMBW = 192, H_THUMBH = 196, H_BODY = 200 }; /* statefile.c header offsets */

static void put(const char* path, const void* data, size_t n) {
    SDL_IOStream* io = SDL_IOFromFile(path, "wb");
    CHECK(io != NULL && SDL_WriteIO(io, data, n) == n);
    if (io != NULL) SDL_CloseIO(io);
}

static void put64(uint8_t* out, uint64_t value) {
    for (int i = 0; i < 8; i++) out[i] = (uint8_t)(value >> (i * 8));
}

static size_t appendChunk(uint8_t* out, const char* tag, const void* bytes, size_t size) {
    size_t tagSize = strlen(tag);
    out[0] = (uint8_t)tagSize;
    memcpy(out + 1, tag, tagSize);
    for (int i = 0; i < 4; i++) out[1 + tagSize + i] = (uint8_t)(size >> (i * 8));
    memcpy(out + 1 + tagSize + 4, bytes, size);
    return 1 + tagSize + 4 + size;
}

static void previewOverwriteCheck(const char* base, const StateHeader* h, const uint8_t* thumb) {
    char path[1100], why[256];
    snprintf(path, sizeof path, "%s-overwrite.xgs", base);

    uint8_t original[64], replacement[64];
    size_t originalSize = appendChunk(original, "test.slot", "original slot body", sizeof "original slot body" - 1);
    size_t replacementSize = appendChunk(replacement, "test.slot", "new", sizeof "new" - 1);
    CHECK(replacementSize < originalSize);

    StateHeader header = *h, previewHeader, bodyHeader;
    snprintf(header.label, sizeof header.label, "Before overwrite");
    header.bodySize = originalSize;
    header.bodyHash = stateHash(original, originalSize, 0);
    int written = stateFileWrite(path, &header, thumb, original, why, sizeof why);
    CHECK(written);
    if (!written) return;

    uint8_t* preview = NULL;
    uint8_t* loaded = NULL;
    CHECK(stateFileReadHeader(path, &previewHeader, &preview) &&
          strcmp(previewHeader.label, header.label) == 0 &&
          previewHeader.thumbW == THUMB_W && previewHeader.thumbH == THUMB_H &&
          previewHeader.bodySize == originalSize && previewHeader.bodyHash == header.bodyHash &&
          preview != NULL && memcmp(preview, thumb, THUMB_W * THUMB_H * 3) == 0);
    CHECK(stateFileRead(path, &bodyHeader, &loaded, why, sizeof why) &&
          strcmp(bodyHeader.label, header.label) == 0 &&
          bodyHeader.thumbW == THUMB_W && bodyHeader.thumbH == THUMB_H &&
          bodyHeader.bodySize == originalSize && bodyHeader.bodyHash == header.bodyHash &&
          loaded != NULL && memcmp(loaded, original, originalSize) == 0);
    free(preview);
    free(loaded);

    /* Keep the input dimensions from the previewed save. */
    snprintf(header.label, sizeof header.label, "After overwrite");
    header.bodySize = replacementSize;
    header.bodyHash = stateHash(replacement, replacementSize, 0);
    written = stateFileWrite(path, &header, NULL, replacement, why, sizeof why);
    CHECK(written);
    if (written) {
        uint8_t sentinel;
        preview = &sentinel;
        loaded = NULL;
        CHECK(stateFileReadHeader(path, &previewHeader, &preview) &&
              strcmp(previewHeader.label, header.label) == 0 &&
              previewHeader.thumbW == 0 && previewHeader.thumbH == 0 &&
              previewHeader.bodySize == replacementSize && previewHeader.bodyHash == header.bodyHash &&
              preview == NULL);
        CHECK(stateFileRead(path, &bodyHeader, &loaded, why, sizeof why) &&
              strcmp(bodyHeader.label, header.label) == 0 &&
              bodyHeader.thumbW == 0 && bodyHeader.thumbH == 0 &&
              bodyHeader.bodySize == replacementSize && bodyHeader.bodyHash == header.bodyHash &&
              loaded != NULL && memcmp(loaded, replacement, replacementSize) == 0);
        if (preview != &sentinel) free(preview);
        free(loaded);
    }
    CHECK(SDL_RemovePath(path));
}

/* A held image is the file as it was read (one read): a save writing slot B over the path
 * leaves the held image's header and body slot A's, and a fresh read gives slot B. */
static void heldImageCheck(const char* base, const StateHeader* h, const uint8_t* thumb) {
    char path[1100], why[256];
    snprintf(path, sizeof path, "%s-held-image.xgs", base);

    uint8_t slotA[64], slotB[64];
    size_t sizeA =
        appendChunk(slotA, "test.slot", "slot A body, the longer one", sizeof "slot A body, the longer one" - 1);
    size_t sizeB = appendChunk(slotB, "test.slot", "B", sizeof "B" - 1);
    CHECK(sizeB < sizeA);

    StateHeader a = *h;
    snprintf(a.label, sizeof a.label, "Held slot A");
    a.vblank = h->vblank + 1000;
    a.bodySize = sizeA;
    a.bodyHash = stateHash(slotA, sizeA, 0);
    int written = stateFileWrite(path, &a, thumb, slotA, why, sizeof why);
    CHECK(written);
    if (!written) return;

    StateFileImage held;
    int read = stateFileImageRead(path, &held, why, sizeof why);
    CHECK(read);
    if (!read) {
        CHECK(SDL_RemovePath(path));
        return;
    }

    StateHeader b = *h;
    snprintf(b.label, sizeof b.label, "Replacing slot B");
    b.vblank = h->vblank + 2000;
    b.bodySize = sizeB;
    b.bodyHash = stateHash(slotB, sizeB, 0);
    CHECK(stateFileWrite(path, &b, thumb, slotB, why, sizeof why));

    /* The held image still slot A's. */
    CHECK(strcmp(held.header.label, a.label) == 0);
    CHECK(held.header.vblank == a.vblank);
    CHECK(held.header.bodySize == a.bodySize && held.header.bodyHash == a.bodyHash);
    StateHeader r;
    uint8_t* back = NULL;
    int body = stateFileImageBody(&held, 0, &r, &back, why, sizeof why);
    CHECK(body && back != NULL);
    if (body && back != NULL) {
        CHECK(strcmp(r.label, a.label) == 0 && r.vblank == a.vblank);
        CHECK(r.bodySize == sizeA && r.bodyHash == a.bodyHash);
        CHECK(r.bodySize == sizeA && memcmp(back, slotA, sizeA) == 0);
    }
    free(back);
    stateFileImageFree(&held);

    /* A fresh read of the path: slot B. */
    StateFileImage fresh;
    read = stateFileImageRead(path, &fresh, why, sizeof why);
    CHECK(read);
    if (read) {
        CHECK(strcmp(fresh.header.label, b.label) == 0 && fresh.header.vblank == b.vblank);
        CHECK(fresh.header.bodySize == b.bodySize && fresh.header.bodyHash == b.bodyHash);
        back = NULL;
        body = stateFileImageBody(&fresh, 0, &r, &back, why, sizeof why);
        CHECK(body && back != NULL);
        if (body && back != NULL) {
            CHECK(strcmp(r.label, b.label) == 0 && r.vblank == b.vblank);
            CHECK(r.bodySize == sizeB && r.bodyHash == b.bodyHash);
            CHECK(r.bodySize == sizeB && memcmp(back, slotB, sizeB) == 0);
        }
        free(back);
        stateFileImageFree(&fresh);
    }
    CHECK(SDL_RemovePath(path));
}

static void heldPortableImageCheck(const char* base, const StateHeader* h, const uint8_t* thumb,
                                   const uint8_t* body) {
    char path[1100], why[256];
    snprintf(path, sizeof path, "%s-held-portable.xgs", base);

    const uint64_t address = 0x1000;
    static const uint8_t textA[] = "slot A", textB[] = "slot B";
    StatePortable a = {.schemaHash = 0x1234, .safePoint = 1};
    StatePortable b = {.schemaHash = 0x5678, .safePoint = 2};
    CHECK(statePortableString(&a, address, textA, sizeof textA - 1));
    CHECK(statePortableString(&b, address, textB, sizeof textB - 1));

    int written = stateFileWritePortable(path, h, thumb, body, &a, why, sizeof why);
    CHECK(written);
    if (written) {
        StateFileImage held;
        int read = stateFileImageRead(path, &held, why, sizeof why);
        CHECK(read);
        if (read) {
            CHECK(stateFileWritePortable(path, h, thumb, body, &b, why, sizeof why));

            StatePortable back = {0};
            const uint8_t* text;
            size_t len;
            read = stateFileImagePortable(&held, &back, why, sizeof why);
            CHECK(read);
            if (read) {
                CHECK(back.schemaHash == a.schemaHash);
                CHECK(back.safePoint == a.safePoint);
                CHECK(statePortableStringAt(&back, address, &text, &len) && len == sizeof textA - 1 &&
                      memcmp(text, textA, len) == 0);
            }
            statePortableFree(&back);

            read = stateFileReadPortable(path, &back, why, sizeof why);
            CHECK(read);
            if (read) {
                CHECK(back.schemaHash == b.schemaHash);
                CHECK(back.safePoint == b.safePoint);
                CHECK(statePortableStringAt(&back, address, &text, &len) && len == sizeof textB - 1 &&
                      memcmp(text, textB, len) == 0);
            }
            statePortableFree(&back);
            stateFileImageFree(&held);
        }
        CHECK(SDL_RemovePath(path));
    }
    statePortableFree(&a);
    statePortableFree(&b);
}

#ifndef _WIN32
/* At 1096 bytes a 1100-byte buffer cuts ".tmp" to ".tm", taking a different file. */
static void longPathCheck(const char* base, const StateHeader* h, const uint8_t* body) {
    enum { PATH_LEN = 1096 };
    char path[PATH_LEN + 1], neighbor[PATH_LEN + sizeof ".tm"], tmp[PATH_LEN + sizeof ".tmp"];
    int made = mkdir(base, 0700);
    CHECK(made == 0);
    if (made != 0) return;

    size_t at = snprintf(path, sizeof path, "%s/", base);
    const char* name = at % 2 ? "slot1.xgs" : "slot.xgs"; /* pad the rest in pairs */
    size_t nameAt = PATH_LEN - strlen(name);
    while (at < nameAt) {
        path[at++] = '.';
        path[at++] = '/';
    }
    snprintf(path + at, sizeof path - at, "%s", name);
    CHECK(strlen(path) == PATH_LEN);
    snprintf(neighbor, sizeof neighbor, "%s.tm", path);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    static const uint8_t sentinel[] = {0x5A, 0, 0xA5};
    put(neighbor, sentinel, sizeof sentinel);

    char why[256];
    CHECK(stateFileWrite(path, h, NULL, body, why, sizeof why));
    StateHeader saved = {0};
    uint8_t* loaded = NULL;
    CHECK(stateFileRead(path, &saved, &loaded, why, sizeof why) && loaded != NULL &&
          saved.bodySize == BODY_SIZE && memcmp(loaded, body, BODY_SIZE) == 0);
    free(loaded);

    /* Two more ./ components reach the first length that cannot fit the suffix.
     * A truncated write would again take the same neighbor. */
    char longer[PATH_LEN + sizeof "././"];
    snprintf(longer, sizeof longer, "%.*s././%s", (int)at, path, name);
    why[0] = '\0';
    CHECK(!stateFileWrite(longer, h, NULL, body, why, sizeof why) && why[0] != '\0');

    size_t size = 0;
    uint8_t* bytes = SDL_LoadFile(neighbor, &size);
    CHECK(bytes != NULL && size == sizeof sentinel && memcmp(bytes, sentinel, sizeof sentinel) == 0);
    SDL_free(bytes);
    CHECK(!SDL_GetPathInfo(tmp, NULL));

    /* A 250-byte name had room for .tmp, but not a process ID and
     * timestamp too. Use a short sibling in the same folder. */
    char leaf[251], longName[1400];
    memset(leaf, 'x', 250);
    leaf[250] = 0;
    snprintf(longName, sizeof longName, "%s/%s", base, leaf);
    CHECK(stateFileWrite(longName, h, NULL, body, why, sizeof why));
    CHECK(SDL_RemovePath(longName));
    SDL_RemovePath(tmp);
    SDL_RemovePath(neighbor);
    CHECK(SDL_RemovePath(path));
    CHECK(SDL_RemovePath(base));
}

/* A save that cannot be written leaves the slot's previous save as it was: stateFileWriteExact
 * renames over the slot only after a full write. Force the actual flush to fail. */
static void keptSlotCheck(const char* base, const StateHeader* h, const uint8_t* thumb) {
    char path[1100], why[256];
    snprintf(path, sizeof path, "%s-kept.xgs", base);
    SDL_RemovePath(path); /* an earlier run's, if any */

    uint8_t slotA[64], slotB[64];
    size_t sizeA = appendChunk(slotA, "test.slot", "kept slot A body", sizeof "kept slot A body" - 1);
    size_t sizeB = appendChunk(slotB, "test.slot", "slot B, never kept: a longer body",
                               sizeof "slot B, never kept: a longer body" - 1);
    CHECK(sizeB != sizeA);

    StateHeader a = *h;
    snprintf(a.label, sizeof a.label, "Kept slot A");
    a.bodySize = sizeA;
    a.bodyHash = stateHash(slotA, sizeA, 0);
    int written = stateFileWrite(path, &a, thumb, slotA, why, sizeof why);
    CHECK(written);
    if (!written) return;

    struct rlimit saved;
    if (getrlimit(RLIMIT_FSIZE, &saved) != 0) {
        CHECK(0 && "read file size limit");
        return;
    }
    struct rlimit limit = saved;
    limit.rlim_cur = 16;
    void (*previous)(int) = signal(SIGXFSZ, SIG_IGN);
    CHECK(setrlimit(RLIMIT_FSIZE, &limit) == 0);
    StateHeader b = *h;
    snprintf(b.label, sizeof b.label, "Lost slot B");
    b.bodySize = sizeB;
    b.bodyHash = stateHash(slotB, sizeB, 0);
    why[0] = '\0';
    CHECK(stateFileWrite(path, &b, thumb, slotB, why, sizeof why) == 0);
    CHECK(setrlimit(RLIMIT_FSIZE, &saved) == 0);
    signal(SIGXFSZ, previous);
    CHECK(strncmp(why, "cannot write ", 13) == 0);

    /* Slot A, as it was written. */
    StateHeader r = { 0 };
    uint8_t* loaded = NULL;
    CHECK(stateFileRead(path, &r, &loaded, why, sizeof why) == 1);
    CHECK(strcmp(r.label, a.label) == 0);
    CHECK(r.bodySize == sizeA && r.bodyHash == a.bodyHash);
    CHECK(loaded != NULL && r.bodySize == sizeA && memcmp(loaded, slotA, sizeA) == 0);
    free(loaded);
    StateFileImage image;
    int read = stateFileImageRead(path, &image, why, sizeof why);
    CHECK(read);
    if (read) {
        CHECK(image.trusted == 1);
        stateFileImageFree(&image);
    }

    CHECK(SDL_RemovePath(path));
}
#endif

static void wideSnapshotChecks(const char* path, const StateHeader* h, const StatePortable* portable) {
    uint8_t exact[128], body[256], expected[256];
    size_t payload = appendChunk(exact, "wide.wd.head", "full", 4);
    payload += appendChunk(exact + payload, "wide.wide.target", "pixels", 6);
    size_t before = appendChunk(body, "other.before", "a", 1);
    size_t size = before + appendChunk(body + before, "wide.wd.head", "fallback", 8);
    size += appendChunk(body + size, "wide.full", exact, payload);
    size_t after = appendChunk(body + size, "other.after", "b", 1);
    memcpy(expected, body, before);
    memcpy(expected + before, exact, payload);
    memcpy(expected + before + payload, body + size, after);

    StateHeader header = *h, read;
    header.flags |= STATE_FLAG_WIDE_FULL;
    header.bodySize = size + after;
    header.bodyHash = stateHash(body, (size_t)header.bodySize, 0);
    char why[256];
    uint8_t* loaded = NULL;
    CHECK(stateFileWritePortable(path, &header, NULL, body, portable, why, sizeof why));
    CHECK(stateFileRead(path, &read, &loaded, why, sizeof why));
    CHECK(loaded && read.bodySize == before + payload + after && !memcmp(loaded, expected, (size_t)read.bodySize));
    free(loaded);

    StateFileImage image;
    int imageRead = stateFileImageRead(path, &image, why, sizeof why);
    CHECK(imageRead);
    if (imageRead) {
        StateHeader stored = { 0 }, decoded = { 0 };
        uint8_t* storedBody = NULL;
        uint8_t* decodedBody = NULL;
        size_t decodedSize = before + payload + after;

        CHECK(stateFileImageStored(&image, &stored, &storedBody, why, sizeof why));
        CHECK(stored.bodySize == header.bodySize);
        CHECK(stored.bodyHash == header.bodyHash);
        CHECK(storedBody != NULL && stored.bodySize == header.bodySize &&
              memcmp(storedBody, body, (size_t)header.bodySize) == 0);

        CHECK(stateFileImageBody(&image, 0, &decoded, &decodedBody, why, sizeof why));
        CHECK(decoded.bodySize == decodedSize && decoded.bodySize != stored.bodySize);
        CHECK(decoded.bodyHash == stateHash(expected, decodedSize, 0) && decoded.bodyHash != stored.bodyHash);
        CHECK(decodedBody != NULL && decoded.bodySize == decodedSize && memcmp(decodedBody, expected, decodedSize) == 0);

        free(storedBody);
        free(decodedBody);
        stateFileImageFree(&image);
    }

    /* End inside the full chunk, but with an intact file checksum and trailer. */
    header.bodySize = size - 1;
    header.bodyHash = stateHash(body, (size_t)header.bodySize, 0);
    CHECK(stateFileWritePortable(path, &header, NULL, body, portable, why, sizeof why));
    CHECK(!stateFileRead(path, &read, &loaded, why, sizeof why) && strstr(why, "widescreen snapshot"));
    CHECK(loaded == NULL);
}

static uint32_t le32(const uint8_t* p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void compressedBodyCheck(const char* path, const StateHeader* h, const uint8_t* thumb) {
    uint8_t payload[1024], body[1100];
    memset(payload, 'x', sizeof payload);
    size_t bodySize = appendChunk(body, "test.before", "first", 5);
    bodySize += appendChunk(body + bodySize, "test.repeat", payload, sizeof payload);
    bodySize += appendChunk(body + bodySize, "test.after", "last", 4);

    StateHeader header = *h, read;
    header.bodySize = bodySize;
    header.bodyHash = stateHash(body, bodySize, 0);
    char why[256];
    int written = stateFileWrite(path, &header, thumb, body, why, sizeof why);
    CHECK(written);
    if (!written) return;

    enum { HEADER_SIZE = 256, THUMB_PACKED_OFFSET = 216, BLOCK_HEADER_SIZE = 8 };
    size_t fileSize = 0;
    uint8_t* file = SDL_LoadFile(path, &fileSize);
    CHECK(file != NULL && fileSize >= HEADER_SIZE);
    if (file != NULL && fileSize >= HEADER_SIZE) {
        size_t thumbPacked = le32(file + THUMB_PACKED_OFFSET);
        size_t afterHeader = fileSize - HEADER_SIZE;
        CHECK(thumbPacked <= afterHeader && afterHeader - thumbPacked >= BLOCK_HEADER_SIZE);
        if (thumbPacked <= afterHeader && afterHeader - thumbPacked >= BLOCK_HEADER_SIZE) {
            const uint8_t* block = file + HEADER_SIZE + thumbPacked;
            /* The block header holds the little-endian raw and packed lengths. */
            size_t rawSize = le32(block);
            size_t packedSize = le32(block + 4);
            CHECK(packedSize > 0 && packedSize <= afterHeader - thumbPacked - BLOCK_HEADER_SIZE);
            CHECK(rawSize == bodySize);
            CHECK(packedSize < rawSize);
        }
    }
    SDL_free(file);

    uint8_t* back = NULL;
    CHECK(stateFileRead(path, &read, &back, why, sizeof why) && back != NULL &&
          read.bodySize == bodySize && memcmp(back, body, bodySize) == 0);
    free(back);
}

static void multiblockBodyCheck(const char* path, const StateHeader* h, const uint8_t* thumb) {
    enum { CHUNK_HEADER_SIZE = 20, TAIL_SIZE = 13, BODY_LENGTH = STATE_PACK_BLOCK + TAIL_SIZE,
           PAYLOAD_LENGTH = BODY_LENGTH - CHUNK_HEADER_SIZE };
    uint8_t* payload = malloc(PAYLOAD_LENGTH);
    uint8_t* body = malloc(BODY_LENGTH);
    CHECK(payload != NULL && body != NULL);
    if (payload == NULL || body == NULL) {
        free(payload);
        free(body);
        return;
    }

    const size_t tailStart = STATE_PACK_BLOCK - CHUNK_HEADER_SIZE;
    for (size_t i = 0; i < tailStart; i++) payload[i] = (uint8_t)(i % 127);
    /* Start the second raw block with bytes distinct from the first block's payload. */
    for (size_t j = 0; j < TAIL_SIZE; j++) payload[tailStart + j] = (uint8_t)(0xE0 + j);
    size_t bodySize = appendChunk(body, "test.multiblock", payload, PAYLOAD_LENGTH);
    CHECK(bodySize == BODY_LENGTH);
    free(payload);

    StateHeader header = *h, read;
    header.bodySize = bodySize;
    header.bodyHash = stateHash(body, bodySize, 0);
    char why[256];
    int written = stateFileWrite(path, &header, thumb, body, why, sizeof why);
    CHECK(written);
    if (written) {
        uint8_t* back = NULL;
        CHECK(stateFileRead(path, &read, &back, why, sizeof why) && back != NULL &&
              read.bodySize == bodySize && memcmp(back, body, bodySize) == 0);
        free(back);
    }
    free(body);
}

static void storedBodyCheck(const char* path, const char* base, const StateHeader* h, const uint8_t* thumb) {
    uint8_t payload[128], body[144];
    for (size_t i = 0; i < sizeof payload; i++) payload[i] = (uint8_t)(128 + i);
    /* The full chunk has no repeated four-byte window, so packing cannot save space. */
    size_t bodySize = appendChunk(body, "test.stored", payload, sizeof payload);
    CHECK(bodySize == sizeof body);

    StateHeader header = *h, read;
    header.bodySize = bodySize;
    header.bodyHash = stateHash(body, bodySize, 0);
    char why[256];
    int written = stateFileWrite(path, &header, thumb, body, why, sizeof why);
    CHECK(written);
    if (!written) return;

    enum { HEADER_SIZE = 256, THUMB_PACKED_OFFSET = 216, BODY_PACKED_OFFSET = 224, BLOCK_HEADER_SIZE = 8 };
    size_t fileSize = 0;
    uint8_t* file = SDL_LoadFile(path, &fileSize);
    CHECK(file != NULL && fileSize >= HEADER_SIZE);
    if (file != NULL && fileSize >= HEADER_SIZE) {
        size_t thumbPacked = le32(file + THUMB_PACKED_OFFSET);
        size_t afterHeader = fileSize - HEADER_SIZE;
        size_t blockSize = BLOCK_HEADER_SIZE + bodySize;
        uint64_t bodyPacked = le32(file + BODY_PACKED_OFFSET) |
                              (uint64_t)le32(file + BODY_PACKED_OFFSET + 4) << 32;
        CHECK(bodyPacked == blockSize);
        int blockFits = thumbPacked <= afterHeader && blockSize <= afterHeader - thumbPacked;
        CHECK(blockFits);
        if (blockFits) {
            const uint8_t* block = file + HEADER_SIZE + thumbPacked;
            CHECK(bodySize > 0 && le32(block) == bodySize && le32(block + 4) == bodySize);
            CHECK(memcmp(block + BLOCK_HEADER_SIZE, body, bodySize) == 0);
        }
    }

    uint8_t* back = NULL;
    CHECK(stateFileRead(path, &read, &back, why, sizeof why) && back != NULL &&
          read.bodySize == bodySize && read.bodyHash == header.bodyHash && memcmp(back, body, bodySize) == 0);
    free(back);

    /* An ordinary slot with one changed body byte: header, lengths and thumbnail as written, the
     * stored block's byte 10 flipped, so only the body's hash disagrees. The load is refused as
     * damaged; the image is read but not trusted, and its body refused the same way. */
    if (file != NULL && fileSize >= HEADER_SIZE) {
        size_t thumbPacked = le32(file + THUMB_PACKED_OFFSET);
        size_t damagedAt = HEADER_SIZE + thumbPacked + BLOCK_HEADER_SIZE + 10;
        /* the byte is inside the stored body, past the block header, and the file is whole */
        CHECK(thumbPacked <= fileSize - HEADER_SIZE && 10 < bodySize &&
              damagedAt < HEADER_SIZE + thumbPacked + BLOCK_HEADER_SIZE + bodySize && damagedAt < fileSize);
        if (damagedAt < fileSize && 10 < bodySize) {
            char damagedPath[1100];
            snprintf(damagedPath, sizeof damagedPath, "%s-damaged.xgs", base);
            CHECK(file[damagedAt] == body[10]);
            file[damagedAt] ^= 0x5A;
            put(damagedPath, file, fileSize);
            file[damagedAt] ^= 0x5A;

            size_t damagedSize = 0;
            uint8_t* damaged = SDL_LoadFile(damagedPath, &damagedSize);
            CHECK(damaged != NULL && damagedSize == fileSize);
            if (damaged != NULL && damagedSize == fileSize) {
                /* the header, the block's lengths and the thumbnail unchanged; only that byte differs */
                CHECK(memcmp(damaged, file, damagedAt) == 0 && damaged[damagedAt] != file[damagedAt] &&
                      memcmp(damaged + damagedAt + 1, file + damagedAt + 1, fileSize - damagedAt - 1) == 0);
            }
            SDL_free(damaged);

            uint8_t sentinel;
            back = &sentinel;
            why[0] = 0;
            CHECK(!stateFileRead(damagedPath, &read, &back, why, sizeof why));
            CHECK(back == NULL);
            CHECK(strcmp(why, "the file is damaged") == 0);
            if (back != NULL && back != &sentinel) free(back);

            StateFileImage image;
            why[0] = 0;
            int imageRead = stateFileImageRead(damagedPath, &image, why, sizeof why);
            CHECK(imageRead == 1);
            if (imageRead) {
                CHECK(image.trusted == 0);
                StateHeader imageHeader;
                back = &sentinel;
                why[0] = 0;
                CHECK(!stateFileImageBody(&image, 0, &imageHeader, &back, why, sizeof why));
                CHECK(back == NULL);
                CHECK(strcmp(why, "the file is damaged") == 0);
                if (back != NULL && back != &sentinel) free(back);
                stateFileImageFree(&image);
            }

            StateHeader preview;
            CHECK(stateFileReadHeader(damagedPath, &preview, NULL) == 1);
            CHECK(strcmp(preview.label, header.label) == 0 && preview.bodySize == bodySize);
            CHECK(SDL_RemovePath(damagedPath));
        }
    }
    SDL_free(file);
}

static void previewDecodeFailureCheck(const char* path, const char* base, const StateHeader* h,
                                      const uint8_t* thumb) {
    uint8_t body[64];
    size_t bodySize = appendChunk(body, "test.slot", "intact slot body", sizeof "intact slot body" - 1);
    StateHeader header = *h, read;
    snprintf(header.label, sizeof header.label, "Damaged preview");
    header.bodySize = bodySize;
    header.bodyHash = stateHash(body, bodySize, 0);
    char why[256];
    int written = stateFileWrite(path, &header, thumb, body, why, sizeof why);
    CHECK(written);
    if (!written) return;

    /* The preview follows the file header. Each block begins with a little-endian
     * raw length followed by a little-endian packed length, both 32-bit. */
    enum { HEADER_SIZE = 256, LENGTH_SIZE = 4, PACKED_AT = HEADER_SIZE + LENGTH_SIZE,
           DAMAGED_AT = PACKED_AT + LENGTH_SIZE - 1 };
    size_t fileSize = 0;
    uint8_t* file = SDL_LoadFile(path, &fileSize);
    CHECK(file != NULL && fileSize > DAMAGED_AT);
    if (file != NULL && fileSize > DAMAGED_AT) {
        size_t rawSize = le32(file + HEADER_SIZE);
        CHECK(rawSize == (size_t)header.thumbW * header.thumbH * 3 && rawSize > 0 &&
              le32(file + PACKED_AT) > 0 && le32(file + PACKED_AT) <= rawSize);

        char damagedPath[1100];
        snprintf(damagedPath, sizeof damagedPath, "%s-damaged-preview.xgs", base);
        /* Make packed > raw for stateUnpack. layoutRead uses the file header's
         * total thumbnail length and section footers to find the body. */
        uint8_t originalByte = file[DAMAGED_AT];
        file[DAMAGED_AT] = 0xFF;
        put(damagedPath, file, fileSize);
        file[DAMAGED_AT] = originalByte;

        size_t damagedSize = 0;
        uint8_t* damaged = SDL_LoadFile(damagedPath, &damagedSize);
        CHECK(damaged != NULL && damagedSize == fileSize);
        if (damaged != NULL && damagedSize == fileSize) {
            CHECK(memcmp(damaged, file, DAMAGED_AT) == 0 && damaged[DAMAGED_AT] != originalByte &&
                  memcmp(damaged + DAMAGED_AT + 1, file + DAMAGED_AT + 1, fileSize - DAMAGED_AT - 1) == 0);
            CHECK(le32(damaged + PACKED_AT) > rawSize);
        }
        SDL_free(damaged);

        uint8_t sentinel;
        uint8_t* preview = &sentinel;
        CHECK(stateFileReadHeader(damagedPath, &read, &preview) == 1 &&
              strcmp(read.label, header.label) == 0 && read.thumbW == header.thumbW && read.thumbH == header.thumbH &&
              preview == NULL);
        if (preview != &sentinel) free(preview);

        uint8_t* back = NULL;
        CHECK(stateFileRead(damagedPath, &read, &back, why, sizeof why) == 1 &&
              back != NULL && read.bodySize == bodySize && memcmp(back, body, bodySize) == 0);
        free(back);
        CHECK(SDL_RemovePath(damagedPath));
    }
    SDL_free(file);
}

/* A slot saved between safe points: h, thumb, body and portable are the safe point's state, as
 * the portable slot before; the moment of the save is another body under another header. */
static void exactChecks(const char* path, const StateHeader* h, const uint8_t* thumb, const uint8_t* body,
                        const StatePortable* portable) {
    enum { MOMENT_SIZE = 50000 };
    static uint8_t moment[MOMENT_SIZE];
    for (size_t i = 0; i < sizeof moment; i++) moment[i] = (uint8_t)(i % 251 < 40 ? i * 13 : 0);
    StateHeader m = *h, r;
    m.vblank = h->vblank + 217;
    m.playTime = h->playTime + 4;
    snprintf(m.label, sizeof m.label, "the moment of the save");
    m.flags = STATE_FLAG_STEPPED | STATE_FLAG_PORTABLE | STATE_FLAG_EXACT; /* (neither is the moment's own) */
    m.bodySize = MOMENT_SIZE;
    m.bodyHash = stateHash(moment, MOMENT_SIZE, 0);
    char why[256] = "";
    CHECK(stateFileWriteExact(path, h, thumb, body, portable, &m, moment, why, sizeof why));

    /* The file's own state: the header with both flags, the picture, the body, the trailer. */
    uint8_t* thumbBack = NULL;
    uint8_t* back = NULL;
    CHECK(stateFileReadHeader(path, &r, &thumbBack));
    CHECK((r.flags & STATE_FLAG_PORTABLE) && (r.flags & STATE_FLAG_EXACT) && r.vblank == h->vblank);
    CHECK(thumbBack != NULL && memcmp(thumbBack, thumb, (size_t)h->thumbW * h->thumbH * 3) == 0);
    free(thumbBack);
    CHECK(stateFileRead(path, &r, &back, why, sizeof why));
    CHECK(back != NULL && r.bodySize == h->bodySize && memcmp(back, body, (size_t)h->bodySize) == 0);
    free(back);
    back = NULL;
    CHECK(stateFileReadStored(path, &r, &back, why, sizeof why));
    CHECK(back != NULL && r.bodySize == h->bodySize && r.bodyHash == h->bodyHash &&
          memcmp(back, body, (size_t)h->bodySize) == 0);
    free(back);
    StatePortable trailer;
    CHECK(stateFileReadPortable(path, &trailer, why, sizeof why));
    CHECK(trailer.schemaHash == portable->schemaHash && trailer.stringCount == portable->stringCount);
    statePortableFree(&trailer);

    /* The moment: its own header (no picture, neither flag) and body. */
    StateHeader e;
    CHECK(stateFileReadExactHeader(path, &e));
    CHECK(e.vblank == m.vblank && e.playTime == m.playTime && strcmp(e.label, m.label) == 0);
    CHECK(e.flags == STATE_FLAG_STEPPED && e.thumbW == 0 && e.thumbH == 0 && memcmp(e.buildId, h->buildId, 16) == 0);
    back = NULL;
    CHECK(stateFileReadExact(path, &e, &back, why, sizeof why));
    CHECK(back != NULL && e.bodySize == MOMENT_SIZE && memcmp(back, moment, MOMENT_SIZE) == 0);
    free(back);

    StateFileImage image;
    int read = stateFileImageRead(path, &image, why, sizeof why);
    CHECK(read);
    if (read) {
        CHECK(image.trusted);
        CHECK(image.hasExact);
        back = NULL;
        CHECK(stateFileImageBody(&image, 0, &r, &back, why, sizeof why) && back != NULL &&
              r.vblank == h->vblank && r.bodySize == h->bodySize && memcmp(back, body, (size_t)h->bodySize) == 0);
        free(back);
        back = NULL;
        CHECK(stateFileImageBody(&image, 1, &e, &back, why, sizeof why) && back != NULL &&
              e.vblank == m.vblank && e.bodySize == MOMENT_SIZE && memcmp(back, moment, MOMENT_SIZE) == 0);
        free(back);
        stateFileImageFree(&image);
    }

    /* A reader from before the section: the body after what the header calls the packed
     * thumbnail (byte 216), the trailer from there to the file's end. */
    size_t size = 0;
    uint8_t* file = SDL_LoadFile(path, &size);
    CHECK(file != NULL && size > 256);
    if (file != NULL && size > 256) {
        size_t tp = le32(file + 216), bp = le32(file + 224);
        static uint8_t old[BODY_SIZE];
        CHECK(256 + tp + bp < size && stateUnpack(file + 256 + tp, bp, old, BODY_SIZE));
        CHECK(memcmp(old, body, BODY_SIZE) == 0);
        CHECK(memcmp(file + 256 + tp + bp, "XGCANON", 8) == 0);
        /* the MAC's section last in thumbPacked, XGSIGN before it (when signed), the moment's before that */
        size_t macAt = 256 + tp - 56;
        CHECK(memcmp(file + macAt, "XGMAC\0\0", 8) == 0 && le32(file + 256 + tp - 8) == 56);
        size_t exactEnd = macAt;
        if ((r.flags & STATE_FLAG_SIGNED) != 0) {
            size_t signSize = le32(file + macAt - 8);
            CHECK(signSize >= 160 && signSize <= macAt - 256 && memcmp(file + macAt - signSize, "XGSIGN\0", 8) == 0);
            exactEnd = macAt - signSize;
        }
        CHECK(memcmp(file + exactEnd - le32(file + exactEnd - 8), "XGEXACT", 8) == 0);

        /* Damage the first packed block's size while keeping the exact section readable. */
        enum { EXACT_HEAD = 24, EXACT_FOOT = 8, HEADER_SIZE = 256, THUMB_PACKED_OFFSET = 216,
               BLOCK_HEADER_SIZE = 8 };
        size_t exactSize = le32(file + exactEnd - 8);
        CHECK(exactSize <= exactEnd && exactSize >= EXACT_HEAD + HEADER_SIZE + BLOCK_HEADER_SIZE + EXACT_FOOT);
        if (exactSize <= exactEnd && exactSize >= EXACT_HEAD + HEADER_SIZE + BLOCK_HEADER_SIZE + EXACT_FOOT) {
            size_t exactHeaderAt = exactEnd - exactSize + EXACT_HEAD;
            size_t exactTp = le32(file + exactHeaderAt + THUMB_PACKED_OFFSET);
            size_t afterHeader = exactSize - EXACT_HEAD - HEADER_SIZE - EXACT_FOOT;
            CHECK(exactTp <= afterHeader - BLOCK_HEADER_SIZE);
            if (exactTp <= afterHeader - BLOCK_HEADER_SIZE) {
                size_t blockAt = exactHeaderAt + HEADER_SIZE + exactTp;
                uint8_t* bad = malloc(size);
                CHECK(bad != NULL);
                if (bad != NULL) {
                    memcpy(bad, file, size);
                    memset(bad + blockAt + 4, 0xFF, 4); /* packed size larger than the raw size */
                    put(path, bad, size);
                    free(bad);

                    uint8_t sentinel;
                    read = stateFileImageRead(path, &image, why, sizeof why);
                    CHECK(read);
                    if (read) {
                        CHECK(image.hasExact);
                        back = &sentinel;
                        CHECK(!stateFileImageBody(&image, 1, &e, &back, why, sizeof why) && back == NULL);
                        if (back != &sentinel) free(back);
                        back = NULL;
                        CHECK(stateFileImageBody(&image, 0, &r, &back, why, sizeof why) && back != NULL &&
                              r.bodySize == h->bodySize && memcmp(back, body, (size_t)h->bodySize) == 0);
                        free(back);
                        stateFileImageFree(&image);
                    }

                    CHECK(stateFileReadExactHeader(path, &e));
                    back = &sentinel;
                    CHECK(!stateFileReadExact(path, &e, &back, why, sizeof why) && back == NULL);
                    if (back != &sentinel) free(back);
                    back = NULL;
                    CHECK(stateFileRead(path, &r, &back, why, sizeof why) && back != NULL &&
                          r.bodySize == h->bodySize && memcmp(back, body, (size_t)h->bodySize) == 0);
                    free(back);
                    put(path, file, size);
                }
            }
        }

        /* The section's size damaged: no moment and no picture, the safe point's state as before. */
        file[exactEnd - 8] ^= 0x40;
        put(path, file, size);
        CHECK(!stateFileReadExactHeader(path, &e));
        back = (uint8_t*)1;
        CHECK(!stateFileReadExact(path, &e, &back, why, sizeof why) && back == NULL);
        thumbBack = (uint8_t*)1;
        CHECK(stateFileReadHeader(path, &r, &thumbBack) && thumbBack == NULL);
        back = NULL;
        CHECK(stateFileRead(path, &r, &back, why, sizeof why));
        CHECK(back != NULL && memcmp(back, body, (size_t)h->bodySize) == 0);
        free(back);
        CHECK(stateFileReadPortable(path, &trailer, why, sizeof why));
        statePortableFree(&trailer);
    }
    SDL_free(file);

    /* A slot without one. */
    CHECK(stateFileWritePortable(path, h, thumb, body, portable, why, sizeof why));
    CHECK(stateFileReadHeader(path, &r, NULL) && !(r.flags & STATE_FLAG_EXACT));
    CHECK(!stateFileReadExactHeader(path, &e));
    read = stateFileImageRead(path, &image, why, sizeof why);
    CHECK(read);
    if (read) {
        CHECK(!image.hasExact);
        uint8_t sentinel;
        back = &sentinel;
        why[0] = '\0';
        CHECK(!stateFileImageBody(&image, 1, &e, &back, why, sizeof why));
        CHECK(back == NULL);
        CHECK(strcmp(why, "it has no exact moment") == 0);
        if (back != NULL && back != &sentinel) free(back);
        back = NULL;
        CHECK(stateFileImageBody(&image, 0, &r, &back, why, sizeof why) && back != NULL &&
              r.bodySize == h->bodySize && memcmp(back, body, (size_t)h->bodySize) == 0);
        free(back);
        stateFileImageFree(&image);
    }
}

static void checkRefusedFile(const char* name, const char* path) {
    StateHeader h;
    uint8_t* thumb = (uint8_t*)1;
    StateFileImage image;
    char why[256] = "";
    int header = stateFileReadHeader(path, &h, &thumb);
    int held = stateFileImageRead(path, &image, why, sizeof why);
    if (header || held) printf("FAIL %s: malformed file read (header %d, held image %d)\n", name, header, held);
    CHECK(!header && !held);
    CHECK(strcmp(why, "it is no save state of this format") == 0);
    if (thumb != (uint8_t*)1) free(thumb);
    stateFileImageFree(&image);

    /* Check the whole reader only after rejection, so a missed size limit cannot trigger body allocation. */
    if (!held) {
        uint8_t* body = (uint8_t*)1;
        why[0] = '\0';
        CHECK(!stateFileRead(path, &h, &body, why, sizeof why));
        CHECK(body == NULL);
        CHECK(strcmp(why, "it is no save state of this format") == 0);
    }
    CHECK(SDL_RemovePath(path));
}

/* Replace one field in a fresh copy of the good file. */
static void refused(const char* name, const char* path, const uint8_t* file, size_t size, size_t at,
                    const void* with, size_t width) {
    uint8_t* bad = malloc(size);
    CHECK(bad != NULL);
    if (bad == NULL) return;
    memcpy(bad, file, size);
    memcpy(bad + at, with, width);
    put(path, bad, size);
    free(bad);
    checkRefusedFile(name, path);
}

/* The MAC (xg-89ft.5): what a load trusts of a state this process's key wrote, and of others. */
static int imageTrusted(const char* path) {
    StateFileImage f;
    char why[200];
    if (!stateFileImageRead(path, &f, why, sizeof why)) return -1;
    int trusted = f.trusted;
    stateFileImageFree(&f);
    return trusted;
}

static void macChecks(const char* path, const char* base, const char* self, const StateHeader* h, const uint8_t* thumb,
                      const uint8_t* body) {
    char why[256], other[1200], key[1200];
    CHECK(stateFileWrite(path, h, thumb, body, why, sizeof why));
    CHECK(imageTrusted(path) == 1 && stateFileTrusted(path));
    StateFileImage f;
    CHECK(stateFileImageRead(path, &f, why, sizeof why));
    StateHeader back;
    uint8_t* bodyBack = NULL;
    CHECK(f.trusted && stateFileImageBody(&f, 0, &back, &bodyBack, why, sizeof why) && bodyBack != NULL &&
          memcmp(bodyBack, body, (size_t)h->bodySize) == 0 && back.vblank == h->vblank);
    free(bodyBack);
    stateFileImageFree(&f);
    size_t size = 0;
    uint8_t* file = SDL_LoadFile(path, &size);
    CHECK(file != NULL && size > 256 + 56);
    if (file != NULL && size > 256 + 56) {
        size_t tp = le32(file + 216), macAt = 256 + tp - 56;
        CHECK(memcmp(file + macAt, "XGMAC\0\0", 8) == 0);
        /* one byte changed anywhere the raw path trusts: the header (a label byte), the body, the tag */
        size_t at[3] = {84 + 2, size - 5, macAt + 16 + 7};
        for (int k = 0; k < 3; k++) {
            file[at[k]] ^= 0x10;
            put(path, file, size);
            CHECK(imageTrusted(path) == 0);
            file[at[k]] ^= 0x10;
        }
        /* without the section (a state from before the MAC, or one it was cut from): readable, not trusted */
        uint8_t* bare = malloc(size);
        if (bare != NULL) {
            memcpy(bare, file, macAt);
            memcpy(bare + macAt, file + macAt + 56, size - macAt - 56);
            uint32_t tp2 = (uint32_t)(tp - 56);
            for (int i = 0; i < 4; i++) bare[216 + i] = (uint8_t)(tp2 >> (8 * i));
            put(path, bare, size - 56);
            free(bare);
            CHECK(imageTrusted(path) == 0);
            bodyBack = NULL;
            CHECK(stateFileRead(path, &back, &bodyBack, why, sizeof why) && memcmp(bodyBack, body, (size_t)h->bodySize) == 0);
            free(bodyBack);
        }
        put(path, file, size);
        CHECK(imageTrusted(path) == 1);
    }
    SDL_free(file);
#ifndef _WIN32
    /* Another installation's state: written by this program with a key of its own. */
    snprintf(other, sizeof other, "%s-other.xgs", base);
    snprintf(key, sizeof key, "%s-other.key", base);
    char cmd[4000];
    snprintf(cmd, sizeof cmd, "XG_STATE_KEY='%s' '%s' --write '%s'", key, self, other);
    CHECK(system(cmd) == 0);
    CHECK(imageTrusted(other) == 0); /* readable, never raw here */
    SDL_PathInfo info;
    CHECK(SDL_GetPathInfo(key, &info) && info.size == 32);
    struct stat st;
    CHECK(stat(key, &st) == 0 && (st.st_mode & 077) == 0); /* the user's alone */
    /* a key file others may read is not used: another key is made in its place */
    chmod(key, 0644);
    snprintf(cmd, sizeof cmd, "XG_STATE_KEY='%s' '%s' --write '%s'", key, self, other);
    CHECK(system(cmd) == 0);
    CHECK(stat(key, &st) == 0 && (st.st_mode & 077) == 0);
    /* a key file shorter than a key (a crash while one was written in place) is replaced, and the
     * new key kept: the next run trusts what this one wrote */
    for (int n = 0; n < 2; n++) {
        static const uint8_t cut[10] = {1, 2, 3};
        put(key, cut, n == 0 ? 0 : sizeof cut);
        chmod(key, 0600);
        snprintf(cmd, sizeof cmd, "XG_STATE_KEY='%s' '%s' --write '%s'", key, self, other);
        CHECK(system(cmd) == 0);
        CHECK(SDL_GetPathInfo(key, &info) && info.size == 32);
        snprintf(cmd, sizeof cmd, "XG_STATE_KEY='%s' '%s' --trusted '%s'", key, self, other);
        CHECK(system(cmd) == 0);
    }
    SDL_RemovePath(other);
    SDL_RemovePath(key);
    /* the first key, made by several processes at once (xg-89ft.86): one makes it, every other one
     * takes that one, so each one's state is trusted by the key file left */
    enum { RACERS = 8 };
    snprintf(cmd, sizeof cmd,
             "p=; for i in 0 1 2 3 4 5 6 7; do XG_STATE_KEY='%s' '%s' --write '%s'-$i & p=\"$p $!\"; done; s=0; "
             "for q in $p; do wait $q || s=1; done; exit $s",
             key, self, other);
    CHECK(system(cmd) == 0);
    CHECK(SDL_GetPathInfo(key, &info) && info.size == 32);
    for (int i = 0; i < RACERS; i++) {
        snprintf(cmd, sizeof cmd, "XG_STATE_KEY='%s' '%s' --trusted '%s'-%d", key, self, other, i);
        CHECK(system(cmd) == 0);
        snprintf(cmd, sizeof cmd, "%s-%d", other, i);
        SDL_RemovePath(cmd);
    }
    SDL_RemovePath(key);
#else
    (void)base;
    (void)self;
    (void)other;
    (void)key;
#endif
}

/* The base fixture cut inside its ordinary body (half its packed bytes gone, no trailer): the
 * body is refused as cut short, by the path reader and the image alike; the header and the
 * thumbnail before it still read. */
static void cutBodyCheck(const char* base, const StateHeader* h, const uint8_t* thumb, const uint8_t* file,
                         size_t size) {
    enum { HEADER_SIZE = 256, THUMB_PACKED_OFFSET = 216, BODY_PACKED_OFFSET = 224 };
    char path[1100], why[256];
    snprintf(path, sizeof path, "%s-cut.xgs", base);
    uint64_t bodyAt = HEADER_SIZE + (uint64_t)le32(file + THUMB_PACKED_OFFSET);
    uint64_t bodyPacked = le32(file + BODY_PACKED_OFFSET) | (uint64_t)le32(file + BODY_PACKED_OFFSET + 4) << 32;
    /* the fixture's body runs to the file's end; the cut lands past its first byte and before its last */
    CHECK(bodyPacked >= 2 && bodyAt + bodyPacked == size);
    if (bodyPacked < 2 || bodyAt + bodyPacked != size) return;
    size_t cut = (size_t)(bodyAt + bodyPacked / 2);
    CHECK(cut > bodyAt && cut < size);
    put(path, file, cut);

    StateHeader r;
    uint8_t sentinel;
    uint8_t* body = &sentinel;
    why[0] = '\0';
    CHECK(stateFileRead(path, &r, &body, why, sizeof why) == 0);
    CHECK(body == NULL);
    CHECK(strcmp(why, "the file is cut short") == 0);
    if (body != &sentinel) free(body);

    StateFileImage image;
    int imageRead = stateFileImageRead(path, &image, why, sizeof why);
    CHECK(imageRead == 1);
    if (imageRead) {
        body = &sentinel;
        why[0] = '\0';
        CHECK(stateFileImageBody(&image, 0, &r, &body, why, sizeof why) == 0);
        CHECK(body == NULL);
        CHECK(strcmp(why, "the file is cut short") == 0);
        if (body != &sentinel) free(body);
        stateFileImageFree(&image);
    }

    uint8_t* thumbBack = (uint8_t*)1;
    CHECK(stateFileReadHeader(path, &r, &thumbBack) == 1);
    CHECK(strcmp(r.label, h->label) == 0);
    CHECK(r.thumbW == THUMB_W && r.thumbH == THUMB_H);
    /* Signed file cut in half has invalid XGSIGN: thumbnail MUST NOT be unpacked (T-04). */
    CHECK(thumbBack == NULL);
    CHECK(SDL_RemovePath(path));

    /* Unsigned legacy file cut in half still exposes its header and thumbnail before the cut. */
    uint32_t tp = le32(file + THUMB_PACKED_OFFSET);
    size_t strip = 0;
    if (tp >= 56 && memcmp(file + HEADER_SIZE + tp - 56, "XGMAC\0\0\0", 8) == 0) strip += 56;
    if (tp - strip >= 160 && memcmp(file + HEADER_SIZE + tp - strip - 160, "XGSIGN\0\0", 8) == 0) strip += 160;
    if (strip > 0 && cut > HEADER_SIZE + tp) {
        uint8_t* unsig = malloc(cut - strip);
        CHECK(unsig != NULL);
        if (unsig != NULL) {
            memcpy(unsig, file, HEADER_SIZE + tp - strip);
            memcpy(unsig + HEADER_SIZE + tp - strip, file + HEADER_SIZE + tp, cut - (HEADER_SIZE + tp));
            uint32_t fl = le32(unsig + 180) & ~STATE_FLAG_SIGNED;
            uint32_t tp2 = tp - (uint32_t)strip;
            for (int i = 0; i < 4; i++) {
                unsig[180 + i] = (uint8_t)(fl >> (8 * i));
                unsig[THUMB_PACKED_OFFSET + i] = (uint8_t)(tp2 >> (8 * i));
            }
            put(path, unsig, cut - strip);
            free(unsig);
            thumbBack = NULL;
            CHECK(stateFileReadHeader(path, &r, &thumbBack) == 1);
            CHECK(thumbBack != NULL && memcmp(thumbBack, thumb, THUMB_W * THUMB_H * 3) == 0);
            free(thumbBack);
            CHECK(SDL_RemovePath(path));
        }
    }
}

/* A body the file cannot hold, whichever way it is read: refused, and why. */
static void refusedBody(const char* path, const char* expected) {
    char why[256] = "";
    StateHeader r;
    uint8_t* body = (uint8_t*)1;
    CHECK(!stateFileRead(path, &r, &body, why, sizeof why) && body == NULL && strcmp(why, expected) == 0);
    StateFileImage image;
    int held = stateFileImageRead(path, &image, why, sizeof why);
    CHECK(held);
    if (!held) return;
    body = (uint8_t*)1;
    why[0] = '\0';
    CHECK(!stateFileImageBody(&image, 0, &r, &body, why, sizeof why) && body == NULL && strcmp(why, expected) == 0);
    stateFileImageFree(&image);
}

/* A header somebody else wrote: its texts show as characters only, and the sizes it gives for its body and its
 * thumbnail are held against the file's own before there is memory for them (docs/CANONICAL_STATES.md 20). */
static void hostileHeaderCheck(const char* base, const uint8_t* file, size_t size) {
    enum { REGION = 32, SERIAL = 40, LABEL = 84, THUMB_W_AT = 192, BODY = 200, THUMB_PACKED = 216, BODY_PACKED = 224,
           APP_VERSION = 240, DISC_NAME = LABEL + STATE_LABEL_SHOWN + 1 + 12 };
    char path[1100];
    snprintf(path, sizeof path, "%s-hostile.xgs", base);
    uint8_t* bad = malloc(size);
    CHECK(bad != NULL);
    if (bad == NULL) return;

    memcpy(bad, file, size);
    memcpy(bad + REGION, "U\n", 3);
    memcpy(bad + SERIAL, "SL\rUS", 6);
    memcpy(bad + LABEL, "Lahan\n\033[2JYours\177 \xE6\x9D\x91", sizeof "Lahan\n\033[2JYours\177 \xE6\x9D\x91");
    memcpy(bad + DISC_NAME, "a\001disc", 7);
    memcpy(bad + APP_VERSION, "v1\t\0", 4);
    put(path, bad, size);
    StateHeader r;
    CHECK(stateFileReadHeader(path, &r, NULL));
    CHECK(strcmp(r.region, "U?") == 0 && strcmp(r.serial, "SL?US") == 0 && strcmp(r.appVersion, "v1?") == 0);
    CHECK(strcmp(r.label, "Lahan??[2JYours? \xE6\x9D\x91") == 0 && strcmp(r.discName, "a?disc") == 0);

    /* Non-ASCII in region/serial/appVersion, plus C1 controls, BiDi overrides and invalid UTF-8 in label/discName. */
    memcpy(bad, file, size);
    memcpy(bad + REGION, "U\x9B\0", 3);
    memcpy(bad + SERIAL, "SL\x80US\0", 6);
    memcpy(bad + APP_VERSION, "v1\xC2\x9B\0", 5);
    static const char bidiLabel[] = "A\x9B" "B\xC2\x9B" "C\xE2\x80\xAE" "D\xE2\x81\xA6" "E\xFF\xFE\xE6\x9D\x91";
    memcpy(bad + LABEL, bidiLabel, sizeof bidiLabel);
    static const char bidiDisc[] = "X\xE2\x80\x8E\xD8\x9C\xE6\x9D\x91";
    memcpy(bad + DISC_NAME, bidiDisc, sizeof bidiDisc);
    put(path, bad, size);
    CHECK(stateFileReadHeader(path, &r, NULL));
    CHECK(strcmp(r.region, "U?") == 0 && strcmp(r.serial, "SL?US") == 0 && strcmp(r.appVersion, "v1??") == 0);
    CHECK(strcmp(r.label, "A?B?C?D?E??\xE6\x9D\x91") == 0 && strcmp(r.discName, "X??\xE6\x9D\x91") == 0);

    memcpy(bad, file, size);
    put64(bad + BODY, UINT64_C(1) << 27); /* 128 MiB out of a few hundred bytes */
    put(path, bad, size);
    refusedBody(path, "the file is damaged");
    memcpy(bad, file, size);
    put64(bad + BODY, (UINT64_C(1) << 27) + 1); /* over 128 MiB cap: refused at header */
    put(path, bad, size);
    CHECK(!stateFileReadHeader(path, &r, NULL));
    memcpy(bad, file, size);
    put64(bad + BODY_PACKED, (uint64_t)size);
    put(path, bad, size);
    refusedBody(path, "the file is cut short");
    put64(bad + BODY_PACKED, UINT64_MAX);
    put(path, bad, size);
    CHECK(!stateFileReadHeader(path, &r, NULL));
    put64(bad + BODY_PACKED, UINT64_MAX - 100);
    put(path, bad, size);
    CHECK(!stateFileReadHeader(path, &r, NULL));

    for (int k = 0; k < 2; k++) { /* a picture of 3 MB out of four bytes; one past the file's end */
        memcpy(bad, file, size);
        const uint32_t side = 1024, packed = k ? UINT32_MAX : 4;
        for (int i = 0; i < 4; i++) {
            bad[THUMB_W_AT + i] = bad[THUMB_W_AT + 4 + i] = (uint8_t)(side >> 8 * i);
            bad[THUMB_PACKED + i] = (uint8_t)(packed >> 8 * i);
        }
        put(path, bad, size);
        uint8_t* thumb = (uint8_t*)1;
        CHECK(stateFileReadHeader(path, &r, &thumb) && r.thumbW == side && thumb == NULL);
    }
    /* A 1x1 thumbnail claiming more packed bytes than statePackBound(3) must not allocate/unpack. */
    {
        memcpy(bad, file, size);
        const uint32_t side = 1, packed = 100;
        for (int i = 0; i < 4; i++) {
            bad[THUMB_W_AT + i] = bad[THUMB_W_AT + 4 + i] = (uint8_t)(side >> 8 * i);
            bad[THUMB_PACKED + i] = (uint8_t)(packed >> 8 * i);
        }
        put(path, bad, size);
        uint8_t* thumb = (uint8_t*)1;
        CHECK(stateFileReadHeader(path, &r, &thumb) && r.thumbW == 1 && thumb == NULL);
    }
    free(bad);
    CHECK(SDL_RemovePath(path));
}

static void checkOpenFailure(const char* path, const char* expected) {
    StateHeader header;
    uint8_t sentinel = 0;
    uint8_t* body = &sentinel;
    char why[256] = "body not read";
    CHECK(stateFileRead(path, &header, &body, why, sizeof why) == 0);
    CHECK(body == NULL);
    CHECK(strcmp(why, expected) == 0);
    if (body != &sentinel) free(body);

    body = &sentinel;
    why[0] = '\0';
    CHECK(stateFileReadStored(path, &header, &body, why, sizeof why) == 0);
    CHECK(body == NULL);
    CHECK(strcmp(why, expected) == 0);
    if (body != &sentinel) free(body);

    body = &sentinel;
    why[0] = '\0';
    CHECK(stateFileReadExact(path, &header, &body, why, sizeof why) == 0);
    CHECK(body == NULL);
    CHECK(strcmp(why, expected) == 0);
    if (body != &sentinel) free(body);

    StatePortable trailer, empty;
    memset(&trailer, 0xa5, sizeof trailer);
    memset(&empty, 0, sizeof empty);
    why[0] = '\0';
    CHECK(stateFileReadPortable(path, &trailer, why, sizeof why) == 0);
    CHECK(memcmp(&trailer, &empty, sizeof trailer) == 0);
    CHECK(strcmp(why, expected) == 0);
}

static void slotPathCheck(const char* dir) {
    const char* actualDir = stateDir();
    SDL_PathInfo info;
    CHECK(actualDir != NULL && strcmp(actualDir, dir) == 0);
    CHECK(SDL_GetPathInfo(dir, &info) && info.type == SDL_PATHTYPE_DIRECTORY);

    char path[1200], expected[1200];
    snprintf(expected, sizeof expected, "%s/undo.xgs", dir);
    CHECK(stateSlotPath(0, path, sizeof path) == 1 && strcmp(path, expected) == 0);
    snprintf(expected, sizeof expected, "%s/slot1.xgs", dir);
    CHECK(stateSlotPath(1, path, sizeof path) == 1 && strcmp(path, expected) == 0);
    snprintf(expected, sizeof expected, "%s/slot10.xgs", dir);
    CHECK(stateSlotPath(10, path, sizeof path) == 1 && strcmp(path, expected) == 0);
    snprintf(expected, sizeof expected, "%s/slot%d.xgs", dir, STATE_SLOTS);
    CHECK(stateSlotPath(STATE_SLOTS, path, sizeof path) == 1 && strcmp(path, expected) == 0);
    CHECK(!stateSlotPath(1, path, 4) && errno == ENAMETOOLONG);
#ifndef _WIN32
    /* The first portable save has to create schemas/ before it can open a file.
     * A read-only slots folder must report the mkdir error, not a missing file. */
    if (geteuid() && chmod(dir, 0555) == 0) {
        if (access(dir, W_OK) != 0) {
            char why[256];
            CHECK(stateSchemaFilePath(1, path, sizeof path));
            CHECK(!stateSchemaFileWrite(path, (const uint8_t*)"{}", 2, why, sizeof why));
            CHECK(!strcmp(why, STATE_NO_ACCESS));
        }
        CHECK(chmod(dir, 0700) == 0);
    }
#endif
    CHECK(SDL_RemovePath(dir));
}

#if !defined(_WIN32) && !defined(__APPLE__)
/* Paths too long for statefile.c's buffers are refused: cut, they name another file or folder. Each case
 * is a child process (stateDir and the key are read once in each). */
#ifdef VERSION_JP
#define STATES_FOLDER "states/JP"
#else
#define STATES_FOLDER "states/US"
#endif

enum {
    PATH_ROOM = 1100,   /* the buffers here and in the program: a path of up to 1099 bytes */
    NAME_LENGTH = 200,  /* a folder's name (a file system's limit for one is 255) */
    NEAR_LENGTH = 1000, /* a folder's path; in one NAME_LENGTH longer below it, a cut at 1099 falls inside the last name */
    DEEP_LENGTH = NEAR_LENGTH + 1 + NAME_LENGTH,
    DEEP_ROOM = DEEP_LENGTH + 100
};

/* A path of exactly `length` bytes below folder, of real names (no './' parts). */
static int namedPath(char* out, size_t size, const char* folder, char letter, size_t length) {
    size_t at = strlen(folder);
    int fits = at + 2 <= length && length < size;
    CHECK(fits);
    if (!fits) return 0;
    memcpy(out, folder, at);
    while (at < length) {
        size_t n = length - at - 1;
        if (n > NAME_LENGTH) n = n == NAME_LENGTH + 1 ? NAME_LENGTH - 1 : NAME_LENGTH; /* (room for a last name) */
        out[at++] = '/';
        memset(out + at, letter, n);
        at += n;
    }
    out[at] = '\0';
    return 1;
}

/* The files and folders below folder, however deep. */
static int entriesBelow(const char* folder) {
    int count = -1;
    char** names = SDL_GlobDirectory(folder, NULL, 0, &count);
    CHECK(names != NULL);
    SDL_free(names);
    return count;
}

/* This program run with neither XG_STATE_KEY nor XG_STATE_DIR but those `env` sets (this process has both).
 * No settings file unless env names one, and the user folder is `user`: never the user's own. */
static int longPathChild(const char* self, const char* user, const char* env, const char* mode, const char* arg) {
    char cmd[8192];
    int n = snprintf(cmd, sizeof cmd,
                     "unset XG_STATE_KEY XG_STATE_DIR; XG_DATA_DIR='%s' XG_SETTINGS=none %s '%s' %s '%s'", user, env, self,
                     mode, arg);
    CHECK(n > 0 && (size_t)n < sizeof cmd);
    return n > 0 && (size_t)n < sizeof cmd ? system(cmd) : -1;
}

/* The same for a path that is refused: the child exits 0, and no file or folder is new below root. */
static int refusedChild(const char* self, const char* root, const char* env, const char* mode, const char* arg) {
    int before = entriesBelow(root);
    int status = longPathChild(self, root, env, mode, arg);
    return status == 0 && entriesBelow(root) == before;
}

/* --no-folder <log>: the slots' folder does not fit. There is none, no name in it, and stderr says why once. */
static int noFolderChild(const char* log) {
    CHECK(freopen(log, "w", stderr) != NULL);
    char path[PATH_ROOM];
    CHECK(stateDir() == NULL && stateDir() == NULL);
    for (int slot = 0; slot <= STATE_SLOTS; slot++) CHECK(stateSlotPath(slot, path, sizeof path) == 0);
    CHECK(stateSchemaFilePath(1, path, sizeof path) == 0);
    fflush(stderr);
    char* said = SDL_LoadFile(log, NULL);
    const char* first = said != NULL ? strstr(said, "is too long") : NULL;
    CHECK(first != NULL && strstr(first + 1, "is too long") == NULL);
    SDL_free(said);
    return failures != 0;
}

/* A schema's file at a path that fits: its temporary name is whole too (at 1096 bytes ".tmp" was cut to ".tm"). */
static void schemaPathCheck(const char* path) {
    static const uint8_t json[] = "{}", sentinel[] = {0x5A, 0, 0xA5};
    char neighbor[PATH_ROOM + sizeof ".tm"], tmp[PATH_ROOM + sizeof ".tmp"], longer[PATH_ROOM + 1], why[256] = "";
    snprintf(neighbor, sizeof neighbor, "%s.tm", path);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    int room = PATH_ROOM - (int)strlen(path);
    snprintf(longer, sizeof longer, "%s%0*d", path, room, 0); /* the first length that does not fit */
    CHECK(strlen(longer) == PATH_ROOM);
    CHECK(!stateSchemaFileWrite(longer, json, sizeof json - 1, why, sizeof why) && why[0] != '\0');

    char folder[PATH_ROOM];
    snprintf(folder, sizeof folder, "%s", path);
    *strrchr(folder, '/') = '\0';
    CHECK(SDL_CreateDirectory(folder));
    put(neighbor, sentinel, sizeof sentinel);
    CHECK(stateSchemaFileWrite(path, json, sizeof json - 1, why, sizeof why));
    uint8_t* back = NULL;
    size_t n = 0;
    int trusted = 0;
    CHECK(stateSchemaFileReadTrusted(path, &back, &n, &trusted, why, sizeof why) && trusted && n == sizeof json - 1 &&
          memcmp(back, json, n) == 0);
    free(back);
    uint8_t* bytes = SDL_LoadFile(neighbor, &n);
    CHECK(bytes != NULL && n == sizeof sentinel && memcmp(bytes, sentinel, n) == 0);
    SDL_free(bytes);
    CHECK(!SDL_GetPathInfo(tmp, NULL));
}

/* --slots <folder>: the slots' folder fits. Each name in it is whole where that fits a caller's buffer, else refused. */
static int slotsChild(const char* dir) {
    char path[PATH_ROOM], whole[PATH_ROOM + 100];
    SDL_PathInfo info;
    CHECK(stateDir() != NULL && strcmp(stateDir(), dir) == 0);
    CHECK(SDL_GetPathInfo(dir, &info) && info.type == SDL_PATHTYPE_DIRECTORY);
    for (int slot = 0; slot <= STATE_SLOTS; slot++) {
        if (slot == 0) {
            snprintf(whole, sizeof whole, "%s/undo.xgs", dir);
        } else {
            snprintf(whole, sizeof whole, "%s/slot%d.xgs", dir, slot);
        }
        int got = stateSlotPath(slot, path, sizeof path);
        CHECK(got == (strlen(whole) < sizeof path));
        CHECK(!got || strcmp(path, whole) == 0);
    }
    snprintf(whole, sizeof whole, "%s/schemas/0123456789abcdef.xgschema", dir);
    int got = stateSchemaFilePath(0x0123456789ABCDEFull, path, sizeof path);
    CHECK(got == (strlen(whole) < sizeof path));
    CHECK(!got || strcmp(path, whole) == 0);
    if (got) schemaPathCheck(path);
    return failures != 0;
}

static void longPathsRefused(const char* base, const char* self) {
    char root[PATH_ROOM], near[PATH_ROOM], deep[DEEP_ROOM], folder[DEEP_ROOM], env[DEEP_ROOM + 100];
    char state[PATH_ROOM], log[PATH_ROOM], file[DEEP_ROOM + 20];
    snprintf(root, sizeof root, "%s-long", base);
    snprintf(state, sizeof state, "%s-long.xgs", base);
    snprintf(log, sizeof log, "%s-long.txt", base);
    int made = namedPath(near, sizeof near, root, 'n', NEAR_LENGTH) &&
               namedPath(deep, sizeof deep, near, 'd', DEEP_LENGTH) && SDL_CreateDirectory(deep);
    CHECK(made);
    if (!made) return;
    int names = 0;
    for (const char* p = deep + strlen(root); *p != '\0'; p++) names += *p == '/';
    CHECK(entriesBelow(root) == names); /* the count reaches the deepest folder */

    /* (1) The settings file's path does not fit: no key file and no slots' folder, in no ancestor either
     * (nothing new below root). The state is written all the same, with a key for that run only. */
    snprintf(env, sizeof env, "XG_SETTINGS='%s/settings.ini'", deep);
    CHECK(refusedChild(self, root, env, "--write", state));
    CHECK(SDL_RemovePath(state));
    CHECK(refusedChild(self, root, env, "--no-folder", log));

    /* It fits (1096 bytes), but state.key and states/<region> beside it do not, by one byte. */
    CHECK(namedPath(folder, sizeof folder, near, 'e', 1090) && SDL_CreateDirectory(folder));
    snprintf(env, sizeof env, "XG_SETTINGS='%s/s.ini'", folder);
    CHECK(refusedChild(self, root, env, "--write", state));
    CHECK(SDL_RemovePath(state));
    CHECK(refusedChild(self, root, env, "--no-folder", log));

    /* No settings file, and the user folder does not fit. */
    snprintf(env, sizeof env, "XG_DATA_DIR='%s'", deep);
    CHECK(refusedChild(self, root, env, "--write", state));
    CHECK(SDL_RemovePath(state));

    /* (2) XG_STATE_KEY does not fit, and its first 1099 bytes name another file, which stays as it is. */
    static const char other[] = "another file, whose name is a cut key file's";
    CHECK(namedPath(file, sizeof file, near, 'k', PATH_ROOM - 1));
    put(file, other, sizeof other);
    snprintf(env, sizeof env, "XG_STATE_KEY='%s.key'", file);
    CHECK(refusedChild(self, root, env, "--write", state));
    CHECK(SDL_RemovePath(state));
    size_t size = 0;
    char* bytes = SDL_LoadFile(file, &size);
    CHECK(bytes != NULL && size == sizeof other && memcmp(bytes, other, sizeof other) == 0);
    SDL_free(bytes);

    /* (3) XG_STATE_DIR does not fit: no folder at the cut name. */
    CHECK(namedPath(folder, sizeof folder, near, 's', PATH_ROOM + 50));
    snprintf(env, sizeof env, "XG_STATE_DIR='%s'", folder);
    CHECK(refusedChild(self, root, env, "--no-folder", log));

    /* (4) It fits, and some names in it do not: none at 1094 bytes, undo.xgs and slots 1 to 9 at 1089, every
     * slot's and a schema's at 1065 (1099 bytes) and 1062 (1096). */
    static const int lengths[] = {1094, 1089, 1065, 1062};
    for (int i = 0; i < 4; i++) {
        CHECK(namedPath(folder, sizeof folder, near, 'f', (size_t)lengths[i]));
        snprintf(env, sizeof env, "XG_STATE_DIR='%s' XG_STATE_KEY=none", folder);
        CHECK(longPathChild(self, root, env, "--slots", folder) == 0);
    }

    /* (5) A settings file whose folder fits, an ordinary one and the longest there is room for (state.key and
     * states/<region> at 1099 bytes): the key is kept there, and the slots' folder is beside it. */
    for (int i = 0; i < 2; i++) {
        CHECK(namedPath(folder, sizeof folder, i == 0 ? root : near, 'p', i == 0 ? strlen(root) + 10 : 1089) &&
              SDL_CreateDirectory(folder));
        snprintf(env, sizeof env, "XG_SETTINGS='%s/s.ini'", folder);
        CHECK(longPathChild(self, root, env, "--write", state) == 0);
        CHECK(longPathChild(self, root, env, "--trusted", state) == 0);
        CHECK(SDL_RemovePath(state));
        snprintf(file, sizeof file, "%s/state.key", folder);
        SDL_PathInfo info;
        CHECK(SDL_GetPathInfo(file, &info) && info.size == 32);
        snprintf(file, sizeof file, "%s/" STATES_FOLDER, folder);
        CHECK(longPathChild(self, root, env, "--slots", file) == 0);
    }

    snprintf(env, sizeof env, "rm -rf '%s'", root);
    CHECK(system(env) == 0 && !SDL_GetPathInfo(root, NULL));
    SDL_RemovePath(log);
}
#endif

static void testScrubModuleCb(void* ctx, const char* secName, uint8_t* data, size_t len) {
    int* calls = (int*)ctx;
    if (strcmp(secName, "battling.bss") == 0 && len >= 12) {
        memset(data + 4, 0, 8);
        (*calls)++;
    } else if (strcmp(secName, "a.bss") == 0 && len >= 4) {
        memset(data, 0, 4);
        (*calls)++;
    }
}

static size_t appendTestChunk(uint8_t* out, const char* tag, const void* data, size_t size) {
    size_t head = stateChunkHead(out, (const uint8_t*)tag, (int)strlen(tag), size);
    if (size > 0) memcpy(out + head, data, size);
    return head + size;
}

static void sharingChecks(const char* base, const StateHeader* h, const uint8_t* thumb, const uint8_t* body) {
    char why[256] = "";
    /* 1. Strict Ed25519 verification: RFC 8032 vectors 1 & 2, 8 small-order keys, non-canonical A/R, s >= L. */
    static const uint8_t rfcPk1[32] = {
        0xd7, 0x5a, 0x98, 0x01, 0x82, 0xb1, 0x0a, 0xb7, 0xd5, 0x4b, 0xfe, 0xd3, 0xc9, 0x64, 0x07, 0x3a,
        0x0e, 0xe1, 0x72, 0xf3, 0xda, 0xa6, 0x23, 0x25, 0xaf, 0x02, 0x1a, 0x68, 0xf7, 0x07, 0x51, 0x1a,
    };
    static const uint8_t rfcSig1[64] = {
        0xe5, 0x56, 0x43, 0x00, 0xc3, 0x60, 0xac, 0x72, 0x90, 0x86, 0xe2, 0xcc, 0x80, 0x6e, 0x82, 0x8a,
        0x84, 0x87, 0x7f, 0x1e, 0xb8, 0xe5, 0xd9, 0x74, 0xd8, 0x73, 0xe0, 0x65, 0x22, 0x49, 0x01, 0x55,
        0x5f, 0xb8, 0x82, 0x15, 0x90, 0xa3, 0x3b, 0xac, 0xc6, 0x1e, 0x39, 0x70, 0x1c, 0xf9, 0xb4, 0x6b,
        0xd2, 0x5b, 0xf5, 0xf0, 0x59, 0x5b, 0xbe, 0x24, 0x65, 0x51, 0x41, 0x43, 0x8e, 0x7a, 0x10, 0x0b,
    };
    static const uint8_t rfcPk2[32] = {
        0x3d, 0x40, 0x17, 0xc3, 0xe8, 0x43, 0x89, 0x5a, 0x92, 0xb7, 0x0a, 0xa7, 0x4d, 0x1b, 0x7e, 0xbc,
        0x9c, 0x98, 0x2c, 0xcf, 0x2e, 0xc4, 0x96, 0x8c, 0xc0, 0xcd, 0x55, 0xf1, 0x2a, 0xf4, 0x66, 0x0c,
    };
    static const uint8_t rfcSig2[64] = {
        0x92, 0xa0, 0x09, 0xa9, 0xf0, 0xd4, 0xca, 0xb8, 0x72, 0x0e, 0x82, 0x0b, 0x5f, 0x64, 0x25, 0x40,
        0xa2, 0xb2, 0x7b, 0x54, 0x16, 0x50, 0x3f, 0x8f, 0xb3, 0x76, 0x22, 0x23, 0xeb, 0xdb, 0x69, 0xda,
        0x08, 0x5a, 0xc1, 0xe4, 0x3e, 0x15, 0x99, 0x6e, 0x45, 0x8f, 0x36, 0x13, 0xd0, 0xf1, 0x1d, 0x8c,
        0x38, 0x7b, 0x2e, 0xae, 0xb4, 0x30, 0x2a, 0xee, 0xb0, 0x0d, 0x29, 0x16, 0x12, 0xbb, 0x0c, 0x00,
    };
    static const uint8_t rfcMsg2[1] = {0x72};
    CHECK(stateEd25519PublicKeyValid(rfcPk1));
    CHECK(stateEd25519Verify(rfcSig1, rfcPk1, (const uint8_t*)"", 0));
    CHECK(stateEd25519Verify(rfcSig2, rfcPk2, rfcMsg2, 1));
    uint8_t badSig[64];
    memcpy(badSig, rfcSig1, 64);
    badSig[63] ^= 1;
    CHECK(!stateEd25519Verify(badSig, rfcPk1, (const uint8_t*)"", 0));
    /* Non-canonical s >= L rejected. */
    static const uint8_t edL[32] = {
        0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10,
    };
    memcpy(badSig, rfcSig1, 64);
    memcpy(badSig + 32, edL, 32);
    CHECK(!stateEd25519Verify(badSig, rfcPk1, (const uint8_t*)"", 0));
    /* All 8 small-order public keys + non-canonical encodings rejected. */
    static const uint8_t badPks[12][32] = {
        {0x01}, /* identity */
        {0xec, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
         0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x7f},
        {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
         0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
        {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
         0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80},
        {0xc7, 0x17, 0x6a, 0x70, 0x3d, 0x4d, 0xd8, 0x4f, 0xba, 0x3c, 0x0b, 0x76, 0x0d, 0x10, 0x67, 0x0f,
         0x2a, 0x20, 0x53, 0xfa, 0x2c, 0x39, 0xcc, 0xc6, 0x4e, 0xc7, 0xfd, 0x77, 0x92, 0xac, 0x03, 0x7a},
        {0xc7, 0x17, 0x6a, 0x70, 0x3d, 0x4d, 0xd8, 0x4f, 0xba, 0x3c, 0x0b, 0x76, 0x0d, 0x10, 0x67, 0x0f,
         0x2a, 0x20, 0x53, 0xfa, 0x2c, 0x39, 0xcc, 0xc6, 0x4e, 0xc7, 0xfd, 0x77, 0x92, 0xac, 0x03, 0xfa},
        {0x26, 0xe8, 0x95, 0x8f, 0xc2, 0xb2, 0x27, 0xb0, 0x45, 0xc3, 0xf4, 0x89, 0xf2, 0xef, 0x98, 0xf0,
         0xd5, 0xdf, 0xac, 0x05, 0xd3, 0xc6, 0x33, 0x39, 0xb1, 0x38, 0x02, 0x88, 0x6d, 0x53, 0xfc, 0x05},
        {0x26, 0xe8, 0x95, 0x8f, 0xc2, 0xb2, 0x27, 0xb0, 0x45, 0xc3, 0xf4, 0x89, 0xf2, 0xef, 0x98, 0xf0,
         0xd5, 0xdf, 0xac, 0x05, 0xd3, 0xc6, 0x33, 0x39, 0xb1, 0x38, 0x02, 0x88, 0x6d, 0x53, 0xfc, 0x85},
        /* Non-canonical: y = p, y = p+1, (y=1, sign=1), (y=p-1, sign=1). */
        {0xed, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
         0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x7f},
        {0xee, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
         0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x7f},
        {0x01, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x80},
        {0xec, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
         0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff},
    };
    for (size_t i = 0; i < sizeof badPks / sizeof badPks[0]; i++) {
        CHECK(!stateEd25519PublicKeyValid(badPks[i]));
        CHECK(!stateEd25519Verify(rfcSig1, badPks[i], (const uint8_t*)"", 0));
    }
    /* Non-canonical R in signature rejected. */
    for (size_t i = 8; i < 12; i++) {
        memcpy(badSig, badPks[i], 32);
        memcpy(badSig + 32, rfcSig1 + 32, 32);
        CHECK(!stateEd25519Verify(badSig, rfcPk1, (const uint8_t*)"", 0));
    }

    /* 2. XGSIGN n=0 local portable slot, STATE_FLAG_SIGNED downgrade refusal, and shared n>0 scrubbing export. */
    uint8_t ownPk[32];
    CHECK(stateDevicePublicKey(ownPk) == 1);
    CHECK(stateEd25519PublicKeyValid(ownPk));
    char idHex[9];
    stateDeviceIdHex(ownPk, idHex);
    CHECK(strlen(idHex) == 8);

    static const char mockSchema[] = "{\"version\":\"us\",\"types\":{}}";
    uint8_t* packedSchema = NULL;
    size_t packedSchemaLen = 0;
    CHECK(stateSchemaPack((const uint8_t*)mockSchema, sizeof mockSchema - 1, &packedSchema, &packedSchemaLen));
    StatePortable sp = {.schemaHash = stateHash(mockSchema, sizeof mockSchema - 1, 0), .safePoint = 5};
    stateDigest((const uint8_t*)mockSchema, sizeof mockSchema - 1, sp.schemaDigest);

    char signedPath[1100], sharedPath[1100];
    snprintf(signedPath, sizeof signedPath, "%s-signed.xgs", base);
    snprintf(sharedPath, sizeof sharedPath, "%s-shared.xgs", base);
    CHECK(stateFileWritePortable(signedPath, h, thumb, body, &sp, why, sizeof why));
    StateFileImage img;
    CHECK(stateFileImageRead(signedPath, &img, why, sizeof why));
    CHECK(img.trusted == 1 && img.signStatus == STATE_SIGN_VALID && !img.signMalformed && img.signSchemaLen == 0);
    CHECK(memcmp(img.signPk, ownPk, 32) == 0 && memcmp(img.schemaDigest, sp.schemaDigest, 32) == 0);
    CHECK(stateFileIsCleanShared(&img) == 0); /* n == 0 and hasMac */
    stateFileImageFree(&img);

    /* Strip XGSIGN + XGMAC while keeping STATE_FLAG_SIGNED -> hard refusal (no downgrade to unsigned). */
    size_t rawN = 0;
    uint8_t* rawBytes = SDL_LoadFile(signedPath, &rawN);
    CHECK(rawBytes != NULL && rawN > 256 + 216);
    if (rawBytes != NULL && rawN > 256 + 216) {
        uint32_t tp = le32(rawBytes + 216);
        CHECK(tp >= 216);
        uint8_t* downgraded = malloc(rawN - 216);
        CHECK(downgraded != NULL);
        if (downgraded != NULL) {
            memcpy(downgraded, rawBytes, 256 + tp - 216);
            memcpy(downgraded + 256 + tp - 216, rawBytes + 256 + tp, rawN - (256 + tp));
            uint32_t tp2 = tp - 216;
            for (int i = 0; i < 4; i++) downgraded[216 + i] = (uint8_t)(tp2 >> (8 * i));
            CHECK(stateFileImageReadMemory(downgraded, rawN - 216, &img, why, sizeof why));
            CHECK(img.signMalformed == 1 && img.signStatus == STATE_SIGN_INVALID && !img.trusted);
            uint8_t* th = (uint8_t*)1;
            CHECK(stateFileImageThumb(&img, &th) == 0 && th == NULL);
            stateFileImageFree(&img);
            /* Also clear STATE_FLAG_SIGNED -> genuinely unsigned legacy file. */
            uint32_t fl = le32(downgraded + 180) & ~STATE_FLAG_SIGNED;
            for (int i = 0; i < 4; i++) downgraded[180 + i] = (uint8_t)(fl >> (8 * i));
            CHECK(stateFileImageReadMemory(downgraded, rawN - 216, &img, why, sizeof why));
            CHECK(img.signStatus == STATE_SIGN_NONE && !img.signMalformed && !img.trusted);
            stateFileImageFree(&img);
            free(downgraded);
        }
    }
    SDL_free(rawBytes);

    /* 3. Scrubbing body + stateFileWriteShared (preserves imageBias, zeroes dumpFrames, embeds XGSCHEMA). */
    uint8_t dirtyBody[512];
    size_t dn = 0;
    static const char secretStack[] = "/home/secret-user/.local/share/xenogears";
    uint8_t ptrBytes[8] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88};
    uint8_t cardHash[16];
    memset(cardHash, 0xCC, sizeof cardHash);
    uint8_t batBss[16];
    memset(batBss, 0xDD, sizeof batBss);
    uint8_t shortBss[4] = {0xAA, 0xBB, 0xCC, 0xDD};
    uint8_t mainData[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    dn += appendTestChunk(dirtyBody + dn, "mem.stack", secretStack, sizeof secretStack);
    dn += appendTestChunk(dirtyBody + dn, "mem.stack.sp", ptrBytes, 8);
    dn += appendTestChunk(dirtyBody + dn, "mem.stack.low", ptrBytes, 8);
    dn += appendTestChunk(dirtyBody + dn, "mem.guard", ptrBytes, 8);
    dn += appendTestChunk(dirtyBody + dn, "cardimage.hash", cardHash, 16);
    dn += appendTestChunk(dirtyBody + dn, "mem.battling.bss", batBss, 16);
    dn += appendTestChunk(dirtyBody + dn, "mem.a.bss", shortBss, 4);
    dn += appendTestChunk(dirtyBody + dn, "mem.main.data", mainData, 8);
    uint8_t* cleanBody = NULL;
    size_t cleanSize = 0;
    int scrubCalls = 0;
    CHECK(stateFileScrubBody(dirtyBody, dn, testScrubModuleCb, &scrubCalls, &cleanBody, &cleanSize, why, sizeof why));
    CHECK(scrubCalls == 2 && cleanBody != NULL && cleanSize > 0);
    if (cleanBody != NULL) {
        StateChunkIter it;
        StateChunk c;
        uint8_t zeros[16] = {0};
        int seen = 0;
        for (stateChunkBegin(&it, cleanBody, cleanSize); stateChunkNext(&it, &c);) {
            if (stateChunkIs(&c, "mem.stack")) { CHECK(c.size == 0); seen |= 1; }
            else if (stateChunkIs(&c, "mem.stack.sp")) { CHECK(c.size == 8 && memcmp(c.data, zeros, 8) == 0); seen |= 2; }
            else if (stateChunkIs(&c, "mem.stack.low")) { CHECK(c.size == 8 && memcmp(c.data, zeros, 8) == 0); seen |= 4; }
            else if (stateChunkIs(&c, "mem.guard")) { CHECK(c.size == 8 && memcmp(c.data, zeros, 8) == 0); seen |= 8; }
            else if (stateChunkIs(&c, "cardimage.hash")) { CHECK(c.size == 16 && memcmp(c.data, zeros, 16) == 0); seen |= 16; }
            else if (stateChunkIs(&c, "mem.battling.bss")) {
                CHECK(c.size == 16 && c.data[0] == 0xDD && memcmp(c.data + 4, zeros, 8) == 0 && c.data[12] == 0xDD);
                seen |= 32;
            } else if (stateChunkIs(&c, "mem.main.data")) {
                CHECK(c.size == 8 && memcmp(c.data, mainData, 8) == 0);
                seen |= 64;
            } else if (stateChunkIs(&c, "mem.a.bss")) {
                CHECK(c.size == 4 && memcmp(c.data, zeros, 4) == 0);
                seen |= 128;
            }
        }
        CHECK(seen == 255);

        StateHeader sh = *h;
        sh.imageBias = UINT64_C(0x555512340000);
        sh.dumpFrames = 99999;
        sh.bodySize = cleanSize;
        sh.bodyHash = stateHash(cleanBody, cleanSize, 0);
        CHECK(stateFileWriteShared(sharedPath, &sh, thumb, cleanBody, &sp, packedSchema, packedSchemaLen, why,
                                   sizeof why));
        CHECK(stateFileImageRead(sharedPath, &img, why, sizeof why));
        CHECK(img.signStatus == STATE_SIGN_VALID && !img.signMalformed && !img.hasMac && !img.hasExact && !img.trusted);
        CHECK(stateSignerAccepted(img.signPk) && !stateDevicesHas(img.signPk));
        CHECK(img.header.imageBias == UINT64_C(0x555512340000) && img.header.dumpFrames == 0);
        CHECK(img.signSchemaLen == packedSchemaLen && stateFileIsCleanShared(&img) == 1);
        uint8_t* embeddedJson = NULL;
        size_t embeddedLen = 0;
        CHECK(stateFileImageEmbeddedSchema(&img, &embeddedJson, &embeddedLen, NULL, NULL, why, sizeof why));
        CHECK(embeddedJson != NULL && embeddedLen == sizeof mockSchema - 1 &&
              memcmp(embeddedJson, mockSchema, embeddedLen) == 0);
        free(embeddedJson);
        stateFileImageFree(&img);
        free(cleanBody);
    }
    free(packedSchema);

    /* 4. MAC'd devices store (add, has, dedup, tamper fail-closed, remove, small-order refusal). */
    StateDeviceEntry devs[8];
    int count = -1, corrupt = -1;
    CHECK(stateDevicesLoad(devs, 8, &count, &corrupt) == 1 && count == 0 && corrupt == 0);
    CHECK(!stateDevicesAdd(badPks[0], STATE_DEVICE_ANDROID_PHONE, "2026.12.26.0"));
    CHECK(stateDevicesAdd(rfcPk1, STATE_DEVICE_ANDROID_PHONE, "2026.12.26.0"));
    CHECK(stateDevicesHas(rfcPk1) == 1 && stateDevicesHas(rfcPk2) == 0);
    CHECK(stateSignerAccepted(rfcPk1) && !stateSignerAccepted(rfcPk2));
    CHECK(stateDevicesAdd(rfcPk1, STATE_DEVICE_ANDROID_TABLET, "2026.12.26.1")); /* dedup update */
    CHECK(stateDevicesLoad(devs, 8, &count, &corrupt) == 1 && count == 1 && corrupt == 0 &&
          devs[0].kind == STATE_DEVICE_ANDROID_TABLET && strcmp(devs[0].version, "2026.12.26.1") == 0);
    /* Tamper 1 bit in devices file -> fail closed. */
    char devPath[1200];
    snprintf(devPath, sizeof devPath, "%s", base);
    char* sl = strrchr(devPath, '/');
    if (sl != NULL) sl[1] = '\0';
    else devPath[0] = '\0';
    char devFile[1300];
    snprintf(devFile, sizeof devFile, "%sdevices", devPath);
    size_t devN = 0;
    uint8_t* devBytes = SDL_LoadFile(devFile, &devN);
    CHECK(devBytes != NULL && devN > 20);
    if (devBytes != NULL && devN > 20) {
        devBytes[devN - 5] ^= 1;
        put(devFile, devBytes, devN);
        CHECK(stateDevicesLoad(devs, 8, &count, &corrupt) == 0 && count == 0 && corrupt == 1);
        CHECK(stateDevicesHas(rfcPk1) == 0);
        SDL_free(devBytes);
    }
    CHECK(stateDevicesAdd(rfcPk1, STATE_DEVICE_LINUX, "2026.12.26.0"));
    CHECK(stateDevicesAdd(rfcPk2, STATE_DEVICE_WINDOWS, "2026.12.26.1"));
    /* max clamp: requesting max=1 into a 1-element buffer returns count == 1, never OOB. */
    StateDeviceEntry oneDev[1];
    count = -1;
    CHECK(stateDevicesLoad(oneDev, 1, &count, &corrupt) == 1 && count == 1 && corrupt == 0);
    CHECK(stateDevicesRemove(rfcPk2) == 1);
    CHECK(stateDevicesHas(rfcPk1) == 1);
    CHECK(stateDevicesRemove(rfcPk1) == 1);
    CHECK(stateDevicesHas(rfcPk1) == 0);
    CHECK(stateDevicesLoad(devs, 8, &count, &corrupt) == 1 && count == 0 && corrupt == 0);
    SDL_RemovePath(devFile);

    /* 5. MAC'd single-use pending-load.bin handoff + statePendingClear(). */
    uint8_t dig[32];
    memset(dig, 0x5A, sizeof dig);
    CHECK(statePendingWrite(1, 3, sharedPath, dig, why, sizeof why));
    statePendingClear();
    StatePendingLoad pend;
    CHECK(statePendingConsume(&pend) == 0);
    CHECK(statePendingWrite(1, 3, sharedPath, dig, why, sizeof why));
    CHECK(statePendingConsume(&pend) == 1 && pend.targetEngine == 1 && pend.slot == 3 &&
          memcmp(pend.fileDigest, dig, 32) == 0 && strcmp(pend.path, sharedPath) == 0);
    CHECK(statePendingConsume(&pend) == 0); /* single-use */
    CHECK(statePendingWrite(0, STATE_SLOTS, sharedPath, dig, why, sizeof why));
    CHECK(statePendingConsume(&pend) == 1 && pend.targetEngine == 0 && pend.slot == STATE_SLOTS);
    CHECK(!statePendingWrite(0, STATE_SLOTS + 1, sharedPath, dig, why, sizeof why));
    CHECK(statePendingConsume(&pend) == 0);

    /* 5b. stateFileImageBoundsOk + non-portable non-zero schemaDigest refusal. */
    {
        size_t sn = 0;
        uint8_t* sb = SDL_LoadFile(sharedPath, &sn);
        CHECK(sb != NULL && sn > 300);
        if (sb != NULL && sn > 300) {
            CHECK(stateFileImageReadMemory(sb, sn, &img, why, sizeof why));
            CHECK(stateFileImageBoundsOk(&img) == 1);
            stateFileImageFree(&img);
            /* Truncate body -> stateFileImageBoundsOk must return 0. */
            uint32_t tp = le32(sb + 216);
            if (256u + tp + 4u < sn) {
                CHECK(stateFileImageReadMemory(sb, 256u + tp + 4u, &img, why, sizeof why));
                CHECK(stateFileImageBoundsOk(&img) == 0);
                stateFileImageFree(&img);
            }
            /* Clear STATE_FLAG_PORTABLE while XGSIGN carries a non-zero schemaDigest -> signMalformed. */
            uint32_t fl = le32(sb + 180) & ~STATE_FLAG_PORTABLE;
            for (int i = 0; i < 4; i++) sb[180 + i] = (uint8_t)(fl >> (8 * i));
            CHECK(stateFileImageReadMemory(sb, sn, &img, why, sizeof why));
            CHECK(img.signMalformed == 1 && img.signStatus == STATE_SIGN_INVALID);
            stateFileImageFree(&img);
            SDL_free(sb);
        }
    }
    CHECK(statePendingWrite(1, 3, sharedPath, dig, why, sizeof why));
    char pendFile[1300];
    snprintf(pendFile, sizeof pendFile, "%spending-load.bin", devPath);
    size_t pendN = 0;
    uint8_t* pendBytes = SDL_LoadFile(pendFile, &pendN);
    CHECK(pendBytes != NULL && pendN > 40);
    if (pendBytes != NULL && pendN > 40) {
        pendBytes[pendN - 1] ^= 1;
        put(pendFile, pendBytes, pendN);
        CHECK(statePendingConsume(&pend) == 0);
        CHECK(!SDL_GetPathInfo(pendFile, NULL)); /* unlinked before verify */
        SDL_free(pendBytes);
    }

    /* 6. headerText C1 (U+009B) and BiDi (U+202E) control stripping while preserving accented UTF-8. */
    {
        char bidiPath[1100];
        snprintf(bidiPath, sizeof bidiPath, "%s-bidi.xgs", base);
        StateHeader bh = *h;
        snprintf(bh.label, sizeof bh.label, "A\xC2\x9B" "B\xE2\x80\xAE" "C\xC3\xA9");
        CHECK(stateFileWrite(bidiPath, &bh, NULL, body, why, sizeof why));
        StateHeader rh;
        CHECK(stateFileReadHeader(bidiPath, &rh, NULL));
        CHECK(strcmp(rh.label, "A?B?C\xC3\xA9") == 0);
        SDL_RemovePath(bidiPath);
    }

#ifndef _WIN32
    /* 7. stateFileImageReadFollow allows a symlink to a regular file, still blocks FIFOs. */
    {
        char slink[1100], fifo[1100];
        snprintf(slink, sizeof slink, "%s-follow-link.xgs", base);
        snprintf(fifo, sizeof fifo, "%s-follow-fifo.xgs", base);
        unlink(slink);
        if (symlink(sharedPath, slink) == 0) {
            CHECK(!stateFileImageRead(slink, &img, why, sizeof why));
            CHECK(stateFileImageReadFollow(slink, &img, why, sizeof why));
            stateFileImageFree(&img);
            unlink(slink);
        }
        unlink(fifo);
        if (mkfifo(fifo, 0600) == 0) {
            CHECK(!stateFileImageReadFollow(fifo, &img, why, sizeof why));
            unlink(fifo);
        }
    }
#endif

    SDL_RemovePath(signedPath);
    SDL_RemovePath(sharedPath);
}

int main(int argc, char** argv) {
#if !defined(_WIN32) && !defined(__APPLE__)
    if (argc > 2 && strcmp(argv[1], "--no-folder") == 0) { /* longPathsRefused */
        return noFolderChild(argv[2]);
    }
    if (argc > 2 && strcmp(argv[1], "--slots") == 0) { /* longPathsRefused */
        return slotsChild(argv[2]);
    }
#endif
    if (argc > 2 && strcmp(argv[1], "--write") == 0) { /* macChecks: a state of another installation's key */
        static uint8_t b[64];
        StateHeader h;
        memset(&h, 0, sizeof h);
        memcpy(h.region, "US", 3);
        h.bodySize = sizeof b;
        h.bodyHash = stateHash(b, sizeof b, 0);
        char why[256];
        return stateFileWrite(argv[2], &h, NULL, b, why, sizeof why) ? 0 : 1;
    }
    if (argc > 2 && strcmp(argv[1], "--trusted") == 0) { /* macChecks: does this run's key trust it */
        return imageTrusted(argv[2]) == 1 ? 0 : 1;
    }
    if (argc > 1 && strcmp(argv[1], "--image") == 0) { /* for tools/state_schema.py's identity of this file */
        printf("image %s bias %llx build %s path %s\n", stateImageIdText(), (unsigned long long)stateImageBias(),
               stateBuildText(), stateImagePath() ? stateImagePath() : "-");
        return stateImageId() == NULL;
    }
    char base[1024], path[1100], badMagic[1100], badFormat[1100], tmp[1200];
    snprintf(base, sizeof base, "%s/xg-statefiletest-%u", argc > 1 ? argv[1] : SDL_GetCurrentDirectory(),
             (unsigned)SDL_GetTicksNS());
    char slotsDir[sizeof base + sizeof "-slots"];
    snprintf(slotsDir, sizeof slotsDir, "%s-slots", base);
    int setSlotsDir = SDL_setenv_unsafe("XG_STATE_DIR", slotsDir, 1);
    CHECK(setSlotsDir == 0);
    if (setSlotsDir == 0) slotPathCheck(slotsDir);
    snprintf(path, sizeof path, "%s.xgs", base);
    snprintf(badMagic, sizeof badMagic, "%s-magic.xgs", base);
    snprintf(badFormat, sizeof badFormat, "%s-format.xgs", base);
    /* this run's key in a file of its own (never the user's settings folder) */
    char keyPath[1200];
    snprintf(keyPath, sizeof keyPath, "%s.key", base);
    SDL_setenv_unsafe("XG_STATE_KEY", keyPath, 1);

    /* An empty slot has no file to read or trust. */
    {
        char absent[1100], why[256];
        snprintf(absent, sizeof absent, "%s-absent.xgs", base);
        SDL_RemovePath(absent);
        checkOpenFailure(absent, "there is no such file");

        StateHeader header;
        uint8_t sentinel = 0;
        uint8_t* absentThumb = &sentinel;
        CHECK(stateFileReadHeader(absent, &header, &absentThumb) == 0);
        if (absentThumb != &sentinel) free(absentThumb);

        StateFileImage image;
        snprintf(why, sizeof why, "image not read");
        CHECK(stateFileImageRead(absent, &image, why, sizeof why) == 0);
        CHECK(strcmp(why, "there is no such file") == 0);
        stateFileImageFree(&image);
        CHECK(stateFileTrusted(absent) == 0);
    }

#ifndef _WIN32
    {
        char loop[1100], why[256] = "image not read";
        snprintf(loop, sizeof loop, "%s-loop.xgs", base);
        /* Symlink targets are relative to the directory containing the link. */
        const char* slash = strrchr(loop, '/');
        int linked = symlink(slash != NULL ? slash + 1 : loop, loop);
        CHECK(linked == 0);
        if (linked == 0) {
            checkOpenFailure(loop, "the file cannot be read");
            StateFileImage image;
            CHECK(stateFileImageRead(loop, &image, why, sizeof why) == 0);
            CHECK(strcmp(why, "the file cannot be read") == 0);
            stateFileImageFree(&image);
            CHECK(unlink(loop) == 0);
        }
    }
#endif

#ifdef __linux__
    {
        char oversized[1100], why[256] = "image not read";
        snprintf(oversized, sizeof oversized, "%s-oversized.xgs", base);
        FILE* file = fopen(oversized, "wb");
        CHECK(file != NULL);
        if (file != NULL) {
            int resized = ftruncate(fileno(file), 0x7fffffffL);
            CHECK(resized == 0);
            CHECK(fclose(file) == 0);
            if (resized == 0) {
                StateFileImage image;
                CHECK(stateFileImageRead(oversized, &image, why, sizeof why) == 0);
                CHECK(strcmp(why, "the file is too large") == 0);
                CHECK(image.parts == NULL && image.bytes == NULL && image.size == 0);
                stateFileImageFree(&image);
            }
            CHECK(SDL_RemovePath(oversized));
        }
    }
#endif

    static uint8_t thumb[THUMB_W * THUMB_H * 3], body[BODY_SIZE];
    for (size_t i = 0; i < sizeof thumb; i++) thumb[i] = (uint8_t)(i * 29 + 3);
    for (size_t i = 0; i < sizeof body; i++) body[i] = (uint8_t)(i < 20000 ? i * 7 ^ (i >> 8) : (i / 97) & 3);

    StateHeader h;
    memset(&h, 0, sizeof h);
    for (int i = 0; i < 16; i++) h.buildId[i] = (uint8_t)(0xA0 + i);
    memcpy(h.region, "JP", 3);
    h.disc = 2;
    snprintf(h.serial, sizeof h.serial, "SYNTH_123.45");
    h.sectors = 0x00123457;
    h.vblank = 0x0007654B;
    h.savedAt = 0x0000000165A0BC11ll;
    h.playTime = 98765;
    h.mode = 7;
    h.place = -1;
    snprintf(h.label, sizeof h.label, "statefiletest label: a synthetic place");
    h.flags = STATE_FLAG_STEPPED;
    h.dumpFrames = 0x0000000123456789ull;
    h.thumbW = THUMB_W;
    h.thumbH = THUMB_H;
    h.bodySize = BODY_SIZE;
    h.bodyHash = stateHash(body, BODY_SIZE, 0);
    h.engine = 1;
    snprintf(h.appVersion, sizeof h.appVersion, "9.8.7-synth");
    h.discId = 0x1122334455667788ull; /* the disc record (xg-mrj.4.10), in the label's tail */
    snprintf(h.discName, sizeof h.discName, "Perfect Works Build 0.11.4");

    char why[256] = "";
    CHECK(stateFileWrite(path, &h, thumb, body, why, sizeof why));
    if (why[0]) printf("statefiletest: write: %s\n", why);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    CHECK(!SDL_GetPathInfo(tmp, NULL)); /* renamed over path, not left behind */

    /* The file as written: magic, format, header size, and the engine at byte 220. */
    size_t size = 0;
    uint8_t* file = SDL_LoadFile(path, &size);
    CHECK(file != NULL && size > 256);
    if (file == NULL || size <= 256) {
        printf("statefiletest: %d failures\n", failures + 1);
        return 1;
    }
    CHECK(memcmp(file, "XGSTATE", 8) == 0);
    CHECK(file[8] == STATE_FORMAT && file[9] == 0 && file[10] == 0 && file[11] == 0);
    CHECK(file[12] == 0 && file[13] == 1 && file[14] == 0 && file[15] == 0); /* 256 */
    CHECK(file[220] == 1 && file[221] == 0 && file[222] == 0 && file[223] == 0);
    uint64_t bias = 0; /* the process's load bias at byte 232 (statefile.c H_IMAGE) */
    for (int i = 0; i < 8; i++) bias |= (uint64_t)file[232 + i] << (8 * i);
    CHECK(bias == (uint64_t)stateImageBias());

    /* The image's identity: known, stable, in hex; at the link addresses the build id itself (ELF). */
    const uint8_t* image = stateImageId();
    CHECK(image != NULL && strlen(stateImageIdText()) == 32 && stateImageId() == image);
#ifndef _WIN32
    CHECK(image != NULL && (memcmp(image, stateBuildId(), 16) == 0) == (stateImageBias() == 0));
#endif

    /* The header and the thumbnail. */
    StateHeader r;
    uint8_t* thumbBack = NULL;
    memset(&r, 0x5A, sizeof r);
    CHECK(stateFileReadHeader(path, &r, &thumbBack));
    CHECK(r.engine == 1);
    CHECK(memcmp(r.buildId, h.buildId, 16) == 0);
    CHECK(strcmp(r.region, "JP") == 0);
    CHECK(r.disc == 2);
    CHECK(strcmp(r.serial, h.serial) == 0);
    CHECK(r.sectors == h.sectors);
    CHECK(r.vblank == h.vblank);
    CHECK(r.savedAt == h.savedAt);
    CHECK(r.playTime == h.playTime);
    CHECK(r.mode == h.mode);
    CHECK(r.place == h.place);
    CHECK(strcmp(r.label, h.label) == 0);
    CHECK(r.flags == (h.flags | STATE_FLAG_SIGNED));
    CHECK(r.dumpFrames == h.dumpFrames);
    CHECK(r.thumbW == THUMB_W && r.thumbH == THUMB_H);
    CHECK(r.bodySize == BODY_SIZE);
    CHECK(r.bodyHash == h.bodyHash);
    CHECK(strcmp(r.appVersion, "9.8.7-synth") == 0);
    CHECK(r.imageBias == (uint64_t)stateImageBias());
    CHECK(r.discId == h.discId && strcmp(r.discName, h.discName) == 0);
    /* An older reader's label: the shown characters to their NUL, the record after it. */
    CHECK(strlen((const char*)file + 84) == strlen(h.label) && file[84 + STATE_LABEL_SHOWN] == 0 &&
          memcmp(file + 84 + STATE_LABEL_SHOWN + 1, "XGD1", 4) == 0);
    CHECK(thumbBack != NULL && memcmp(thumbBack, thumb, sizeof thumb) == 0);
    free(thumbBack);

    /* The slot note reads the same metadata without requesting preview pixels. */
    StateHeader slotNote = {0};
    CHECK(stateFileReadHeader(path, &slotNote, NULL));
    CHECK(memcmp(slotNote.buildId, r.buildId, sizeof r.buildId) == 0);
    CHECK(strcmp(slotNote.region, r.region) == 0);
    CHECK(slotNote.disc == r.disc);
    CHECK(strcmp(slotNote.serial, r.serial) == 0);
    CHECK(slotNote.sectors == r.sectors);
    CHECK(slotNote.vblank == r.vblank);
    CHECK(slotNote.savedAt == r.savedAt);
    CHECK(slotNote.playTime == r.playTime);
    CHECK(slotNote.mode == r.mode);
    CHECK(slotNote.place == r.place);
    CHECK(strcmp(slotNote.label, r.label) == 0);
    CHECK(slotNote.flags == r.flags);
    CHECK(slotNote.dumpFrames == r.dumpFrames);
    CHECK(slotNote.thumbW == r.thumbW && slotNote.thumbW == THUMB_W);
    CHECK(slotNote.thumbH == r.thumbH && slotNote.thumbH == THUMB_H);
    CHECK(slotNote.bodySize == r.bodySize);
    CHECK(slotNote.bodyHash == r.bodyHash);
    CHECK(slotNote.engine == r.engine);
    CHECK(strcmp(slotNote.appVersion, r.appVersion) == 0);
    CHECK(slotNote.imageBias == r.imageBias);
    CHECK(slotNote.discId == r.discId);
    CHECK(strcmp(slotNote.discName, r.discName) == 0);

    /* The disc record leaves all 47 visible label bytes available. */
    {
        char boundaryPath[1100];
        snprintf(boundaryPath, sizeof boundaryPath, "%s-label-boundary.xgs", base);
        StateHeader boundary = h;
        memset(boundary.label, 'a', STATE_LABEL_SHOWN - 1);
        boundary.label[STATE_LABEL_SHOWN - 1] = 'Z';
        boundary.label[STATE_LABEL_SHOWN] = '\0';
        int wrote = stateFileWrite(boundaryPath, &boundary, thumb, body, why, sizeof why);
        CHECK(wrote);
        if (wrote) {
            StateHeader header;
            int headerRead = stateFileReadHeader(boundaryPath, &header, NULL);
            CHECK(headerRead);
            if (headerRead) {
                CHECK(header.label[STATE_LABEL_SHOWN - 1] == 'Z');
                CHECK(memcmp(header.label, boundary.label, STATE_LABEL_SHOWN) == 0);
                CHECK(header.label[STATE_LABEL_SHOWN] == '\0');
            }
        }
        CHECK(SDL_RemovePath(boundaryPath) || !wrote);
    }

    {
        /* No record (files from before it): 0 and "". */
        StateHeader none = h;
        none.discId = 0;
        char older[1200];
        snprintf(older, sizeof older, "%s.older", path);
        CHECK(stateFileWrite(older, &none, thumb, body, why, sizeof why));
        memset(&r, 0x5A, sizeof r);
        uint8_t* olderThumb = NULL;
        CHECK(stateFileReadHeader(older, &r, &olderThumb));
        free(olderThumb);
        CHECK(r.discId == 0 && r.discName[0] == '\0' && strcmp(r.label, h.label) == 0);
        SDL_RemovePath(older);
    }

    /* A legacy label can occupy the disc record's bytes, including its marker. */
    {
        char legacyPath[1100];
        snprintf(legacyPath, sizeof legacyPath, "%s-legacy-label.xgs", base);
        const char suffix[] = "XGD1 legacy text";
        char label[sizeof h.label] = {0};
        memset(label, 'a', STATE_LABEL_SHOWN + 1);
        memcpy(label + STATE_LABEL_SHOWN + 1, suffix, sizeof suffix);
        const size_t labelSize = STATE_LABEL_SHOWN + 1 + sizeof suffix;

        /* Patch the synthetic file because the current writer clears the label tail. */
        uint8_t* legacy = malloc(size);
        CHECK(legacy != NULL);
        if (legacy != NULL) {
            memcpy(legacy, file, size);
            memcpy(legacy + H_LABEL, label, sizeof label);
            put(legacyPath, legacy, size);
            free(legacy);

            StateHeader header;
            CHECK(stateFileReadHeader(legacyPath, &header, NULL) &&
                  memcmp(header.label, label, labelSize) == 0 &&
                  header.discId == 0 && header.discName[0] == '\0');

            StateFileImage held;
            CHECK(stateFileImageRead(legacyPath, &held, why, sizeof why) &&
                  memcmp(held.header.label, label, labelSize) == 0 &&
                  held.header.discId == 0 && held.header.discName[0] == '\0');
            stateFileImageFree(&held);
            CHECK(SDL_RemovePath(legacyPath));
        }
    }

    /* The whole state: the same header, the body intact. */
    uint8_t* bodyBack = NULL;
    memset(&r, 0x5A, sizeof r);
    CHECK(stateFileRead(path, &r, &bodyBack, why, sizeof why));
    CHECK(r.engine == 1);
    CHECK(strcmp(r.region, "JP") == 0 && r.disc == 2);
    CHECK(strcmp(r.label, h.label) == 0 && strcmp(r.appVersion, h.appVersion) == 0);
    CHECK(r.bodySize == BODY_SIZE);
    CHECK(bodyBack != NULL && memcmp(bodyBack, body, BODY_SIZE) == 0);
    free(bodyBack);
    cutBodyCheck(base, &h, thumb, file, size);
    hostileHeaderCheck(base, file, size);

    /* With no thumbnail, the writer clears the fixture's nonzero dimensions. */
    {
        char noThumb[1100];
        snprintf(noThumb, sizeof noThumb, "%s-no-thumbnail.xgs", base);
        int wrote = stateFileWrite(noThumb, &h, NULL, body, why, sizeof why);
        CHECK(wrote);
        if (wrote) {
            uint8_t sentinel;
            uint8_t* noThumbBack = &sentinel;
            StateHeader header = {.thumbW = THUMB_W, .thumbH = THUMB_H};
            int headerRead = stateFileReadHeader(noThumb, &header, &noThumbBack);
            CHECK(headerRead);
            if (headerRead) {
                CHECK(noThumbBack == NULL);
                CHECK(header.thumbW == 0 && header.thumbH == 0);
                CHECK(header.engine == h.engine);
                CHECK(strcmp(header.region, h.region) == 0 && header.disc == h.disc);
                CHECK(strcmp(header.appVersion, h.appVersion) == 0 && strcmp(header.label, h.label) == 0);
                CHECK(header.bodySize == h.bodySize && header.bodyHash == h.bodyHash);
            }
            if (noThumbBack != &sentinel) free(noThumbBack);

            StateHeader whole = {.thumbW = THUMB_W, .thumbH = THUMB_H};
            uint8_t* noThumbBody = NULL;
            int wholeRead = stateFileRead(noThumb, &whole, &noThumbBody, why, sizeof why);
            CHECK(wholeRead);
            if (wholeRead) {
                CHECK(whole.thumbW == 0 && whole.thumbH == 0);
                CHECK(whole.engine == h.engine);
                CHECK(strcmp(whole.region, h.region) == 0 && whole.disc == h.disc);
                CHECK(strcmp(whole.appVersion, h.appVersion) == 0 && strcmp(whole.label, h.label) == 0);
                CHECK(whole.bodySize == h.bodySize && whole.bodyHash == h.bodyHash);
                CHECK(noThumbBody != NULL && whole.bodySize == BODY_SIZE && memcmp(noThumbBody, body, BODY_SIZE) == 0);
            }
            free(noThumbBody);
        }
        CHECK(SDL_RemovePath(noThumb) || !wrote);
    }

    /* Previews up to 320x240 unpack verbatim; larger previews (e.g. 513x700) are ignored by stateFileReadHeader
     * while the header and body still read cleanly. */
    {
        enum { OK_W = 320, OK_H = 240, BIG_W = 513, BIG_H = 700 };
        static uint8_t okPreview[OK_W * OK_H * 3];
        static uint8_t bigPreview[BIG_W * BIG_H * 3];
        for (size_t i = 0; i < sizeof okPreview; i++) okPreview[i] = (uint8_t)(i * 17 + 5);
        for (size_t y = 0; y < BIG_H; y++) {
            for (size_t x = 0; x < BIG_W; x++) {
                size_t pixel = (y * BIG_W + x) * 3;
                bigPreview[pixel] = (uint8_t)x;
                bigPreview[pixel + 1] = (uint8_t)y;
                bigPreview[pixel + 2] = (uint8_t)((x >> 8) | ((y >> 8) << 2));
            }
        }

        char previewPath[1100];
        snprintf(previewPath, sizeof previewPath, "%s-wide-preview.xgs", base);
        uint8_t taggedBody[64];
        size_t taggedSize = appendChunk(taggedBody, "test.slot", "original slot body", sizeof "original slot body" - 1);
        StateHeader previewHeader = h;
        previewHeader.thumbW = OK_W;
        previewHeader.thumbH = OK_H;
        previewHeader.bodySize = taggedSize;
        previewHeader.bodyHash = stateHash(taggedBody, taggedSize, 0);
        int wrote = stateFileWrite(previewPath, &previewHeader, okPreview, taggedBody, why, sizeof why);
        CHECK(wrote);
        if (wrote) {
            StateHeader decoded = {0};
            uint8_t* previewBack = NULL;
            int headerRead = stateFileReadHeader(previewPath, &decoded, &previewBack);
            CHECK(headerRead && decoded.thumbW == OK_W && decoded.thumbH == OK_H && previewBack != NULL &&
                  memcmp(previewBack, okPreview, sizeof okPreview) == 0);
            free(previewBack);
        }

        previewHeader.thumbW = BIG_W;
        previewHeader.thumbH = BIG_H;
        wrote = stateFileWrite(previewPath, &previewHeader, bigPreview, taggedBody, why, sizeof why);
        CHECK(wrote);
        if (wrote) {
            StateHeader decoded = {0};
            uint8_t* previewBack = (uint8_t*)1;
            int headerRead = stateFileReadHeader(previewPath, &decoded, &previewBack);
            CHECK(headerRead && decoded.thumbW == BIG_W && decoded.thumbH == BIG_H && previewBack == NULL);

            StateHeader whole = {0};
            uint8_t* loaded = NULL;
            CHECK(stateFileRead(previewPath, &whole, &loaded, why, sizeof why) &&
                  loaded != NULL && whole.bodySize == taggedSize && whole.bodyHash == previewHeader.bodyHash &&
                  memcmp(loaded, taggedBody, taggedSize) == 0);
            free(loaded);
        }
        CHECK(SDL_RemovePath(previewPath) || !wrote);
    }

    /* Another magic; another format version (STATE_FORMAT + 1). */
    refused("bad magic", badMagic, file, size, 0, "XGSX", 4); /* "XGSXATE" */
    char format[4] = {(char)(STATE_FORMAT + 1), 0, 0, 0};
    refused("bad format", badFormat, file, size, 8, format, sizeof format);

    char badLimits[1100];
    snprintf(badLimits, sizeof badLimits, "%s-header-limits.xgs", base);
    uint8_t field[8];
    /* The fixed header must declare 256 bytes and all 256 must be present. */
    put64(field, 255);
    refused("declared header size 255", badLimits, file, size, 12, field, 4);
    put64(field, 257);
    refused("declared header size 257", badLimits, file, size, 12, field, 4);
    put(badLimits, file, 255);
    checkRefusedFile("header cut at 255 bytes", badLimits);

    put64(field, 1025);
    refused("preview width 1025", badLimits, file, size, H_THUMBW, field, 4);
    refused("preview height 1025", badLimits, file, size, H_THUMBH, field, 4);
    put64(field, (1ull << 27) + 1);
    refused("decoded body size 128 MiB plus one", badLimits, file, size, H_BODY, field, sizeof field);
    put64(field, (1ull << 31) + 1);
    refused("decoded body size 2 GiB plus one", badLimits, file, size, H_BODY, field, sizeof field);

    /* All three readers still accept the original file. */
    CHECK(stateFileReadHeader(path, &r, NULL) && r.bodySize == BODY_SIZE && r.bodyHash == h.bodyHash);
    StateFileImage original;
    CHECK(stateFileImageRead(path, &original, why, sizeof why));
    stateFileImageFree(&original);
    bodyBack = NULL;
    CHECK(stateFileRead(path, &r, &bodyBack, why, sizeof why) && bodyBack != NULL &&
          r.bodySize == BODY_SIZE && memcmp(bodyBack, body, BODY_SIZE) == 0);
    free(bodyBack);

    /* A portable slot: the same state with a trailer. */
    StatePortable port;
    memset(&port, 0, sizeof port);
    port.schemaHash = 0x0123456789ABCDEFull;
    stateDigest((const uint8_t*)"test-schema-digest", 18, port.schemaDigest);
    port.safePoint = 0x10E;
    CHECK(statePortableString(&port, 0x9A0010, (const uint8_t*)"second", 6));
    CHECK(statePortableString(&port, 0x92D000, (const uint8_t*)"first", 5));
    CHECK(statePortableString(&port, 0x9A0010, (const uint8_t*)"again", 5)); /* the same address: the first kept */
    CHECK(statePortableString(&port, 0xF00000, (const uint8_t*)"", 0));      /* an empty string */
    static uint8_t longText[STATE_STRING_MAX + 1];
    CHECK(!statePortableString(&port, 0xF00008, longText, sizeof longText)); /* past the cap: refused */
    statePortableSortStrings(&port);
    CHECK(port.stringCount == 3);
    const uint8_t* text = NULL;
    size_t len = 0;
    CHECK(statePortableStringAt(&port, 0x92D000, &text, &len) && len == 5 && memcmp(text, "first", 5) == 0);
    CHECK(statePortableStringAt(&port, 0x9A0010, &text, &len) && len == 6 && memcmp(text, "second", 6) == 0);
    CHECK(statePortableStringAt(&port, 0xF00000, &text, &len) && len == 0);
    CHECK(!statePortableStringAt(&port, 0x92D001, &text, &len)); /* inside a string: no entry of its own */

    char portPath[1100];
    snprintf(portPath, sizeof portPath, "%s-portable.xgs", base);
    h.flags = STATE_FLAG_STEPPED | STATE_FLAG_PORTABLE; /* (the writer sets the flag by the trailer, whatever h says) */
    CHECK(stateFileWrite(portPath, &h, thumb, body, why, sizeof why));
    StatePortable back;
    CHECK(stateFileReadHeader(portPath, &r, NULL) && r.flags == (STATE_FLAG_STEPPED | STATE_FLAG_SIGNED)); /* none written: no portable flag */
    CHECK(!stateFileReadPortable(portPath, &back, why, sizeof why) && strstr(why, "no trailer") != NULL);
    h.flags = STATE_FLAG_STEPPED;
    CHECK(stateFileWritePortable(portPath, &h, thumb, body, &port, why, sizeof why));
    size_t portSize = 0;
    uint8_t* portFile = SDL_LoadFile(portPath, &portSize);
    CHECK(portFile != NULL && portSize > size);
    /* the same packed thumbnail and body (XGSIGN and XGMAC cover the trailer and flags too) */
    size_t thumbEnd = 256 + le32(file + 216);
    size_t signAt = thumbEnd - 56 - 160;
    CHECK(portFile != NULL && memcmp(portFile + 256, file + 256, signAt - 256) == 0 &&
          memcmp(portFile + thumbEnd, file + thumbEnd, size - thumbEnd) == 0);
    CHECK(portFile != NULL && memcmp(portFile + size, "XGCANON", 8) == 0);           /* then the trailer */
    CHECK(stateFileReadHeader(portPath, &r, NULL) &&
          r.flags == (STATE_FLAG_STEPPED | STATE_FLAG_PORTABLE | STATE_FLAG_SIGNED));
    bodyBack = NULL;
    CHECK(stateFileRead(portPath, &r, &bodyBack, why, sizeof why)); /* the plain reader: the body, the trailer unseen */
    CHECK(bodyBack != NULL && memcmp(bodyBack, body, BODY_SIZE) == 0);
    free(bodyBack);
    CHECK(stateFileReadPortable(portPath, &back, why, sizeof why));
    CHECK(back.schemaHash == port.schemaHash && back.safePoint == 0x10E && back.stringCount == 3);
    CHECK(statePortableStringAt(&back, 0x9A0010, &text, &len) && len == 6 && memcmp(text, "second", 6) == 0);
    CHECK(statePortableStringAt(&back, 0x92D000, &text, &len) && len == 5 && memcmp(text, "first", 5) == 0);
    CHECK(statePortableStringAt(&back, 0xF00000, &text, &len) && len == 0);
    statePortableFree(&back);
    StateFileImage portImage;
    int imageRead = stateFileImageRead(portPath, &portImage, why, sizeof why);
    CHECK(imageRead);
    if (imageRead) {
        CHECK(stateFileImagePortable(&portImage, &back, why, sizeof why));
        CHECK(back.schemaHash == port.schemaHash && back.safePoint == 0x10E && back.stringCount == 3);
        CHECK(statePortableStringAt(&back, 0x92D000, &text, &len) && len == 5 && memcmp(text, "first", 5) == 0);
        CHECK(statePortableStringAt(&back, 0x9A0010, &text, &len) && len == 6 && memcmp(text, "second", 6) == 0);
        CHECK(statePortableStringAt(&back, 0xF00000, &text, &len) && len == 0);
        statePortableFree(&back);
    }
    stateFileImageFree(&portImage);
    heldPortableImageCheck(base, &h, thumb, body);
    /* a byte of the trailer changed, the trailer cut, a byte past it: refused; the body still reads */
    if (portFile != NULL) {
        for (int k = 0; k < 3; k++) {
            uint8_t* bad = malloc(portSize + 1);
            CHECK(bad != NULL);
            if (bad == NULL) break;
            memcpy(bad, portFile, portSize);
            size_t n = portSize;
            if (k == 0) bad[size + 30] ^= 0x40;  /* the safe point */
            if (k == 1) n = portSize - 5;        /* cut */
            if (k == 2) bad[n++] = 0;            /* one byte too many */
            put(portPath, bad, n);
            free(bad);
            CHECK(!stateFileReadPortable(portPath, &back, why, sizeof why) && strstr(why, "damaged") != NULL);
            CHECK(back.strings == NULL && back.stringCount == 0);
            bodyBack = NULL;
            CHECK(stateFileRead(portPath, &r, &bodyBack, why, sizeof why));
            free(bodyBack);
        }
        /* Duplicate the first address and keep the trailer checksum valid. */
        const size_t first = 40, second = first + 12 + sizeof "first" - 1;
        CHECK(portSize >= size && portSize - size >= second + 12 + 8);
        if (portSize >= size && portSize - size >= second + 12 + 8) {
            uint8_t* bad = malloc(portSize);
            CHECK(bad != NULL);
            if (bad != NULL) {
                memcpy(bad, portFile, portSize);
                uint8_t* trailer = bad + size;
                size_t checksum = portSize - size - 8;
                memcpy(trailer + second, trailer + first, 8);
                put64(trailer + checksum, stateHash(trailer, checksum, 0));
                put(portPath, bad, portSize);
                free(bad);

                imageRead = stateFileImageRead(portPath, &portImage, why, sizeof why);
                CHECK(imageRead);
                if (imageRead) {
                    CHECK(!stateFileImagePortable(&portImage, &back, why, sizeof why) &&
                          strstr(why, "its trailer is damaged") != NULL);
                    CHECK(back.strings == NULL && back.stringCount == 0);
                    statePortableFree(&back);
                    bodyBack = NULL;
                    CHECK(stateFileImageBody(&portImage, 0, &r, &bodyBack, why, sizeof why));
                    CHECK(bodyBack != NULL && r.bodySize == BODY_SIZE && memcmp(bodyBack, body, BODY_SIZE) == 0);
                    free(bodyBack);
                }
                stateFileImageFree(&portImage);
                CHECK(!stateFileReadPortable(portPath, &back, why, sizeof why) && strstr(why, "damaged") != NULL);
                CHECK(back.strings == NULL && back.stringCount == 0);
                statePortableFree(&back);
            }
        }
        SDL_free(portFile);
    }
    exactChecks(portPath, &h, thumb, body, &port);
    wideSnapshotChecks(portPath, &h, &port);
    CHECK(SDL_RemovePath(portPath));
    statePortableFree(&port);

    /* Cross both initial allocations, then look up every string in both tables. */
    {
        enum { STRING_COUNT = 80 };
        const uint64_t firstAddr = 0x1000000;
        const uint64_t stride = 0x2000;
        StatePortable grown = {0};
        StatePortable decoded = {0};
        uint8_t expected[STATE_STRING_MAX];
        size_t lengths[STRING_COUNT];
        size_t poolSize = 0;
        for (size_t i = 0; i < STRING_COUNT; i++) {
            /* 37 is coprime with 80, so each index is visited once. */
            size_t index = (37 * i + 11) % STRING_COUNT;
            size_t length = index == 40 ? STATE_STRING_MAX : 16 + index;
            lengths[index] = length;
            poolSize += length + 1;
            memset(expected, '!' + (int)index, length);
            CHECK(statePortableString(&grown, firstAddr + stride * index, expected, length));
        }
        statePortableSortStrings(&grown);

        int wrote = stateFileWritePortable(portPath, &h, thumb, body, &grown, why, sizeof why);
        CHECK(wrote);
        CHECK(wrote && stateFileReadPortable(portPath, &decoded, why, sizeof why));
        StatePortable* tables[] = {&grown, &decoded};
        for (size_t table = 0; table < sizeof tables / sizeof tables[0]; table++) {
            CHECK(tables[table]->stringCount == STRING_COUNT);
            CHECK(tables[table]->poolSize == poolSize);
            for (size_t index = 0; index < STRING_COUNT; index++) {
                size_t length = lengths[index];
                memset(expected, '!' + (int)index, length);
                const uint8_t* actual = NULL;
                size_t actualLength = 0;
                CHECK(statePortableStringAt(tables[table], firstAddr + stride * index, &actual, &actualLength) &&
                      actualLength == length && memcmp(actual, expected, length) == 0 && actual[length] == 0);
            }
            statePortableFree(tables[table]);
        }
        CHECK(SDL_RemovePath(portPath) || !wrote);
    }

    /* A schema filed in a folder of its own, as the save folder's schemas/ holds them. */
    char schemaPath[1200];
    snprintf(schemaPath, sizeof schemaPath, "%s-schemas/0123456789abcdef.xgschema", base);
    static const char json[] = "{\"version\": \"us\", \"types\": {}}";
    CHECK(stateSchemaFileWrite(schemaPath, (const uint8_t*)json, strlen(json), why, sizeof why));
    uint8_t* jsonBack = NULL;
    size_t jsonSize = 0;
    CHECK(stateSchemaFileRead(schemaPath, &jsonBack, &jsonSize, why, sizeof why));
    CHECK(jsonBack != NULL && jsonSize == strlen(json) && memcmp(jsonBack, json, jsonSize) == 0);
    CHECK(jsonBack != NULL && jsonBack[jsonSize] == 0);
    free(jsonBack);
    /* filed by this installation: its MAC beside it; a changed MAC, or none, is not this installation's */
    {
        int trusted = 0;
        char macPath[1300];
        snprintf(macPath, sizeof macPath, "%s.mac", schemaPath);
        CHECK(stateSchemaFileReadTrusted(schemaPath, &jsonBack, &jsonSize, &trusted, why, sizeof why) && trusted);
        free(jsonBack);
        size_t macSize = 0;
        uint8_t* mac = SDL_LoadFile(macPath, &macSize);
        CHECK(mac != NULL && macSize == 48 && memcmp(mac, "XGSMAC", 6) == 0);
        if (mac != NULL && macSize == 48) {
            mac[40] ^= 1;
            put(macPath, mac, macSize);
            CHECK(stateSchemaFileReadTrusted(schemaPath, &jsonBack, &jsonSize, &trusted, why, sizeof why) && !trusted);
            free(jsonBack);
            mac[40] ^= 1;
            /* Non-zero reserved bytes (12..15) in schema .mac must be rejected. */
            mac[12] = 1;
            put(macPath, mac, macSize);
            CHECK(stateSchemaFileReadTrusted(schemaPath, &jsonBack, &jsonSize, &trusted, why, sizeof why) && !trusted);
            free(jsonBack);
            mac[12] = 0;
            put(macPath, mac, macSize);
        }
        SDL_free(mac);
    }
    size_t packedSize = 0;
    uint8_t* packed = SDL_LoadFile(schemaPath, &packedSize);
    CHECK(packed != NULL && packedSize > 16 && memcmp(packed, "XGSCHEMA", 8) == 0 && packed[8] == strlen(json));
    if (packed != NULL && packedSize > 20) {
        /* another raw size, then a cut stream: refused (a changed byte of a stored block reads back: the
         * schema's hash, its file name, is checked by its reader, stateportable.c) */
        packed[8] ^= 1;
        put(schemaPath, packed, packedSize);
        CHECK(!stateSchemaFileRead(schemaPath, &jsonBack, &jsonSize, why, sizeof why) && jsonBack == NULL);
        packed[8] ^= 1;
        put(schemaPath, packed, packedSize - 3);
        CHECK(!stateSchemaFileRead(schemaPath, &jsonBack, &jsonSize, why, sizeof why) && jsonBack == NULL);
    }
    SDL_free(packed);
    CHECK(SDL_RemovePath(schemaPath));
    snprintf(tmp, sizeof tmp, "%s.mac", schemaPath);
    CHECK(SDL_RemovePath(tmp));
    snprintf(schemaPath, sizeof schemaPath, "%s-schemas", base);
    CHECK(SDL_RemovePath(schemaPath));

    /* Portable header reader (lightweight, 40 bytes) and POSIX special-file/symlink defenses. */
    {
        char phPath[1100];
        snprintf(phPath, sizeof phPath, "%s-phead.xgs", base);
        StatePortable pp = {.schemaHash = UINT64_C(0xFEDCBA9876543210), .safePoint = 0x222};
        CHECK(stateFileWritePortable(phPath, &h, NULL, body, &pp, why, sizeof why));
        uint64_t sh = 0;
        int32_t sp = 0;
        CHECK(stateFileReadPortableHeader(phPath, &sh, &sp, why, sizeof why) &&
              sh == UINT64_C(0xFEDCBA9876543210) && sp == 0x222);
        StateFileImage img;
        CHECK(stateFileImageRead(phPath, &img, why, sizeof why));
        sh = 0;
        sp = 0;
        CHECK(stateFileImagePortableHeader(&img, &sh, &sp, why, sizeof why) &&
              sh == UINT64_C(0xFEDCBA9876543210) && sp == 0x222);
        stateFileImageFree(&img);
        /* Plain state without portable flag is refused cleanly. */
        CHECK(!stateFileReadPortableHeader(path, &sh, &sp, why, sizeof why) && strcmp(why, "it has no trailer") == 0);
        CHECK(SDL_RemovePath(phPath));
    }
#ifndef _WIN32
    {
        /* A FIFO must not block any reader; a symlink must not be followed on read or .tmp write. */
        char fifo[1100], slink[1100], victim[1100], target[1100], tmpLink[1110];
        snprintf(fifo, sizeof fifo, "%s-fifo.xgs", base);
        snprintf(slink, sizeof slink, "%s-slink.xgs", base);
        snprintf(victim, sizeof victim, "%s-victim.txt", base);
        snprintf(target, sizeof target, "%s-write.xgs", base);
        snprintf(tmpLink, sizeof tmpLink, "%s.tmp", target);
        unlink(fifo);
        if (mkfifo(fifo, 0600) == 0) {
            StateHeader fh;
            StateFileImage fimg;
            uint8_t* j = NULL;
            size_t jn = 0;
            CHECK(!stateFileReadHeader(fifo, &fh, NULL));
            CHECK(!stateFileImageRead(fifo, &fimg, why, sizeof why) && strcmp(why, "the file cannot be read") == 0);
            CHECK(!stateSchemaFileRead(fifo, &j, &jn, why, sizeof why) && j == NULL);
            unlink(fifo);
        }
        unlink(slink);
        if (symlink(path, slink) == 0) {
            StateHeader fh;
            StateFileImage fimg;
            CHECK(!stateFileReadHeader(slink, &fh, NULL));
            CHECK(!stateFileImageRead(slink, &fimg, why, sizeof why) && strcmp(why, "the file cannot be read") == 0);
            unlink(slink);
        }
        static const char guardBytes[] = "DO_NOT_OVERWRITE";
        put(victim, guardBytes, sizeof guardBytes - 1);
        unlink(tmpLink);
        if (symlink(victim, tmpLink) == 0) {
            CHECK(stateFileWrite(target, &h, NULL, body, why, sizeof why));
            size_t vn = 0;
            void* vd = SDL_LoadFile(victim, &vn);
            CHECK(vd != NULL && vn == sizeof guardBytes - 1 && memcmp(vd, guardBytes, vn) == 0);
            SDL_free(vd);
            SDL_RemovePath(target);
            unlink(tmpLink);
        }
        SDL_RemovePath(victim);
    }
#endif

    SDL_free(file);
    sharingChecks(base, &h, thumb, body);
    macChecks(path, base, argv[0], &h, thumb, body);
    compressedBodyCheck(path, &h, thumb);
    storedBodyCheck(path, base, &h, thumb);
    previewDecodeFailureCheck(path, base, &h, thumb);
    multiblockBodyCheck(path, &h, thumb);
    previewOverwriteCheck(base, &h, thumb);
    heldImageCheck(base, &h, thumb);
#ifndef _WIN32
    longPathCheck(base, &h, body);
    keptSlotCheck(base, &h, thumb);
#endif
#if !defined(_WIN32) && !defined(__APPLE__)
    longPathsRefused(base, argv[0]);
#endif
    CHECK(SDL_RemovePath(path));
    CHECK(!SDL_GetPathInfo(path, NULL) && !SDL_GetPathInfo(badMagic, NULL) && !SDL_GetPathInfo(badFormat, NULL));
    SDL_RemovePath(keyPath);

    if (failures) {
        printf("statefiletest: %d failures\n", failures);
        return 1;
    }
    printf("statefiletest: ok (header fields, engine byte 220, the load bias, thumbnail, body; bad magic and format "
           "and out-of-range header fields refused; the image id; a portable trailer and its strings, unseen by the plain reader, damaged ones "
           "refused; a slot saved between safe points; a filed schema)\n");
    return 0;
}
