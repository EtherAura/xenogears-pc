/* A made-up boot file and a copy running in PS1 memory, loose and in gzip. */
#include <SDL3/SDL.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "system/ps1addr.h"
#include "system/ps1state.h"
#include "system/ps1unpack.h"

static int checks;
#include "test/check.h"

enum { HEADER = 2048, PROGRAM = 64 * 64, LOAD = 0x16000, LEAD = 319 };
#define ADDRESS (0x80000000u + LOAD)
#define RAM_AT(ram, name) ((ram) + (PS1_##name & (PS1_RAM_SIZE - 1)))

static void put32(uint8_t* p, uint32_t v) {
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (i * 8));
}

static void randomBytes(uint8_t* p, size_t n) {
    uint32_t x = 173;
    for (size_t i = 0; i < n; i++) {
        x = 1664525u * x + 1013904223u;
        p[i] = (uint8_t)(x >> 24);
    }
}

static void fill(uint8_t* ram, const uint8_t* program) {
    memcpy(ram + LOAD, program, PROGRAM);
    put32(RAM_AT(ram, fieldMapNumber), 412);
    put32(RAM_AT(ram, currentParty), 0);
    put32(RAM_AT(ram, currentParty) + 4, 10);
    put32(RAM_AT(ram, currentParty) + 8, 0xFF);
    uint8_t* state = RAM_AT(ram, gameState);
    state[0x231A] = 7; /* last room */
    state[0x1D34] = 3; /* old party */
    put32(state + 0x1924, 7654321);
    state[0x1930 + 82] = 9; /* wrong slot */
    state[0x1930 + 2 * 82] = 1;
    *RAM_AT(ram, g_playTimeHours) = 89;
    *RAM_AT(ram, g_playTimeMinutes) = 54;
    *RAM_AT(ram, g_playTimeSeconds) = 3;
}

static int ranges(void) {
    const uint32_t bases[] = {0, 0x80000000u, 0xA0000000u};
    for (int i = 0; i < 3; i++) {
        uint32_t base = bases[i], last = base + PS1_RAM_SIZE - 1;
        CHECK(ps1Range(base, PS1_RAM_SIZE));
        CHECK(!ps1Range(base, PS1_RAM_SIZE + 1));
        CHECK(ps1Range(last, 1));
        CHECK(!ps1Range(last, 2));
        CHECK(!ps1Range(last + 1, 0));
        CHECK(!ps1Range(base - 1, 1));
        CHECK(!ps1Range(base + 8, SIZE_MAX));
    }
    CHECK(!ps1Range(0xC0000000u, 1));
    CHECK(!ps1Range(0x1F7FFFFCu, 4));
    CHECK(!ps1Range(0x1F801000u, 4));
    CHECK(!ps1Range(0xFFFFFFFDu, 8));
    return 0;
}

static int isReason(const char* why, const char* part) {
    return why && strstr(why, part) && why[strlen(why) - 1] == '.' && !strchr(why, '\n');
}

static int search(const uint8_t* program) {
    /* Exact allocations let ASan check both ends of the first probe. */
    const size_t sizes[] = {0, 1, 63, 64, LOAD, LOAD + 63, LOAD + 64};
    for (size_t i = 0; i < SDL_arraysize(sizes); i++) {
        Ps1StateBytes file = {malloc(sizes[i]), sizes[i]};
        CHECK(file.data || !file.size);
        randomBytes(file.data, file.size);
        if (file.size) CHECK(!ps1StateUnpack(&file));
        else CHECK(isReason(ps1StateUnpack(&file), "cut short"));
        Ps1Memory m = ps1StateFindMemory(file.data, file.size, program, PROGRAM, ADDRESS);
        CHECK(!m.ram && isReason(m.why, "not a Xenogears save state"));
        free(file.data);
    }

    size_t n = 4 * PS1_RAM_SIZE;
    uint8_t* data = calloc(n, 1);
    CHECK(data);
    fill(data, program);
    CHECK(ps1StateFindMemory(data, PS1_RAM_SIZE, program, PROGRAM, ADDRESS).ram == data);
    CHECK(ps1StateFindMemory(data, n, program, PROGRAM, ADDRESS).ram == data);
    CHECK(!ps1StateFindMemory(data, PS1_RAM_SIZE - 1, program, PROGRAM, ADDRESS).ram);
    CHECK(!ps1StateFindMemory(data, n, program, PROGRAM, 0x801FF001).ram);
    CHECK(!ps1StateFindMemory(data, n, program, SIZE_MAX, ADDRESS).ram);
    CHECK(!ps1StateFindMemory(data, n, program, 63, ADDRESS).ram);
    CHECK(isReason(ps1StateFindMemory(data, SIZE_MAX, program, PROGRAM, ADDRESS).why, "too large"));
    memset(data + LOAD, 0, PROGRAM);
    fill(data + LEAD, program);
    CHECK(ps1StateFindMemory(data, PS1_RAM_SIZE + LEAD, program, PROGRAM, LOAD).ram == data + LEAD);
    Ps1Memory m = ps1StateFindMemory(data, PS1_RAM_SIZE + LEAD - 1, program, PROGRAM, ADDRESS);
    CHECK(!m.ram && isReason(m.why, "cut short"));
    m = ps1StateFindMemory(data, LEAD + LOAD + PROGRAM, program, PROGRAM, ADDRESS);
    CHECK(!m.ram && isReason(m.why, "cut short"));
    memset(data + LEAD + LOAD, 0, PROGRAM / 3);
    CHECK(ps1StateFindMemory(data, n, program, PROGRAM, 0xA0000000u + LOAD).ram == data + LEAD);

    /* Two earlier, partial copies include every probe. Only the last has them all. */
    memset(data, 0, n);
    memcpy(data + LOAD, program, PROGRAM / 2);
    memcpy(data + LOAD + PROGRAM + PROGRAM / 2, program + PROGRAM / 2, PROGRAM / 2);
    uint8_t* last = data + n - PS1_RAM_SIZE;
    fill(last, program);
    CHECK(ps1StateFindMemory(data, n, program, PROGRAM, ADDRESS).ram == last);
    memset(data, 0, n);
    memcpy(data + LOAD, program, 23 * 64);
    CHECK(!ps1StateFindMemory(data, n, program, PROGRAM, ADDRESS).ram);
    m = ps1StateFindMemory(data, LOAD + PROGRAM, program, PROGRAM, ADDRESS);
    CHECK(!m.ram && isReason(m.why, "not a Xenogears save state"));
    memcpy(data + LOAD + 23 * 64, program + 23 * 64, 64);
    CHECK(ps1StateFindMemory(data, n, program, PROGRAM, ADDRESS).ram == data);
    m = ps1StateFindMemory(data, LOAD + PROGRAM, program, PROGRAM, ADDRESS);
    CHECK(!m.ram && isReason(m.why, "cut short"));
    uint8_t mostlyBlank[PROGRAM] = {0};
    memcpy(mostlyBlank, program, 23 * 64);
    CHECK(!ps1StateFindMemory(data, n, mostlyBlank, PROGRAM, ADDRESS).ram);

    randomBytes(data, n);
    m = ps1StateFindMemory(data, n, program, PROGRAM, ADDRESS);
    CHECK(!m.ram && isReason(m.why, "not a Xenogears"));
#ifdef VERSION_JP
    const char* serials[] = {"SLUS_006.64", "SLUS_006.69"};
    const char* release = "US save state";
#else
    const char* serials[] = {"SLPS_011.60", "SLPS_011.61"};
    const char* release = "Japanese save state";
#endif
    for (int i = 0; i < 2; i++) {
        memcpy(data + n - 11, serials[i], 11);
        m = ps1StateFindMemory(data, n, program, PROGRAM, ADDRESS);
        CHECK(!m.ram && isReason(m.why, serials[i]));
        m = ps1StateFindMemory(data + n - 11, 11, program, PROGRAM, ADDRESS);
        CHECK(!m.ram && isReason(m.why, release) && strstr(m.why, serials[i]));
    }
    fill(data, program);
    CHECK(ps1StateFindMemory(data, n, program, PROGRAM, ADDRESS).ram == data);
    memcpy(data, serials[0], 11);
    m = ps1StateFindMemory(data, LOAD + PROGRAM, program, PROGRAM, ADDRESS);
    CHECK(!m.ram && isReason(m.why, "cut short"));
    free(data);

    /* The last possible memory in a maximum-size file. */
    data = calloc(PS1_STATE_LIMIT, 1);
    CHECK(data);
    last = data + PS1_STATE_LIMIT - PS1_RAM_SIZE;
    fill(last, program);
    CHECK(ps1StateFindMemory(data, PS1_STATE_LIMIT, program, PROGRAM, ADDRESS).ram == last);
    free(data);
    return 0;
}

/* One gzip member with every optional header field and stored deflate blocks. */
static Ps1StateBytes pack(const uint8_t* data, size_t size) {
    const uint8_t header[] = {31, 139, 8, 31, 0, 0, 0, 0, 0, 255, 5, 0, 'X', 'Y', 1, 0, 42, 'n', 0, 'c', 0};
    size_t n = sizeof header + 2 + size + 5 * ((size + 65534) / 65535) + 8;
    uint8_t* p = malloc(n);
    if (!p) return (Ps1StateBytes){0};
    memcpy(p, header, sizeof header);
    uint32_t crc = SDL_crc32(0, p, sizeof header);
    size_t at = sizeof header;
    p[at++] = (uint8_t)crc;
    p[at++] = (uint8_t)(crc >> 8);
    for (size_t i = 0; i < size;) {
        uint32_t count = size - i > 65535 ? 65535 : (uint32_t)(size - i);
        p[at++] = i + count == size;
        put32(p + at, count | (~count << 16));
        at += 4;
        memcpy(p + at, data + i, count);
        at += count;
        i += count;
    }
    put32(p + at, SDL_crc32(0, data, size));
    put32(p + at + 4, (uint32_t)size);
    return (Ps1StateBytes){p, n};
}

static int compressed(void) {
    const uint8_t small[] = "a small file";
    Ps1StateBytes file = pack(small, sizeof small);
    CHECK(file.data);
    /* Give each prefix its own allocation so ASan sees a read one byte past it. */
    for (size_t n = 0; n < file.size; n++) {
        Ps1StateBytes prefix = {malloc(n ? n : 1), n};
        CHECK(prefix.data);
        memcpy(prefix.data, file.data, n);
        CHECK(ps1StateUnpack(&prefix) != NULL);
        free(prefix.data);
    }
    size_t flip[] = {2, 10, 18, 20, 21, 26, file.size - 8, file.size - 4};
    for (size_t i = 0; i < SDL_arraysize(flip); i++) {
        file.data[flip[i]] ^= 1;
        CHECK(ps1StateUnpack(&file) != NULL);
        file.data[flip[i]] ^= 1;
    }
    file.data[3] ^= 0x80; /* reserved flag */
    CHECK(isReason(ps1StateUnpack(&file), "cannot be read"));
    file.data[3] ^= 0x80;
    put32(file.data + file.size - 4, sizeof small - 1);
    CHECK(isReason(ps1StateUnpack(&file), "cannot be read"));
    put32(file.data + file.size - 4, 1u << 30);
    CHECK(isReason(ps1StateUnpack(&file), "too large"));
    file.size = PS1_STATE_LIMIT + 1;
    CHECK(isReason(ps1StateUnpack(&file), "too large"));
    free(file.data);
    CHECK(isReason(ps1StateRead("missing/ps1statetest.state", &file), "cannot be read") && !file.data);
    return 0;
}

typedef struct {
    const uint8_t* expected;
    const char* reason;
    int calls;
} Reader;

static const char* readRam(const uint8_t* ram, void* context) {
    Reader* r = context;
    r->calls++;
    return memcmp(ram, r->expected, PS1_RAM_SIZE) ? "Wrong memory." : r->reason;
}

static int facts(const uint8_t* program, uint8_t* exe) {
    Ps1StateBytes plain = {calloc(PS1_RAM_SIZE + LEAD, 1), PS1_RAM_SIZE + LEAD};
    CHECK(plain.data);
    uint8_t* ram = plain.data + LEAD;
    fill(ram, program);
    Ps1StateBytes gzip = pack(plain.data, plain.size);
    CHECK(gzip.data);
    /* Concatenated members can split the memory anywhere. The last size
     * alone is too small even for the first member. */
    Ps1StateBytes first = pack(plain.data, plain.size - 17);
    Ps1StateBytes last = pack(plain.data + plain.size - 17, 17);
    CHECK(first.data && last.data);
    Ps1StateBytes both = {malloc(first.size + last.size), first.size + last.size};
    CHECK(both.data);
    memcpy(both.data, first.data, first.size);
    memcpy(both.data + first.size, last.data, last.size);
    free(first.data);
    free(last.data);
    both.data[first.size - 4] ^= 1;
    CHECK(isReason(ps1StateUnpack(&both), "cannot be read"));
    both.data[first.size - 4] ^= 1;
    Ps1StateFacts f;
    /* The unpacker lends the joined RAM to this call alone, even on refusal. */
    Reader reader = {ram, NULL, 0};
    for (int i = 0; i < 2; i++) {
        reader.reason = i ? "Room refused." : NULL;
        CHECK(ps1StateInspectWith(&both, exe, HEADER + PROGRAM, readRam, &reader) == reader.reason);
        CHECK(reader.calls == i + 1);
        CHECK(!ps1StateInspect(&both, exe, HEADER + PROGRAM, &f));
        CHECK(f.field == 412 && f.disc == 2 && f.gold == 7654321 && f.memoryOffset == LEAD);
        CHECK(f.packing[0].kind && !strcmp(f.packing[0].kind, "gzip") && f.packing[0].streams == 2);
        CHECK(!f.packing[1].kind && reader.calls == i + 1);
    }
    Ps1StateBytes* files[] = {&plain, &gzip, &both};
    for (size_t i = 0; i < SDL_arraysize(files); i++) {
        CHECK(!ps1StateUnpack(files[i]));
        CHECK(files[i]->size == plain.size);
        CHECK(!ps1StateInspect(files[i], exe, HEADER + PROGRAM, &f));
        CHECK(f.field == 412 && f.party[0] == 0 && f.party[1] == 10 && f.party[2] == 255);
        CHECK(f.gold == 7654321 && f.hours == 89 && f.minutes == 54 && f.seconds == 3 && f.disc == 2);
    }
    free(both.data);
    free(gzip.data);
    CHECK(isReason(ps1StateInspect(&plain, NULL, 0, &f), "program"));
    CHECK(isReason(ps1StateInspect(&plain, exe, HEADER - 1, &f), "program"));
    CHECK(isReason(ps1StateInspect(&plain, exe, HEADER + PROGRAM - 1, &f), "program"));
    exe[0] ^= 1;
    CHECK(isReason(ps1StateInspect(&plain, exe, HEADER + PROGRAM, &f), "program"));
    exe[0] ^= 1;
    put32(exe + 0x1C, UINT32_MAX);
    CHECK(isReason(ps1StateInspect(&plain, exe, HEADER + PROGRAM, &f), "program"));
    put32(exe + 0x1C, PROGRAM);
    put32(exe + 0x18, 0xFFFFF000u);
    CHECK(isReason(ps1StateInspect(&plain, exe, HEADER + PROGRAM, &f), "program"));
    CHECK(isReason(ps1StateFacts(ram, PS1_RAM_SIZE - 1, &f), "cut short"));

    const struct { uint8_t* at; uint32_t value; } bad[] = {
        {RAM_AT(ram, fieldMapNumber), 730}, {RAM_AT(ram, fieldMapNumber), 0x10001},
        {RAM_AT(ram, currentParty), 11}, {RAM_AT(ram, currentParty) + 8, 0x1FF},
        {RAM_AT(ram, gameState) + 0x1924, 10000000}, {RAM_AT(ram, gameState) + 0x1930 + 164, 0x100},
        {RAM_AT(ram, g_playTimeMinutes), 60}, {RAM_AT(ram, g_playTimeSeconds), 60},
        {RAM_AT(ram, g_playTimeHours), 101}, {RAM_AT(ram, g_playTimeHours), 100},
    };
    for (size_t i = 0; i < SDL_arraysize(bad); i++) {
        uint8_t saved[4];
        memcpy(saved, bad[i].at, 4);
        put32(bad[i].at, bad[i].value);
        CHECK(isReason(ps1StateFacts(ram, PS1_RAM_SIZE, &f), "cannot be read"));
        memcpy(bad[i].at, saved, 4);
    }
    put32(RAM_AT(ram, fieldMapNumber), 0xC000 + 729);
    RAM_AT(ram, gameState)[0x1930 + 164] = 0;
    *RAM_AT(ram, g_playTimeHours) = 100;
    *RAM_AT(ram, g_playTimeSeconds) = *RAM_AT(ram, g_playTimeMinutes) = 0;
    CHECK(!ps1StateFacts(ram, PS1_RAM_SIZE, &f) && f.field == 729 && f.hours == 100 && f.disc == 1);
    free(plain.data);
    return 0;
}

int main(void) {
    uint8_t exe[HEADER + PROGRAM] = {0};
    memcpy(exe, "PS-X EXE", 8);
    put32(exe + 0x18, ADDRESS);
    put32(exe + 0x1C, PROGRAM);
    randomBytes(exe + HEADER, PROGRAM);
    if (ranges() || search(exe + HEADER) || compressed() || facts(exe + HEADER, exe)) return 1;
    printf("ps1statetest: %d checks passed\n", checks);
    return 0;
}
