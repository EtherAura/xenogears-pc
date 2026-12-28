/* Read the game's main memory wherever a PS1 save state kept it (ps1state.h). */
#include "ps1state.h"

#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

#include "main/game_state.h"
#include "ps1addr.h"
#include "ps1unpack.h"

#define RAM_MASK (PS1_RAM_SIZE - 1u)
#define PROBES 64
#define WIDTH 64
#define NEEDED 24

const char ps1Unreadable[] = "The save state cannot be read.";
const char ps1TooLarge[] = "The save state is too large (64 MB maximum).";
const char ps1Cut[] = "The save state is cut short.";
const char ps1NoGame[] = "This is not a Xenogears save state.";
const char ps1BadProgram[] = "The game's program cannot be read from the disc.";

/* Neither the file nor its copy of main memory need be aligned. */
static uint16_t rd16(const uint8_t* p) {
    return (uint16_t)(p[0] | p[1] << 8);
}

static uint32_t rd32(const uint8_t* p) {
    return rd16(p) | (uint32_t)rd16(p + 2) << 16;
}

int ps1Range(uint32_t address, size_t size) {
    uint32_t base = address & ~RAM_MASK;
    return (base == 0 || base == 0x80000000u || base == 0xA0000000u) && size <= PS1_RAM_SIZE - (address & RAM_MASK);
}

const char* ps1StateRead(const char* path, Ps1StateBytes* file) {
    *file = (Ps1StateBytes){0};
    SDL_IOStream* in = SDL_IOFromFile(path, "rb");
    if (in == NULL) return ps1Unreadable;
    Sint64 n = SDL_GetIOSize(in);
    const char* why = NULL;
    if (n < 0) why = ps1Unreadable;
    else if (n == 0) why = ps1Cut;
    else if (n > PS1_STATE_LIMIT) why = ps1TooLarge;
    else {
        file->size = (size_t)n;
        file->data = malloc(file->size);
        if (file->data == NULL || SDL_ReadIO(in, file->data, file->size) != file->size) {
            free(file->data);
            *file = (Ps1StateBytes){0};
            why = ps1Unreadable;
        }
    }
    SDL_CloseIO(in);
    return why;
}

/* Only a boot serial can identify the other release without its disc. */
static const char* otherRelease(const uint8_t* data, size_t size) {
    for (size_t i = 0; i + 11 <= size; i++) {
        if (data[i] != 'S') continue;
#ifdef VERSION_JP
        if (!memcmp(data + i, "SLUS_006.64", 11)) return "This is a US save state (SLUS_006.64).";
        if (!memcmp(data + i, "SLUS_006.69", 11)) return "This is a US save state (SLUS_006.69).";
#else
        if (!memcmp(data + i, "SLPS_011.60", 11)) return "This is a Japanese save state (SLPS_011.60).";
        if (!memcmp(data + i, "SLPS_011.61", 11)) return "This is a Japanese save state (SLPS_011.61).";
#endif
    }
    return NULL;
}

typedef struct Probe {
    uint32_t hash;
    size_t offset;
    struct Probe* next;
} Probe;

Ps1Memory ps1StateFindMemory(const uint8_t* data, size_t size, const uint8_t* program, size_t programSize,
                             uint32_t loadAddress) {
    if (size > PS1_STATE_LIMIT) return (Ps1Memory){NULL, ps1TooLarge};
    if (programSize < PROBES * WIDTH || !ps1Range(loadAddress, programSize)) return (Ps1Memory){NULL, ps1BadProgram};

    /* A rolling hash finds all 64 probes in one pass. Check the bytes on
     * every hit, including later copies of a probe that matched before. */
    enum { MULTIPLIER = 16777619, BUCKETS = 1024 };
    Probe probes[PROBES], *table[BUCKETS] = {0};
    int usable = 0;
    for (int i = 0; i < PROBES; i++) {
        size_t offset = i * (programSize - WIDTH) / (PROBES - 1);
        const uint8_t* p = program + offset;
        if (memcmp(p, p + 1, WIDTH - 1) == 0) continue;
        uint32_t hash = 0;
        for (int j = 0; j < WIDTH; j++) hash = hash * MULTIPLIER + p[j];
        unsigned bucket = hash % BUCKETS;
        probes[i] = (Probe){hash, offset, table[bucket]};
        table[bucket] = &probes[i];
        usable++;
    }

    size_t load = loadAddress & RAM_MASK;
    const uint8_t* best = NULL;
    int most = NEEDED - 1, truncated = 0;
    if (usable >= NEEDED && size >= load + WIDTH) {
        /* A start receives all its votes within 2 MB, so reuse its counter
         * when the window reaches the next start that far ahead. */
        uint8_t* votes = malloc(PS1_RAM_SIZE);
        if (votes == NULL) return (Ps1Memory){NULL, ps1Unreadable};
        uint32_t hash = 0, power = 1;
        for (int j = 0; j < WIDTH; j++) {
            hash = hash * MULTIPLIER + data[load + j];
            power *= MULTIPLIER;
        }
        for (size_t i = load; i <= size - WIDTH; i++) {
            if (i > load) hash = hash * MULTIPLIER + data[i + WIDTH - 1] - power * data[i - 1];
            size_t origin = i - load;
            votes[origin & RAM_MASK] = 0;
            for (const Probe* p = table[hash % BUCKETS]; p; p = p->next) {
                if (p->hash != hash || origin < p->offset || memcmp(data + i, program + p->offset, WIDTH)) continue;
                size_t start = origin - p->offset;
                int count = ++votes[start & RAM_MASK];
                if (size - start < PS1_RAM_SIZE) {
                    if (count >= NEEDED) truncated = 1;
                } else if (count > most) {
                    best = data + start;
                    most = count;
                }
            }
            if (most == usable) break;
        }
        free(votes);
    }
    if (best) return (Ps1Memory){best, NULL};
    if (truncated && size < PS1_RAM_SIZE) return (Ps1Memory){NULL, ps1Cut};
    const char* other = otherRelease(data, size);
    return (Ps1Memory){NULL, other ? other : truncated ? ps1Cut : ps1NoGame};
}

static const uint8_t* atAddress(const uint8_t* ram, uint32_t address, size_t bytes) {
    return ps1Range(address, bytes) ? ram + (address & RAM_MASK) : NULL;
}

/* The unpacker still owns the bytes at the point where it asks for facts. */
static _Thread_local Ps1StateReader reader;
static _Thread_local void* readerContext;

const char* ps1StateFacts(const uint8_t* ram, size_t size, Ps1StateFacts* out) {
    _Static_assert(sizeof(GameState) == 0x2358, "PS1 game state layout");
    if (size < PS1_RAM_SIZE) return ps1Cut;
    if (reader) return reader(ram, readerContext);
    const uint8_t* state = atAddress(ram, PS1_gameState, sizeof(GameState));
    const uint8_t* field = atAddress(ram, PS1_fieldMapNumber, 4);
    const uint8_t* party = atAddress(ram, PS1_currentParty, 3 * 4);
    const uint8_t* hours = atAddress(ram, PS1_g_playTimeHours, 1);
    const uint8_t* minutes = atAddress(ram, PS1_g_playTimeMinutes, 1);
    const uint8_t* seconds = atAddress(ram, PS1_g_playTimeSeconds, 1);
    if (!state || !field || !party || !hours || !minutes || !seconds) return ps1Unreadable;

    Ps1StateFacts facts = {0};
    facts.packing[0].kind = "plain";
    /* The top two bits of a field id are flags. The live party uses words,
     * unlike the three bytes the game keeps in its save. */
    facts.field = rd32(field) & ~0xC000u;
    if (facts.field >= 730) return ps1Unreadable;
    for (int i = 0; i < 3; i++) {
        unsigned id = rd32(party + i * 4);
        if (id > 10 && id != 0xFF) return ps1Unreadable;
        facts.party[i] = id;
    }
    facts.gold = rd32(state + offsetof(GameState, m1924_gold));
    /* The menu saves the zero-based disc number in u16 slot 82. */
    facts.disc = 1u + rd16(state + offsetof(GameState, m1930_fieldVarsBackup[82]));
    if (facts.gold > 9999999 || facts.disc > 2) return ps1Unreadable;
    facts.hours = *hours;
    facts.minutes = *minutes;
    facts.seconds = *seconds;
    /* incrementPlayTime stops at 100:00:00. */
    if (*minutes >= 60 || *seconds >= 60 || *hours > 100 || (*hours == 100 && (*minutes || *seconds))) return ps1Unreadable;
    *out = facts;
    return NULL;
}

const char* ps1StateInspect(const Ps1StateBytes* state, const uint8_t* exe, size_t exeSize, Ps1StateFacts* out) {
    if (!exe || exeSize < 2048 || memcmp(exe, "PS-X EXE", 8)) return ps1BadProgram;
    uint32_t load = rd32(exe + 0x18), bytes = rd32(exe + 0x1C);
    if (bytes > exeSize - 2048) return ps1BadProgram;
    return ps1StateSearch(state, exe + 2048, bytes, load, out);
}

const char* ps1StateInspectWith(const Ps1StateBytes* state, const uint8_t* exe, size_t exeSize,
                                Ps1StateReader read, void* context) {
    Ps1StateFacts scratch = {0};
    reader = read;
    readerContext = context;
    const char* why = ps1StateInspect(state, exe, exeSize, &scratch);
    reader = NULL;
    readerContext = NULL;
    return why;
}
