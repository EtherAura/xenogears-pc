/*
 * Save state files (statefile.h).
 *
 * The build id: a state holds return addresses, pointers to statics and the
 * stack, so it loads only in an executable whose code and data sit where they
 * sat. The id hashes the code itself and every allocated section's name,
 * address and size (identical code at the same address reaches every object
 * at the same address). A rebuild that changes neither keeps its states; any
 * other refuses them, with a message.
 *
 * The image id: the same at the image's link addresses, over what loads (no
 * debug sections), so that tools/state_schema.py gets it from the file, before
 * or after the debug information is stripped, and a state schema can say
 * which image it describes wherever that image is loaded.
 */

#ifndef _WIN32
#define _GNU_SOURCE 1 /* dl_iterate_phdr (link.h) */
#else
#define _CRT_RAND_S /* rand_s: the system's random source (the state key) */
#endif
#include "statefile.h"
#include "env.h"

#include <SDL3/SDL.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../third_party/monocypher/monocypher.h" /* keyed BLAKE2b: the states' MAC */
#include "release.h"
#include "settings.h"
#include "statecodec.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <io.h>
#include <windows.h>
#else
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <link.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#define MAGIC "XGSTATE"
#define HEADER_SIZE 256
#define STATE_BODY_MAX (128ull << 20)
#define STATE_FILE_MAX (128ull << 20)
#define STATE_THUMB_MAX_W 320
#define STATE_THUMB_MAX_H 240
#define STATE_SCHEMA_FILE_MAX (STATE_SCHEMA_MOST + (1u << 16))

/* ---- the build id ---------------------------------------------------------------- */

static uint8_t buildId[16];
static char buildText[33];
static int buildKnown;
static uintptr_t imageBias;
static uint8_t imageId[16];
static char imageText[33];
static int imageKnown; /* 1 known, -1 unknown (the sections could not be read) */

static void idMix(uint64_t* a, uint64_t* b, const void* data, size_t n) {
    *a = stateHash(data, n, *a);
    *b = stateHash(data, n, *b ^ 0x5851F42D4C957F2Dull);
}

#ifdef _WIN32
static const IMAGE_NT_HEADERS* peHeaders(const unsigned char** base) {
    *base = (const unsigned char*)GetModuleHandleW(NULL);
    const IMAGE_DOS_HEADER* dos = (const IMAGE_DOS_HEADER*)*base;
    return (const IMAGE_NT_HEADERS*)(*base + dos->e_lfanew);
}

/* The executable's complete section table, and its preferred base from disk. */
static const IMAGE_SECTION_HEADER* peTable;
static int peCount = -1; /* unknown */
static uintptr_t pePreferredBase;
static int pePreferredKnown;

/* The loader can overwrite ImageBase with the actual address. Read the preferred base from disk before
 * main, so the same bias is available even when the game is parked on its own stacks. A large section
 * table can also extend past the mapped headers (for example, with debug sections for both engines).
 * In that case use the file's table, after checking the PE header through the fields preceding ImageBase
 * and all the complete section entries that are mapped. */
__attribute__((constructor)) static void imageBiasInit(void) {
    const unsigned char* base;
    const IMAGE_NT_HEADERS* nt = peHeaders(&base);
    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    int n = nt->FileHeader.NumberOfSections;
    size_t at = (size_t)((const unsigned char*)sec - base), size = (size_t)n * sizeof *sec;
    size_t mapped = nt->OptionalHeader.SizeOfHeaders;
    if (n > 0 && sec[0].VirtualAddress < mapped) {
        mapped = sec[0].VirtualAddress; /* (the table is in address order: the first section is the lowest) */
    }
    int tableMapped = at + size <= mapped;
    if (tableMapped) {
        peTable = sec;
        peCount = n;
    }
    wchar_t path[1024];
    DWORD len = GetModuleFileNameW(NULL, path, (DWORD)(sizeof path / sizeof path[0]));
    HANDLE f = len > 0 && len < sizeof path / sizeof path[0]
                   ? CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                                 OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL)
                   : INVALID_HANDLE_VALUE;
    unsigned char* bytes = f != INVALID_HANDLE_VALUE ? malloc(at + size) : NULL;
    DWORD got = 0;
    size_t header = (size_t)((const unsigned char*)nt - base);
    size_t preferred = (size_t)((const unsigned char*)&nt->OptionalHeader.ImageBase - base);
    size_t held = mapped > at ? (mapped - at) / sizeof *sec : 0; /* complete entries in memory */
    int ok = bytes != NULL && at + size <= 0xFFFFFFFFu && ReadFile(f, bytes, (DWORD)(at + size), &got, NULL) &&
             got == at + size && memcmp(bytes + header, nt, preferred - header) == 0 &&
             memcmp(bytes + at, sec, tableMapped ? size : held * sizeof *sec) == 0;
    if (f != INVALID_HANDLE_VALUE) {
        CloseHandle(f);
    }
    if (ok) {
        memcpy(&pePreferredBase, bytes + preferred, sizeof pePreferredBase);
        pePreferredKnown = 1;
        imageBias = (uintptr_t)base - pePreferredBase;
    }
    if (ok && !tableMapped) {
        peTable = (const IMAGE_SECTION_HEADER*)(bytes + at);
        peCount = n;
    } else {
        free(bytes);
    }
}

static int computeId(uint64_t* a, uint64_t* b) {
    const unsigned char* base;
    peHeaders(&base);
    const IMAGE_SECTION_HEADER* sec = peTable;
    if (peCount < 0) {
        return 0;
    }
    uint64_t imageBase = (uint64_t)(uintptr_t)base;
    idMix(a, b, &imageBase, sizeof(imageBase));
    for (int i = 0; i < peCount; i++) {
        uint32_t where[3] = {sec[i].VirtualAddress, sec[i].Misc.VirtualSize, sec[i].Characteristics};
        idMix(a, b, sec[i].Name, 8);
        idMix(a, b, where, sizeof(where));
        if (sec[i].Characteristics & IMAGE_SCN_CNT_CODE) {
            idMix(a, b, base + sec[i].VirtualAddress, sec[i].Misc.VirtualSize);
        }
    }
    return 1;
}

/* The image id (tools/state_schema.py pe_identity): the preferred image base and every section that
 * stays loaded, its place, size and flags (not its name: a long one is an offset into the symbols'
 * string table, which stripping rewrites), and the code. Debug sections are discardable and go
 * with the debug information. */
static int computeImageId(uint64_t* a, uint64_t* b) {
    const unsigned char* base;
    peHeaders(&base);
    const IMAGE_SECTION_HEADER* sec = peTable;
    if (peCount < 0 || !pePreferredKnown) {
        return 0;
    }
    uint64_t preferred = (uint64_t)pePreferredBase;
    idMix(a, b, &preferred, sizeof(preferred));
    for (int i = 0; i < peCount; i++) {
        if (sec[i].Characteristics & IMAGE_SCN_MEM_DISCARDABLE) {
            continue;
        }
        uint32_t where[3] = {sec[i].VirtualAddress, sec[i].Misc.VirtualSize, sec[i].Characteristics};
        idMix(a, b, where, sizeof(where));
        if (sec[i].Characteristics & IMAGE_SCN_CNT_CODE) {
            idMix(a, b, base + sec[i].VirtualAddress, sec[i].Misc.VirtualSize);
        }
    }
    return 1;
}

/* Whether [lo, hi) lies in one readable section of this executable as loaded. */
int stateImageReadable(uint64_t lo, uint64_t hi) {
    const unsigned char* base;
    peHeaders(&base);
    const IMAGE_SECTION_HEADER* sec = peTable;
    if (hi < lo) return 0;
    for (int i = 0; i < peCount; i++) {
        uint64_t at = (uint64_t)(uintptr_t)base + sec[i].VirtualAddress;
        if ((sec[i].Characteristics & IMAGE_SCN_MEM_READ) && lo >= at && hi <= at + sec[i].Misc.VirtualSize) {
            return 1;
        }
    }
    return 0;
}

const char* stateImagePath(void) {
    static char path[1100];
    static int known;
    if (!known) {
        wchar_t wide[1024];
        DWORD n = GetModuleFileNameW(NULL, wide, (DWORD)(sizeof wide / sizeof wide[0]));
        known = n > 0 && n < sizeof wide / sizeof wide[0] &&
                        WideCharToMultiByte(CP_UTF8, 0, wide, -1, path, (int)sizeof path, NULL, NULL) > 0
                    ? 1
                    : -1;
    }
    return known == 1 ? path : NULL;
}
#else
/* The ELF object this code is in (the executable, or the library an Android
 * app loads) and where it sits: its load bias (0 for a non-PIE executable)
 * and the file to read its sections from. */
typedef struct {
    uintptr_t inside, bias;
    const char* path;
    int found;
} SelfObject;

static int findSelf(struct dl_phdr_info* info, size_t size, void* data) {
    (void)size;
    SelfObject* self = data;
    for (int i = 0; i < info->dlpi_phnum; i++) {
        const ElfW(Phdr)* ph = &info->dlpi_phdr[i];
        uintptr_t lo = info->dlpi_addr + ph->p_vaddr;
        if (ph->p_type == PT_LOAD && self->inside >= lo && self->inside < lo + ph->p_memsz) {
            self->bias = info->dlpi_addr;
            self->path = info->dlpi_name != NULL && info->dlpi_name[0] != '\0' ? info->dlpi_name : "/proc/self/exe";
            self->found = 1;
            return 1;
        }
    }
    return 0;
}

static const char* imagePath;

/* The bias, before main (or at the library's load): states record it while
 * the game is parked, on the game's stacks, where a call into the C library
 * would leave this run's host values below the game's frames. */
__attribute__((constructor)) static void imageBiasInit(void) {
    SelfObject self = {.inside = (uintptr_t)&imageBiasInit};
    dl_iterate_phdr(findSelf, &self);
    imageBias = self.found ? self.bias : 0;
    imagePath = self.found ? self.path : NULL; /* the loader's name for it: kept as long as it is loaded */
}

typedef struct {
    uintptr_t inside, lo, hi;
    int readable;
} ReadableQuery;

/* Whether [lo, hi) is in one of this object's PT_LOAD segments that can be read. */
static int findReadable(struct dl_phdr_info* info, size_t size, void* data) {
    (void)size;
    ReadableQuery* q = data;
    int self = 0;
    for (int i = 0; i < info->dlpi_phnum; i++) {
        const ElfW(Phdr)* ph = &info->dlpi_phdr[i];
        uintptr_t lo = info->dlpi_addr + ph->p_vaddr;
        if (ph->p_type == PT_LOAD && q->inside >= lo && q->inside < lo + ph->p_memsz) self = 1;
    }
    if (!self) return 0;
    for (int i = 0; i < info->dlpi_phnum; i++) {
        const ElfW(Phdr)* ph = &info->dlpi_phdr[i];
        uintptr_t lo = info->dlpi_addr + ph->p_vaddr;
        if (ph->p_type == PT_LOAD && (ph->p_flags & PF_R) && q->lo >= lo && q->hi <= lo + ph->p_memsz) q->readable = 1;
    }
    return 1;
}

int stateImageReadable(uint64_t lo, uint64_t hi) {
    ReadableQuery q = {.inside = (uintptr_t)&findReadable, .lo = (uintptr_t)lo, .hi = (uintptr_t)hi};
    if (hi < lo) return 0;
    dl_iterate_phdr(findReadable, &q);
    return q.readable;
}

const char* stateImagePath(void) {
    return imagePath;
}

/* The id of this image loaded at bias (its own: the build id; 0: the image id, as at its link addresses). */
static int elfId(uint64_t bias, uint64_t* a, uint64_t* b) {
    SelfObject self = {.inside = (uintptr_t)&elfId};
    dl_iterate_phdr(findSelf, &self);
    if (!self.found) {
        return 0;
    }
    /* Position-independent code at another address holds other addresses: a
     * non-zero load bias is part of the id (as the image base is on Windows). */
    if (bias != 0) {
        idMix(a, b, &bias, sizeof(bias));
    }
    FILE* f = fopen(self.path, "rb");
    Elf64_Ehdr eh;
    if (f == NULL || fread(&eh, sizeof(eh), 1, f) != 1 || memcmp(eh.e_ident, ELFMAG, SELFMAG) != 0 ||
        eh.e_shentsize != sizeof(Elf64_Shdr) || eh.e_shnum == 0) {
        if (f != NULL) {
            fclose(f);
        }
        return 0;
    }
    Elf64_Shdr* sh = calloc(eh.e_shnum, sizeof(Elf64_Shdr));
    char* names = NULL;
    int ok = sh != NULL && fseek(f, (long)eh.e_shoff, SEEK_SET) == 0 &&
             fread(sh, sizeof(Elf64_Shdr), eh.e_shnum, f) == eh.e_shnum && eh.e_shstrndx < eh.e_shnum;
    if (ok) {
        Elf64_Shdr* strs = &sh[eh.e_shstrndx];
        names = calloc(1, strs->sh_size + 1);
        ok = names != NULL && fseek(f, (long)strs->sh_offset, SEEK_SET) == 0 &&
             fread(names, 1, strs->sh_size, f) == strs->sh_size;
    }
    for (int i = 0; ok && i < eh.e_shnum; i++) {
        if (!(sh[i].sh_flags & SHF_ALLOC)) {
            continue;
        }
        const char* name = sh[i].sh_name < sh[eh.e_shstrndx].sh_size ? names + sh[i].sh_name : "";
        uint64_t where[4] = {sh[i].sh_addr, sh[i].sh_size, sh[i].sh_type, sh[i].sh_flags};
        idMix(a, b, name, strlen(name));
        idMix(a, b, where, sizeof(where));
        if ((sh[i].sh_flags & SHF_EXECINSTR) && sh[i].sh_type == SHT_PROGBITS) {
            /* The code as loaded (position-independent: the file's bytes wherever it is). */
            idMix(a, b, (const void*)(uintptr_t)(self.bias + sh[i].sh_addr), sh[i].sh_size);
        }
    }
    free(names);
    free(sh);
    fclose(f);
    return ok;
}

static int computeId(uint64_t* a, uint64_t* b) {
    return elfId(imageBias, a, b);
}

/* The image id (tools/state_schema.py elf_identity): the build id at the link addresses. Stripping
 * keeps every allocated section's name, place, size, type and flags, and the code. */
static int computeImageId(uint64_t* a, uint64_t* b) {
    return elfId(0, a, b);
}
#endif

const char* stateAppVersion(void) {
    static char version[16];
    static int known;
    if (!known) {
        known = 1;
        char full[128];
        const char* v = envText("XG_APP_VERSION");
        snprintf(full, sizeof full, "%s", v != NULL ? v : "");
        char* dot = strstr(full, ".changes"); /* a development build's mark: no room for it */
        if (dot != NULL) *dot = '\0';
        /* Elsewhere the release file's version (release.h; "" for a development build). */
        const char* chosen = full[0] != '\0' ? full : releaseVersion();
        size_t n = strlen(chosen);
        if (n >= sizeof version) n = sizeof version - 1; /* as the header holds it */
        memcpy(version, chosen, n);
        version[n] = '\0';
    }
    return version;
}

const uint8_t* stateBuildId(void) {
    if (!buildKnown) {
        uint64_t a = 0x243F6A8885A308D3ull, b = 0x13198A2E03707344ull;
        if (!computeId(&a, &b)) {
            fprintf(stderr, "state: cannot read this executable's sections: states get a random id\n");
            a ^= SDL_GetPerformanceCounter();
            b ^= (uint64_t)(uintptr_t)&a;
        }
        for (int i = 0; i < 8; i++) {
            buildId[i] = (uint8_t)(a >> (8 * i));
            buildId[8 + i] = (uint8_t)(b >> (8 * i));
        }
        for (int i = 0; i < 16; i++) {
            snprintf(buildText + 2 * i, 3, "%02x", buildId[i]);
        }
        buildKnown = 1;
    }
    return buildId;
}

uintptr_t stateImageBias(void) {
    return imageBias;
}

const uint8_t* stateImageId(void) {
    if (!imageKnown) {
        uint64_t a = 0x243F6A8885A308D3ull, b = 0x13198A2E03707344ull; /* the build id's seeds */
        imageKnown = computeImageId(&a, &b) ? 1 : -1;
        for (int i = 0; i < 8; i++) {
            imageId[i] = (uint8_t)(a >> (8 * i));
            imageId[8 + i] = (uint8_t)(b >> (8 * i));
        }
        for (int i = 0; i < 16; i++) {
            snprintf(imageText + 2 * i, 3, "%02x", imageId[i]);
        }
        if (imageKnown < 0) {
            imageText[0] = '\0';
        }
    }
    return imageKnown > 0 ? imageId : NULL;
}

const char* stateImageIdText(void) {
    stateImageId();
    return imageText;
}

const char* stateBuildText(void) {
    stateBuildId();
    return buildText;
}

/* ---- the header ------------------------------------------------------------------- */

static void put32(uint8_t* p, uint32_t v) {
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i));
}
static void put64(uint8_t* p, uint64_t v) {
    for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i));
}
static uint32_t get32(const uint8_t* p) {
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) v |= (uint32_t)p[i] << (8 * i);
    return v;
}
static uint64_t get64(const uint8_t* p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; i++) v |= (uint64_t)p[i] << (8 * i);
    return v;
}

#define DISC_MAGIC "XGD1" /* the disc record in the label's tail (headerPack) */
_Static_assert(STATE_LABEL_SHOWN + 1 + 4 + 8 + sizeof(((StateHeader*)0)->discName) == sizeof(((StateHeader*)0)->label),
               "the disc record fills the label's tail");

/* Offsets in the header block (after magic, version and size: 16 bytes). */
enum {
    H_BUILD = 16, H_REGION = 32, H_DISC = 36, H_SERIAL = 40, H_SECTORS = 56, H_VBLANK = 60, H_SAVED = 64,
    H_PLAY = 72, H_MODE = 76, H_PLACE = 80, H_LABEL = 84, H_FLAGS = 180, H_DUMP = 184, H_THUMBW = 192,
    H_THUMBH = 196, H_BODY = 200, H_HASH = 208, H_THUMBPACKED = 216, H_ENGINE = 220, H_BODYPACKED = 224,
    H_IMAGE = 232, H_APPVERSION = 240 /* 16 bytes, to the header's end */
};

static void headerPack(const StateHeader* h, uint32_t thumbPacked, uint64_t bodyPacked, uint8_t out[HEADER_SIZE]) {
    memset(out, 0, HEADER_SIZE);
    memcpy(out, MAGIC, 8);
    put32(out + 8, STATE_FORMAT);
    put32(out + 12, HEADER_SIZE);
    memcpy(out + H_BUILD, h->buildId, 16);
    memcpy(out + H_REGION, h->region, 4);
    put32(out + H_DISC, h->disc);
    memcpy(out + H_SERIAL, h->serial, 16);
    put32(out + H_SECTORS, h->sectors);
    put32(out + H_VBLANK, h->vblank);
    put64(out + H_SAVED, (uint64_t)h->savedAt);
    put32(out + H_PLAY, h->playTime);
    put32(out + H_MODE, (uint32_t)h->mode);
    put32(out + H_PLACE, (uint32_t)h->place);
    memcpy(out + H_LABEL, h->label, sizeof(h->label));
    out[H_LABEL + sizeof(h->label) - 1] = 0;
    /* The disc record in the label's tail (StateHeader.discId): after the label's shown characters and its NUL,
     * where every reader's string ends; "XGD1", the identity (8 bytes), the name (35 characters and a NUL). */
    memset(out + H_LABEL + STATE_LABEL_SHOWN, 0, sizeof(h->label) - STATE_LABEL_SHOWN);
    if (h->discId != 0) {
        uint8_t* tail = out + H_LABEL + STATE_LABEL_SHOWN + 1;
        memcpy(tail, DISC_MAGIC, 4);
        put64(tail + 4, h->discId);
        memcpy(tail + 12, h->discName, sizeof(h->discName) - 1);
    }
    put32(out + H_FLAGS, h->flags);
    put64(out + H_DUMP, h->dumpFrames);
    put32(out + H_THUMBW, h->thumbW);
    put32(out + H_THUMBH, h->thumbH);
    put64(out + H_BODY, h->bodySize);
    put64(out + H_HASH, h->bodyHash);
    put32(out + H_THUMBPACKED, thumbPacked);
    put32(out + H_ENGINE, h->engine); /* system/engine.h; 0 in files from before it: the Original */
    put64(out + H_BODYPACKED, bodyPacked);
    /* For tools (statecheck.py): the image's load bias, which the build id
     * holds too (a PIE or a library at other addresses is another build to a
     * state); 0 in files from before it. */
    put64(out + H_IMAGE, (uint64_t)stateImageBias());
    /* The app's version (stateAppVersion); zeros in files from before it. */
    memcpy(out + H_APPVERSION, h->appVersion, sizeof(h->appVersion));
    out[H_APPVERSION + sizeof(h->appVersion) - 1] = 0;
}

/* Printable ASCII alone (region, serial, appVersion). */
static void headerAscii(char* out, const uint8_t* in, size_t n) {
    size_t i = 0;
    for (; i + 1 < n && in[i] != 0; i++) {
        unsigned char c = in[i];
        out[i] = c >= 0x20 && c < 0x7F ? (char)c : '?';
    }
    out[i] = '\0';
}

static int isUtf8Cont(uint8_t b) {
    return (b & 0xC0u) == 0x80u;
}

/* A text of a header into its field of n bytes. Lists, questions and messages show it, whoever made the file:
 * ASCII controls, C1 controls, Unicode directional controls and invalid UTF-8 become '?'. */
static void headerText(char* out, const uint8_t* in, size_t n) {
    size_t len = 0;
    while (len + 1 < n && in[len] != 0) {
        len++;
    }
    size_t i = 0, o = 0;
    while (i < len) {
        uint8_t c0 = in[i];
        if (c0 < 0x80) {
            out[o++] = c0 >= 0x20 && c0 != 0x7F ? (char)c0 : '?';
            i++;
        } else if (c0 >= 0xC2 && c0 <= 0xDF && i + 1 < len && isUtf8Cont(in[i + 1])) {
            uint32_t cp = ((uint32_t)(c0 & 0x1Fu) << 6) | (uint32_t)(in[i + 1] & 0x3Fu);
            if ((cp >= 0x80 && cp <= 0x9F) || cp == 0x061C) {
                out[o++] = '?';
            } else {
                out[o++] = (char)c0;
                out[o++] = (char)in[i + 1];
            }
            i += 2;
        } else if (c0 >= 0xE0 && c0 <= 0xEF && i + 2 < len && isUtf8Cont(in[i + 1]) && isUtf8Cont(in[i + 2]) &&
                   (c0 != 0xE0 || in[i + 1] >= 0xA0) && (c0 != 0xED || in[i + 1] <= 0x9F)) {
            uint32_t cp = ((uint32_t)(c0 & 0x0Fu) << 12) | ((uint32_t)(in[i + 1] & 0x3Fu) << 6) |
                          (uint32_t)(in[i + 2] & 0x3Fu);
            if (cp == 0x200E || cp == 0x200F || (cp >= 0x202A && cp <= 0x202E) || (cp >= 0x2066 && cp <= 0x2069)) {
                out[o++] = '?';
            } else {
                out[o++] = (char)c0;
                out[o++] = (char)in[i + 1];
                out[o++] = (char)in[i + 2];
            }
            i += 3;
        } else if (c0 >= 0xF0 && c0 <= 0xF4 && i + 3 < len && isUtf8Cont(in[i + 1]) && isUtf8Cont(in[i + 2]) &&
                   isUtf8Cont(in[i + 3]) && (c0 != 0xF0 || in[i + 1] >= 0x90) && (c0 != 0xF4 || in[i + 1] <= 0x8F)) {
            out[o++] = (char)c0;
            out[o++] = (char)in[i + 1];
            out[o++] = (char)in[i + 2];
            out[o++] = (char)in[i + 3];
            i += 4;
        } else {
            out[o++] = '?';
            i++;
        }
    }
    out[o] = '\0';
}

static int headerUnpack(const uint8_t in[HEADER_SIZE], StateHeader* h, uint32_t* thumbPacked, uint64_t* bodyPacked) {
    if (memcmp(in, MAGIC, 8) != 0 || get32(in + 8) != STATE_FORMAT || get32(in + 12) != HEADER_SIZE) {
        return 0;
    }
    memset(h, 0, sizeof(*h));
    memcpy(h->buildId, in + H_BUILD, 16);
    headerAscii(h->region, in + H_REGION, sizeof(h->region));
    h->disc = get32(in + H_DISC);
    headerAscii(h->serial, in + H_SERIAL, sizeof(h->serial));
    h->sectors = get32(in + H_SECTORS);
    h->vblank = get32(in + H_VBLANK);
    h->savedAt = (int64_t)get64(in + H_SAVED);
    h->playTime = get32(in + H_PLAY);
    h->mode = (int32_t)get32(in + H_MODE);
    h->place = (int32_t)get32(in + H_PLACE);
    const uint8_t* tail = in + H_LABEL + STATE_LABEL_SHOWN + 1;
    if (in[H_LABEL + STATE_LABEL_SHOWN] == 0 && memcmp(tail, DISC_MAGIC, 4) == 0) {
        headerText(h->label, in + H_LABEL, STATE_LABEL_SHOWN + 1);
        h->discId = get64(tail + 4);
        headerText(h->discName, tail + 12, sizeof(h->discName));
    } else {
        headerText(h->label, in + H_LABEL, sizeof(h->label));
    }
    h->flags = get32(in + H_FLAGS);
    h->dumpFrames = get64(in + H_DUMP);
    h->thumbW = get32(in + H_THUMBW);
    h->thumbH = get32(in + H_THUMBH);
    h->bodySize = get64(in + H_BODY);
    h->bodyHash = get64(in + H_HASH);
    *thumbPacked = get32(in + H_THUMBPACKED);
    h->engine = get32(in + H_ENGINE);
    *bodyPacked = get64(in + H_BODYPACKED);
    headerAscii(h->appVersion, in + H_APPVERSION, sizeof(h->appVersion));
    h->imageBias = get64(in + H_IMAGE);
    if (h->thumbW > 1024 || h->thumbH > 1024 || h->bodySize > STATE_BODY_MAX ||
        *bodyPacked > statePackBound((size_t)h->bodySize)) {
        return 0;
    }
    return 1;
}

/* Whether snprintf, which returned n, had room for the whole path in `size` bytes. One that does not fit is
 * refused: cut, it would name another file or folder. */
static int pathWhole(int n, size_t size) {
    return n >= 0 && (size_t)n < size;
}

/* Opens a regular file for reading without blocking on a FIFO or following a symlink. */
static FILE* openRegularRead(const char* path, int* errOut) {
#if !defined(_WIN32) && !defined(XG_STATE_FUZZ_IO)
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) {
        if (errOut != NULL) *errOut = errno;
        return NULL;
    }
    struct stat st;
    if (fstat(fd, &st) != 0) {
        int e = errno;
        close(fd);
        if (errOut != NULL) *errOut = e;
        return NULL;
    }
    if (!S_ISREG(st.st_mode)) {
        close(fd);
        if (errOut != NULL) *errOut = EINVAL;
        return NULL;
    }
    int flags = fcntl(fd, F_GETFL);
    if (flags >= 0) {
        (void)fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
    }
    FILE* f = fdopen(fd, "rb");
    if (f == NULL) {
        int e = errno;
        close(fd);
        if (errOut != NULL) *errOut = e;
    }
    return f;
#else
    FILE* f = fopen(path, "rb");
    if (f == NULL && errOut != NULL) {
        *errOut = errno;
    }
    return f;
#endif
}

/* Creates a fresh temporary file for writing without following an existing symlink. */
static FILE* openTempWrite(const char* tmp) {
#if !defined(_WIN32) && !defined(XG_STATE_FUZZ_IO)
    (void)unlink(tmp);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) {
        return NULL;
    }
    FILE* f = fdopen(fd, "wb");
    if (f == NULL) {
        close(fd);
    }
    return f;
#else
    return fopen(tmp, "wb");
#endif
}

/* ---- writing to disk: flushed before a file takes its name ------------------------------ */

/* The file's bytes on the disk before it is renamed over a state (xg-89ft.32): a crash or a
 * power loss after the rename then finds the whole new file, not an empty one. Closes f. */
static int flushClose(FILE* f) {
    int ok = fflush(f) == 0;
#ifdef _WIN32
    ok = ok && FlushFileBuffers((HANDLE)_get_osfhandle(_fileno(f)));
#else
    ok = ok && fsync(fileno(f)) == 0;
#endif
    return fclose(f) == 0 && ok;
}

void stateFileSyncFolder(const char* path) {
#ifdef _WIN32
    (void)path; /* (NTFS journals a rename itself; a folder cannot be flushed through a handle there) */
#else
    char dir[1100];
    snprintf(dir, sizeof dir, "%s", path);
    char* slash = strrchr(dir, '/');
    if (slash == NULL) {
        snprintf(dir, sizeof dir, ".");
    } else if (slash == dir) {
        dir[1] = '\0';
    } else {
        *slash = '\0';
    }
    int fd = open(dir, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        fsync(fd);
        close(fd);
    }
#endif
}

/* ---- this installation's key: the MAC on the states it writes (xg-89ft.5) --------------- */

/*
 * A raw state restores the game's memory and its stack as they were, return addresses and all:
 * loading one is running a program. So the raw path takes only states this installation wrote,
 * known by a MAC (keyed BLAKE2b, Monocypher) over the whole file with a key of its own: 32 random
 * bytes, made at the first need and kept in the settings folder as state.key (only the user may
 * read it; never in a state, never in a log). Every other state, an older one, another machine's
 * or the player's own copy from elsewhere, converts through the canonical path (stateportable.h)
 * or is refused. The schemas this installation files get the same MAC (stateSchemaFileWrite).
 *
 * Where the key is: XG_STATE_KEY (a file; "none": a key for this run only), else beside the
 * settings file, else (XG_SETTINGS=none) in the folder the settings would be in, so that runs of
 * one user (the tests and harnesses run with XG_SETTINGS=none) load each other's states raw.
 * When no key file can be read or made, or its path is too long (keyPath), a key for this run
 * only: its states load raw in this run (the undo state, a quick load) and convert in any other.
 */

#define KEY_SIZE 32
#define KEY_FILE "state.key"

static struct {
    SDL_InitState init;
    uint8_t key[KEY_SIZE];
    int have;       /* a key (the file's, or this run's) */
    int persistent; /* the key file's */
} mac;

/* n bytes from the system's random source; 0 when there is none. */
static int randomBytes(uint8_t* out, size_t n) {
#if defined(_WIN32)
    for (size_t i = 0; i < n; i += 4) {
        unsigned int v;
        if (rand_s(&v) != 0) {
            return 0;
        }
        memcpy(out + i, &v, n - i < 4 ? n - i : 4);
    }
    return 1;
#elif defined(__ANDROID__) || defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
    arc4random_buf(out, n);
    return 1;
#else
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    size_t got = 0;
    while (fd >= 0 && got < n) {
        ssize_t r = read(fd, out + got, n - got);
        if (r <= 0 && !(r < 0 && errno == EINTR)) {
            break;
        }
        got += r > 0 ? (size_t)r : 0;
    }
    if (fd >= 0) {
        close(fd);
    }
    return got == n;
#endif
}

/* Where the key file is; 0 for none (XG_STATE_KEY=none, no folder, or a path too long for its buffer). */
static int keyPath(char* out, size_t size) {
    const char* env = envText("XG_STATE_KEY");
    if (env != NULL) {
        if (strcmp(env, "none") == 0) {
            return 0;
        }
        return pathWhole(snprintf(out, size, "%s", env), size);
    }
    char dir[1100] = "";
    const char* settings = settingsPath();
    if (settings != NULL && settings[0] != '\0') {
        if (!pathWhole(snprintf(dir, sizeof dir, "%s", settings), sizeof dir)) {
            return 0;
        }
        char* slash = strrchr(dir, '/');
#ifdef _WIN32
        char* back = strrchr(dir, '\\');
        if (back != NULL && (slash == NULL || back > slash)) {
            slash = back;
        }
#endif
        if (slash != NULL) {
            slash[1] = '\0';
        } else {
            dir[0] = '\0';
        }
    } else {
        char* pref = userFolder(); /* (made if missing) */
        if (pref == NULL) {
            return 0;
        }
        int whole = pathWhole(snprintf(dir, sizeof dir, "%s", pref), sizeof dir);
        SDL_free(pref);
        if (!whole) {
            return 0;
        }
    }
    return pathWhole(snprintf(out, size, "%s%s", dir, KEY_FILE), size);
}

#ifndef _WIN32
/* The key file's 32 bytes, when it is a regular file of the user's that no one else may read or
 * write. 1 read; 0 none there; -1 there but unusable (why); -2 shorter than a key (why): damaged,
 * or another process's that it is still writing (keyWrite's in-place way). */
static int keyRead(const char* path, uint8_t key[KEY_SIZE], const char** why) {
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) {
        *why = errno == ENOENT ? "" : "it cannot be opened";
        return errno == ENOENT ? 0 : -1;
    }
    struct stat st;
    int got = 0, cut = 0;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        *why = "it is not a file";
    } else if (st.st_uid != geteuid() || (st.st_mode & 077) != 0) {
        *why = "others may read or change it";
    } else if (st.st_size != KEY_SIZE) {
        *why = "it is damaged";
        cut = st.st_size < KEY_SIZE;
    } else {
        while (got < KEY_SIZE) {
            ssize_t r = read(fd, key + got, (size_t)(KEY_SIZE - got));
            if (r <= 0 && !(r < 0 && errno == EINTR)) break;
            got += r > 0 ? (int)r : 0;
        }
        *why = got == KEY_SIZE ? "" : "it cannot be read";
    }
    close(fd);
    return got == KEY_SIZE ? 1 : cut ? -2 : -1;
}

/* keyRead, giving a key file shorter than a key half a second to be finished by the process
 * writing it in place (keyWrite) before it counts as damaged. 1 read; 0 none there; -1 unusable. */
static int keyReadSettled(const char* path, uint8_t key[KEY_SIZE], const char** why) {
    int r = keyRead(path, key, why);
    for (int wait = 0; r == -2 && wait < 50; wait++) {
        SDL_Delay(10);
        r = keyRead(path, key, why);
    }
    return r == -2 ? -1 : r;
}

/* The key into fd, which only the user may read, flushed; closes fd (none: 0). */
static int keyFill(int fd, const uint8_t key[KEY_SIZE]) {
    if (fd < 0) {
        return 0;
    }
    int ok = fchmod(fd, 0600) == 0 && write(fd, key, KEY_SIZE) == KEY_SIZE && fsync(fd) == 0;
    return close(fd) == 0 && ok;
}

#if defined(__linux__) && defined(RENAME_NOREPLACE) && (!defined(__ANDROID__) || __ANDROID_API__ >= 30)
#define KEY_NOREPLACE 1 /* renameat2 (glibc 2.28, Android 11) */
#endif

/* A new key file (only the user may read it); `replace`: over the one that is there. 1 made; 0 not
 * (another process made one first: read that one). Of two processes making the first key, one
 * wins: the key, made whole and flushed under a name of its own, takes the file's name only while
 * no file has it (renameat2 RENAME_NOREPLACE; not link(), which SELinux refuses an Android app,
 * xg-89ft.86). Where that cannot be (another system, or a file system without it), the key is
 * written in place into a file only one process can create (O_EXCL); a reader that meets it short
 * waits for it (keyReadSettled), and one a crash left short is replaced at the next start. */
static int keyWrite(const char* path, const uint8_t key[KEY_SIZE], int replace) {
    int ok = 0, taken = 0;
#ifdef KEY_NOREPLACE
    int whole = 1;
#else
    int whole = replace;
#endif
    if (whole) {
        char tmp[1150];
        snprintf(tmp, sizeof tmp, "%s.%ld.tmp", path, (long)getpid());
        ok = keyFill(open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600), key);
        if (ok && replace) {
            ok = rename(tmp, path) == 0;
        }
#ifdef KEY_NOREPLACE
        else if (ok) {
            ok = renameat2(AT_FDCWD, tmp, AT_FDCWD, path, RENAME_NOREPLACE) == 0;
            taken = !ok && errno == EEXIST;
        }
#endif
        unlink(tmp);
    }
    if (!ok && !replace && !taken) {
        ok = keyFill(open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600), key);
    }
    if (ok) {
        stateFileSyncFolder(path);
    }
    return ok;
}
#endif

static void keyLoad(void) {
    char path[1100];
    if (keyPath(path, sizeof path)) {
#ifdef _WIN32
        /* (the settings folder is the user's own: %APPDATA%) */
        size_t size = 0;
        void* data = SDL_LoadFile(path, &size);
        if (data != NULL && size == KEY_SIZE) {
            memcpy(mac.key, data, KEY_SIZE);
            mac.persistent = 1;
        } else if (randomBytes(mac.key, KEY_SIZE)) {
            char tmp[1150];
            snprintf(tmp, sizeof tmp, "%s.%lu.tmp", path, (unsigned long)GetCurrentProcessId());
            FILE* f = openTempWrite(tmp);
            int ok = f != NULL && fwrite(mac.key, 1, KEY_SIZE, f) == KEY_SIZE;
            ok = f != NULL && flushClose(f) && ok;
            mac.persistent = ok && SDL_RenamePath(tmp, path);
            if (!mac.persistent) {
                SDL_RemovePath(tmp);
            }
            if (data != NULL) {
                fprintf(stderr, "state: the state key file was damaged: a new key\n");
            }
        }
        SDL_free(data);
#else
        const char* why = "";
        int r = keyReadSettled(path, mac.key, &why);
        if (r == 1) {
            mac.persistent = 1;
        } else if (randomBytes(mac.key, KEY_SIZE)) {
            if (r == -1) {
                fprintf(stderr, "state: the state key file (%s) is not usable (%s): a new key\n", path, why);
            }
            if (keyWrite(path, mac.key, r == -1)) {
                mac.persistent = 1;
            } else if (r == 0 && keyReadSettled(path, mac.key, &why) == 1) {
                mac.persistent = 1; /* another process's, made meanwhile */
            }
        }
#endif
    }
    if (mac.persistent) {
        mac.have = 1;
    } else if (randomBytes(mac.key, KEY_SIZE)) {
        mac.have = 1;
        fprintf(stderr, "state: no state key file: this run's saves load raw in this run only\n");
    } else {
        fprintf(stderr, "state: no random source: no state loads raw (each converts)\n");
    }
}

/* This installation's key (or this run's); NULL when there is none. Any thread. */
static const uint8_t* stateKey(void) {
    if (SDL_ShouldInit(&mac.init)) {
        keyLoad();
        SDL_SetInitialized(&mac.init, true);
    }
    return mac.have ? mac.key : NULL;
}

/* The MAC of the bytes `parts` (count of them), with the key, under a name for what they are (a
 * state, a schema: a tag of one is never a tag of the other). */
static void macOf(const uint8_t* key, const char* what, const uint8_t* const* parts, const size_t* sizes, int count,
                  uint8_t tag[STATE_MAC_SIZE]) {
    crypto_blake2b_ctx ctx;
    crypto_blake2b_keyed_init(&ctx, STATE_MAC_SIZE, key, KEY_SIZE);
    crypto_blake2b_update(&ctx, (const uint8_t*)what, strlen(what) + 1);
    for (int i = 0; i < count; i++) {
        if (sizes[i] > 0) {
            crypto_blake2b_update(&ctx, parts[i], sizes[i]);
        }
    }
    crypto_blake2b_final(&ctx, tag);
}

void stateDigest(const uint8_t* data, size_t n, uint8_t out[STATE_MAC_SIZE]) {
    crypto_blake2b(out, STATE_MAC_SIZE, data, n);
}

#define MAC_STATE "xenogears-pc save state 1"
#define MAC_SCHEMA "xenogears-pc state schema 1"

/* A state file's MAC section, in what the header calls the packed thumbnail, after it and after
 * the exact moment's section (statefile.h): "XGMAC\0\0\0", u32 version (1), u32 0, the tag
 * (32 bytes), u64 the section's size (56). */
#define MAC_MAGIC "XGMAC\0\0"
#define MAC_VERSION 1u
#define MAC_SECTION 56
#define MAC_TAG_AT 16

/* ---- the trailer of a portable slot ----------------------------------------------- */

#define TRAILER_MAGIC "XGCANON"
#define TRAILER_VERSION 1u
#define TRAILER_HEAD 24 /* magic, version, 0, the size of what follows */

int statePortableString(StatePortable* p, uint64_t addr, const uint8_t* text, size_t len) {
    if (len > STATE_STRING_MAX) {
        return 0;
    }
    if (p->stringCount == p->stringCap) {
        uint32_t cap = p->stringCap ? p->stringCap * 2 : 64;
        StateString* n = realloc(p->strings, (size_t)cap * sizeof(*n));
        if (n == NULL) {
            return 0;
        }
        p->strings = n;
        p->stringCap = cap;
    }
    if (p->poolSize + len + 1 > p->poolCap) {
        size_t cap = p->poolCap ? p->poolCap : 4096;
        while (cap < p->poolSize + len + 1) {
            cap *= 2;
        }
        uint8_t* n = realloc(p->pool, cap);
        if (n == NULL) {
            return 0;
        }
        p->pool = n;
        p->poolCap = cap;
    }
    StateString* s = &p->strings[p->stringCount++];
    s->addr = addr;
    s->len = (uint32_t)len;
    s->off = (uint32_t)p->poolSize;
    if (len > 0) {
        memcpy(p->pool + p->poolSize, text, len);
    }
    p->pool[p->poolSize + len] = 0;
    p->poolSize += len + 1;
    return 1;
}

static int byAddress(const void* a, const void* b) {
    const StateString* x = a;
    const StateString* y = b;
    if (x->addr != y->addr) {
        return x->addr < y->addr ? -1 : 1;
    }
    return x->off < y->off ? -1 : x->off > y->off; /* the first added first: stable */
}

void statePortableSortStrings(StatePortable* p) {
    if (p->stringCount == 0) {
        return;
    }
    qsort(p->strings, p->stringCount, sizeof(*p->strings), byAddress);
    uint32_t n = 1;
    for (uint32_t i = 1; i < p->stringCount; i++) {
        if (p->strings[i].addr != p->strings[n - 1].addr) {
            p->strings[n++] = p->strings[i];
        }
    }
    p->stringCount = n;
}

int statePortableStringAt(void* user, uint64_t addr, const uint8_t** text, size_t* len) {
    const StatePortable* p = user;
    uint32_t lo = 0, hi = p->stringCount;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (p->strings[mid].addr < addr) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (lo == p->stringCount || p->strings[lo].addr != addr) {
        return 0;
    }
    *text = p->pool + p->strings[lo].off;
    *len = p->strings[lo].len;
    return 1;
}

void statePortableFree(StatePortable* p) {
    free(p->strings);
    free(p->pool);
    memset(p, 0, sizeof(*p));
}

/* The trailer's bytes, malloc'd (the table sorted). */
static uint8_t* trailerPack(const StatePortable* p, size_t* size) {
    size_t n = TRAILER_HEAD + 8 + 4 + 4 + 8;
    for (uint32_t i = 0; i < p->stringCount; i++) {
        n += 12 + p->strings[i].len;
    }
    uint8_t* out = malloc(n);
    if (out == NULL) {
        return NULL;
    }
    memcpy(out, TRAILER_MAGIC, 8);
    put32(out + 8, TRAILER_VERSION);
    put32(out + 12, 0);
    put64(out + 16, n - TRAILER_HEAD);
    put64(out + 24, p->schemaHash);
    put32(out + 32, (uint32_t)p->safePoint);
    put32(out + 36, p->stringCount);
    size_t at = 40;
    for (uint32_t i = 0; i < p->stringCount; i++) {
        put64(out + at, p->strings[i].addr);
        put32(out + at + 8, p->strings[i].len);
        memcpy(out + at + 12, p->pool + p->strings[i].off, p->strings[i].len);
        at += 12 + p->strings[i].len;
    }
    put64(out + at, stateHash(out, at, 0));
    *size = n;
    return out;
}

/* A trailer read back (n bytes from its magic to the file's end); 0 if damaged. */
static int trailerUnpack(const uint8_t* in, size_t n, StatePortable* p) {
    memset(p, 0, sizeof(*p));
    if (n < TRAILER_HEAD + 24 || memcmp(in, TRAILER_MAGIC, 8) != 0 || get32(in + 8) != TRAILER_VERSION ||
        get64(in + 16) != n - TRAILER_HEAD || get64(in + n - 8) != stateHash(in, n - 8, 0)) {
        return 0;
    }
    p->schemaHash = get64(in + 24);
    p->safePoint = (int32_t)get32(in + 32);
    uint32_t count = get32(in + 36);
    size_t at = 40;
    uint64_t last = 0;
    for (uint32_t i = 0; i < count; i++) {
        if (at + 12 > n - 8) {
            statePortableFree(p);
            return 0;
        }
        uint64_t addr = get64(in + at);
        uint32_t len = get32(in + at + 8);
        if (len > STATE_STRING_MAX || at + 12 + len > n - 8 || (i > 0 && addr <= last) ||
            !statePortableString(p, addr, in + at + 12, len)) {
            statePortableFree(p);
            return 0;
        }
        last = addr;
        at += 12 + len;
    }
    if (at != n - 8) {
        statePortableFree(p);
        return 0;
    }
    return 1;
}

/* ---- files ------------------------------------------------------------------------ */

int stateFileWrite(const char* path, const StateHeader* h, const uint8_t* thumb, const uint8_t* body, char* why,
                   size_t whySize) {
    return stateFileWritePortable(path, h, thumb, body, NULL, why, whySize);
}

int stateFileWritePortable(const char* path, const StateHeader* h, const uint8_t* thumb, const uint8_t* body,
                           const StatePortable* portable, char* why, size_t whySize) {
    return stateFileWriteExact(path, h, thumb, body, portable, NULL, NULL, why, whySize);
}

/* ---- the exact moment of a slot saved between safe points ------------------------ */

#define EXACT_MAGIC "XGEXACT"
#define EXACT_VERSION 1u
#define EXACT_HEAD 24 /* magic, version, 0, the size of the state that follows */
#define EXACT_FOOT 8  /* the section's whole size: a reader finds its start from the body's */

/* The section's bytes, malloc'd: a state file's image without a thumbnail. */
static uint8_t* exactPack(const StateHeader* h, const uint8_t* body, size_t* size) {
    size_t bound = statePackBound((size_t)h->bodySize);
    uint8_t* out = malloc(EXACT_HEAD + HEADER_SIZE + bound + EXACT_FOOT);
    if (out == NULL) {
        return NULL;
    }
    size_t bp = statePack(body, (size_t)h->bodySize, out + EXACT_HEAD + HEADER_SIZE);
    StateHeader copy = *h;
    copy.thumbW = copy.thumbH = 0;
    copy.flags &= ~(STATE_FLAG_PORTABLE | STATE_FLAG_EXACT);
    headerPack(&copy, 0, bp, out + EXACT_HEAD);
    size_t n = EXACT_HEAD + HEADER_SIZE + bp + EXACT_FOOT;
    memcpy(out, EXACT_MAGIC, 8);
    put32(out + 8, EXACT_VERSION);
    put32(out + 12, 0);
    put64(out + 16, HEADER_SIZE + bp);
    put64(out + n - EXACT_FOOT, n);
    *size = n;
    return out;
}

int stateFileWriteExact(const char* path, const StateHeader* h, const uint8_t* thumb, const uint8_t* body,
                        const StatePortable* portable, const StateHeader* exact, const uint8_t* exactBody, char* why,
                        size_t whySize) {
    char tmp[1100 + sizeof ".tmp" - 1]; /* room for the suffix even with a full slot path */
    int n = snprintf(tmp, sizeof tmp, "%s.tmp", path);
    if (n < 0 || (size_t)n >= sizeof tmp) {
        snprintf(why, whySize, "the save path is too long");
        return 0;
    }

    size_t thumbRaw = thumb != NULL ? (size_t)h->thumbW * h->thumbH * 3 : 0;
    uint8_t* packedThumb = malloc(statePackBound(thumbRaw));
    uint8_t* packedBody = malloc(statePackBound((size_t)h->bodySize));
    size_t trailerSize = 0, exactSize = 0;
    uint8_t* trailer = portable != NULL ? trailerPack(portable, &trailerSize) : NULL;
    uint8_t* section = exact != NULL ? exactPack(exact, exactBody, &exactSize) : NULL;
    const uint8_t* key = stateKey();
    int ok = 0;

    if (packedThumb != NULL && packedBody != NULL && (portable == NULL || trailer != NULL) &&
        (exact == NULL || section != NULL)) {
        size_t tp = thumbRaw ? statePack(thumb, thumbRaw, packedThumb) : 0;
        size_t bp = statePack(body, (size_t)h->bodySize, packedBody);
        size_t macSize = key != NULL ? MAC_SECTION : 0;
        StateHeader copy = *h;
        if (thumb == NULL) {
            copy.thumbW = copy.thumbH = 0;
        }
        copy.flags = portable != NULL ? copy.flags | STATE_FLAG_PORTABLE : copy.flags & ~STATE_FLAG_PORTABLE;
        copy.flags = exact != NULL ? copy.flags | STATE_FLAG_EXACT : copy.flags & ~STATE_FLAG_EXACT;
        uint8_t head[HEADER_SIZE];
        /* The sections lie in what the header calls the packed thumbnail: a reader that knows
         * nothing of them skips them on its way to the body. */
        headerPack(&copy, (uint32_t)(tp + exactSize + macSize), bp, head);
        /* The MAC over every byte of the file, its own tag as zeros (statefile.h). */
        uint8_t macSection[MAC_SECTION];
        memset(macSection, 0, sizeof macSection);
        memcpy(macSection, MAC_MAGIC, 8);
        put32(macSection + 8, MAC_VERSION);
        put64(macSection + MAC_SECTION - 8, MAC_SECTION);
        if (key != NULL) {
            const uint8_t* parts[] = {head, packedThumb, section, macSection, packedBody, trailer};
            size_t sizes[] = {HEADER_SIZE, tp, exactSize, MAC_SECTION, bp, trailerSize};
            macOf(key, MAC_STATE, parts, sizes, 6, macSection + MAC_TAG_AT);
        }
        FILE* f = openTempWrite(tmp);
        ok = f != NULL && fwrite(head, 1, HEADER_SIZE, f) == HEADER_SIZE && fwrite(packedThumb, 1, tp, f) == tp &&
             (section == NULL || fwrite(section, 1, exactSize, f) == exactSize) &&
             fwrite(macSection, 1, macSize, f) == macSize && fwrite(packedBody, 1, bp, f) == bp &&
             (trailer == NULL || fwrite(trailer, 1, trailerSize, f) == trailerSize);
        if (f != NULL && !flushClose(f)) {
            ok = 0;
        }
        if (!ok) {
            snprintf(why, whySize, "cannot write %s", tmp);
        } else if (!SDL_RenamePath(tmp, path)) {
            snprintf(why, whySize, "cannot replace %s: %s", path, SDL_GetError());
            ok = 0;
        } else {
            stateFileSyncFolder(path);
        }
        if (!ok) {
            SDL_RemovePath(tmp);
        }
    } else {
        snprintf(why, whySize, "out of memory");
    }
    free(packedThumb);
    free(packedBody);
    free(trailer);
    free(section);
    return ok;
}

/* ---- reading: a file on disk, or one read whole ------------------------------------- */

/* Where reads come from: a file (the slot list reads a header and a thumbnail alone), or a file's
 * bytes read whole (a load: what its MAC was checked on is what is loaded). */
typedef struct {
    FILE* f;
    const uint8_t* p;
    uint64_t n;
} Src;

static int srcAt(const Src* s, uint64_t off, void* dst, size_t len) {
    if (s->p != NULL) {
        if (off > s->n || len > s->n - off) {
            return 0;
        }
        memcpy(dst, s->p + off, len);
        return 1;
    }
    return off < (1ull << 31) && fseek(s->f, (long)off, SEEK_SET) == 0 && fread(dst, 1, len, s->f) == len;
}

static uint64_t srcSize(const Src* s) {
    if (s->p != NULL) {
        return s->n;
    }
    long end = fseek(s->f, 0, SEEK_END) == 0 ? ftell(s->f) : -1;
    return end > 0 ? (uint64_t)end : 0;
}

/* A state file's parts: its header, and in what the header calls the packed thumbnail the
 * thumbnail itself, the exact moment's section and the MAC's, when there. */
typedef struct {
    StateHeader h;
    uint32_t tp;       /* the header's packed thumbnail size: the thumbnail and the sections */
    uint64_t bp;       /* the body's packed size */
    uint32_t thumbOwn; /* the thumbnail's own packed bytes */
    uint64_t macAt;    /* the MAC section's offset; 0: none */
    int exact;         /* the moment of the save is there (exactH, its body's place) */
    StateHeader exactH;
    uint64_t exactBodyAt, exactBp;
} Layout;

/* 0 when it is no state file of this format. */
static int layoutRead(const Src* s, Layout* L) {
    uint8_t head[HEADER_SIZE], b[EXACT_HEAD];
    memset(L, 0, sizeof(*L));
    if (!srcAt(s, 0, head, HEADER_SIZE) || !headerUnpack(head, &L->h, &L->tp, &L->bp)) {
        return 0;
    }
    uint64_t end = HEADER_SIZE + (uint64_t)L->tp; /* the thumbnail region's end, then each section's start */
    if (L->tp >= MAC_SECTION && srcAt(s, end - 8, b, 8) && get64(b) == MAC_SECTION &&
        srcAt(s, end - MAC_SECTION, b, 16) && memcmp(b, MAC_MAGIC, 8) == 0 && get32(b + 8) == MAC_VERSION) {
        L->macAt = end - MAC_SECTION;
        end -= MAC_SECTION;
    }
    if ((L->h.flags & STATE_FLAG_EXACT) && end - HEADER_SIZE >= EXACT_HEAD + HEADER_SIZE + EXACT_FOOT &&
        srcAt(s, end - EXACT_FOOT, b, EXACT_FOOT)) {
        uint64_t n = get64(b);
        uint8_t eh[HEADER_SIZE];
        uint32_t tp2;
        uint64_t bp2;
        if (n >= EXACT_HEAD + HEADER_SIZE + EXACT_FOOT && n <= end - HEADER_SIZE && srcAt(s, end - n, b, EXACT_HEAD) &&
            memcmp(b, EXACT_MAGIC, 8) == 0 && get32(b + 8) == EXACT_VERSION &&
            get64(b + 16) == n - EXACT_HEAD - EXACT_FOOT && srcAt(s, end - n + EXACT_HEAD, eh, HEADER_SIZE) &&
            headerUnpack(eh, &L->exactH, &tp2, &bp2)) {
            uint64_t inner = n - EXACT_HEAD - HEADER_SIZE - EXACT_FOOT;
            if ((uint64_t)tp2 <= inner && bp2 == inner - (uint64_t)tp2) {
                L->exact = 1;
                L->exactBodyAt = end - n + EXACT_HEAD + HEADER_SIZE + (uint64_t)tp2;
                L->exactBp = bp2;
                end -= n;
            }
        }
    }
    L->thumbOwn = (uint32_t)(end - HEADER_SIZE);
    return 1;
}

/* Whether the bytes of a state file read whole carry this installation's MAC. */
static int macValid(const uint8_t* p, uint64_t n, const Layout* L) {
    const uint8_t* key = stateKey();
    if (key == NULL || L->macAt == 0 || L->macAt + MAC_SECTION > n) {
        return 0;
    }
    static const uint8_t zero[STATE_MAC_SIZE];
    uint64_t at = L->macAt + MAC_TAG_AT;
    const uint8_t* parts[] = {p, zero, p + at + STATE_MAC_SIZE};
    size_t sizes[] = {(size_t)at, STATE_MAC_SIZE, (size_t)(n - at - STATE_MAC_SIZE)};
    uint8_t tag[STATE_MAC_SIZE];
    macOf(key, MAC_STATE, parts, sizes, 3, tag);
    return crypto_verify32(tag, p + at) == 0;
}

/* A state's body, bp packed bytes at `at`, checked against its header. stored: as it is in the
 * file (a wide snapshot's older chunks left in). Its sizes are the file's own word: no memory is
 * asked for more than the bytes that are there can fill. */
static int readBody(const Src* s, uint64_t at, uint64_t bp, StateHeader* h, uint8_t** body, int stored, char* why,
                    size_t whySize) {
    uint64_t size = srcSize(s);
    if (at > size || bp > size - at) {
        snprintf(why, whySize, "the file is cut short");
        return 0;
    }
    if (h->bodySize / STATE_PACK_RATIO > bp) {
        snprintf(why, whySize, "the file is damaged");
        return 0;
    }
    uint8_t* packed = s->p == NULL ? malloc(bp ? (size_t)bp : 1) : NULL;
    uint8_t* raw = malloc(h->bodySize ? (size_t)h->bodySize : 1);
    const uint8_t* in = s->p != NULL ? s->p + at : packed;
    int ok = raw != NULL && (s->p != NULL || (packed != NULL && srcAt(s, at, packed, (size_t)bp)));
    if (!ok) {
        snprintf(why, whySize, raw == NULL || (s->p == NULL && packed == NULL) ? "out of memory" : "the file is cut short");
    } else if (!stateUnpack(in, (size_t)bp, raw, (size_t)h->bodySize) ||
               stateHash(raw, (size_t)h->bodySize, 0) != h->bodyHash) {
        snprintf(why, whySize, "the file is damaged");
        ok = 0;
    } else if ((h->flags & STATE_FLAG_WIDE_FULL) && !stored) {
        size_t size = stateUnwrapWideBody(raw, (size_t)h->bodySize);
        if (size == 0) {
            snprintf(why, whySize, "its widescreen snapshot is damaged");
            ok = 0;
        } else {
            h->bodySize = size;
            h->bodyHash = stateHash(raw, size, 0);
        }
    }
    free(packed);
    if (!ok) {
        free(raw);
        return 0;
    }
    *body = raw;
    return 1;
}

/* A file opened for reading, its layout read; NULL with why. */
static FILE* openLayout(const char* path, Layout* L, char* why, size_t whySize) {
    int openError = 0;
    FILE* f = openRegularRead(path, &openError);
    if (f == NULL) {
        snprintf(why, whySize, "%s",
                 openError == ENOENT ? "there is no such file" : "the file cannot be read");
        return NULL;
    }
    Src s = {f, NULL, 0};
    if (!layoutRead(&s, L)) {
        fclose(f);
        snprintf(why, whySize, "it is no save state of this format");
        return NULL;
    }
    return f;
}

int stateFileReadHeader(const char* path, StateHeader* h, uint8_t** thumb) {
    Layout L;
    char why[100];
    FILE* f = openLayout(path, &L, why, sizeof why);
    if (f == NULL) {
        return 0;
    }
    *h = L.h;
    if (thumb != NULL) {
        Src s = {f, NULL, 0};
        size_t raw = h->thumbW <= STATE_THUMB_MAX_W && h->thumbH <= STATE_THUMB_MAX_H
                         ? (size_t)h->thumbW * h->thumbH * 3
                         : 0;
        /* (as readBody: the header's sizes are the file's word) */
        int there = raw > 0 && HEADER_SIZE + (uint64_t)L.thumbOwn <= srcSize(&s) &&
                    L.thumbOwn <= statePackBound(raw) && raw / STATE_PACK_RATIO <= L.thumbOwn;
        uint8_t* packed = there ? malloc(L.thumbOwn ? L.thumbOwn : 1) : NULL;
        *thumb = there ? malloc(raw) : NULL;
        if (*thumb != NULL && (packed == NULL || !srcAt(&s, HEADER_SIZE, packed, L.thumbOwn) ||
                               !stateUnpack(packed, L.thumbOwn, *thumb, raw))) {
            free(*thumb);
            *thumb = NULL;
        }
        free(packed);
    }
    fclose(f);
    return 1;
}

static int readMain(const char* path, StateHeader* h, uint8_t** body, int stored, char* why, size_t whySize) {
    Layout L;
    *body = NULL;
    FILE* f = openLayout(path, &L, why, whySize);
    if (f == NULL) {
        return 0;
    }
    Src s = {f, NULL, 0};
    *h = L.h;
    int ok = readBody(&s, HEADER_SIZE + (uint64_t)L.tp, L.bp, h, body, stored, why, whySize);
    fclose(f);
    return ok;
}

int stateFileRead(const char* path, StateHeader* h, uint8_t** body, char* why, size_t whySize) {
    return readMain(path, h, body, 0, why, whySize);
}

int stateFileReadStored(const char* path, StateHeader* h, uint8_t** body, char* why, size_t whySize) {
    return readMain(path, h, body, 1, why, whySize);
}

int stateFileCheckStored(const char* path, char* why, size_t whySize) {
    Layout L;
    FILE* f = openLayout(path, &L, why, whySize);
    if (f == NULL) {
        return 0;
    }
    Src s = {f, NULL, 0};
    uint64_t bodyAt = HEADER_SIZE + (uint64_t)L.tp, end = srcSize(&s);
    if (bodyAt > end || L.bp > end - bodyAt) {
        snprintf(why, whySize, "the file is cut short");
        fclose(f);
        return 0;
    }
    uint8_t* packed = malloc(8 + STATE_PACK_BLOCK);
    uint8_t* raw = malloc(STATE_PACK_BLOCK);
    if (packed == NULL || raw == NULL) {
        free(packed);
        free(raw);
        snprintf(why, whySize, "out of memory");
        fclose(f);
        return 0;
    }
    StateHasher hs;
    stateHashBegin(&hs, 0);
    uint64_t ip = 0, op = 0;
    int ok = 1;
    while (ok && ip < L.bp) {
        if (L.bp - ip < 8 || !srcAt(&s, bodyAt + ip, packed, 8)) {
            ok = 0;
            break;
        }
        uint32_t rlen = get32(packed);
        uint32_t plen = get32(packed + 4);
        if (rlen > STATE_PACK_BLOCK || plen > rlen || plen > L.bp - ip - 8 || rlen > L.h.bodySize - op) {
            ok = 0;
            break;
        }
        if (plen > 0 && !srcAt(&s, bodyAt + ip + 8, packed + 8, plen)) {
            ok = 0;
            break;
        }
        if (!stateUnpack(packed, (size_t)plen + 8, raw, rlen)) {
            ok = 0;
            break;
        }
        stateHashUpdate(&hs, raw, rlen);
        ip += 8 + (uint64_t)plen;
        op += rlen;
    }
    free(packed);
    free(raw);
    fclose(f);
    if (!ok || op != L.h.bodySize || stateHashFinish(&hs) != L.h.bodyHash) {
        snprintf(why, whySize, "the file is damaged");
        return 0;
    }
    return 1;
}

int stateFileReadExactHeader(const char* path, StateHeader* exact) {
    Layout L;
    char why[100];
    FILE* f = openLayout(path, &L, why, sizeof why);
    if (f == NULL) {
        return 0;
    }
    fclose(f);
    if (!L.exact) {
        return 0;
    }
    *exact = L.exactH;
    return 1;
}

int stateFileReadExact(const char* path, StateHeader* exact, uint8_t** body, char* why, size_t whySize) {
    Layout L;
    *body = NULL;
    FILE* f = openLayout(path, &L, why, whySize);
    if (f == NULL) {
        return 0;
    }
    if (!L.exact) {
        fclose(f);
        snprintf(why, whySize, "it has no exact moment");
        return 0;
    }
    Src s = {f, NULL, 0};
    *exact = L.exactH;
    int ok = readBody(&s, L.exactBodyAt, L.exactBp, exact, body, 0, why, whySize);
    fclose(f);
    return ok;
}

static int readPortable(const Src* s, const Layout* L, StatePortable* out, char* why, size_t whySize) {
    memset(out, 0, sizeof(*out));
    if (!(L->h.flags & STATE_FLAG_PORTABLE)) {
        snprintf(why, whySize, "it has no trailer");
        return 0;
    }
    uint64_t bodyAt = HEADER_SIZE + (uint64_t)L->tp, end = srcSize(s);
    if (bodyAt > end || L->bp > end - bodyAt) {
        snprintf(why, whySize, "its trailer is damaged");
        return 0;
    }
    uint64_t at = bodyAt + L->bp;
    size_t n = end > at && end - at < (1ull << 26) ? (size_t)(end - at) : 0;
    uint8_t* data = n ? malloc(n) : NULL;
    int ok = data != NULL && srcAt(s, at, data, n) && trailerUnpack(data, n, out);
    free(data);
    if (!ok) {
        snprintf(why, whySize, "its trailer is damaged");
    }
    return ok;
}

static int readPortableHeader(const Src* s, const Layout* L, uint64_t* schemaHash, int32_t* safePoint, char* why,
                              size_t whySize) {
    if (schemaHash != NULL) *schemaHash = 0;
    if (safePoint != NULL) *safePoint = 0;
    if (!(L->h.flags & STATE_FLAG_PORTABLE)) {
        snprintf(why, whySize, "it has no trailer");
        return 0;
    }
    uint64_t bodyAt = HEADER_SIZE + (uint64_t)L->tp, end = srcSize(s);
    if (bodyAt > end || L->bp > end - bodyAt) {
        snprintf(why, whySize, "its trailer is damaged");
        return 0;
    }
    uint64_t at = bodyAt + L->bp;
    uint64_t n = end - at;
    uint8_t head[40];
    if (n < TRAILER_HEAD + 24 || n >= (1ull << 26) || !srcAt(s, at, head, sizeof head) ||
        memcmp(head, TRAILER_MAGIC, 8) != 0 || get32(head + 8) != TRAILER_VERSION ||
        get64(head + 16) != n - TRAILER_HEAD) {
        snprintf(why, whySize, "its trailer is damaged");
        return 0;
    }
    StateHasher hs;
    stateHashBegin(&hs, 0);
    stateHashUpdate(&hs, head, sizeof head);
    uint8_t buf[4096];
    uint64_t off = at + sizeof head, rem = n - 8 - sizeof head;
    while (rem > 0) {
        size_t take = rem > sizeof buf ? sizeof buf : (size_t)rem;
        if (!srcAt(s, off, buf, take)) {
            snprintf(why, whySize, "its trailer is damaged");
            return 0;
        }
        stateHashUpdate(&hs, buf, take);
        off += take;
        rem -= take;
    }
    uint8_t tail[8];
    if (!srcAt(s, at + n - 8, tail, sizeof tail) || get64(tail) != stateHashFinish(&hs)) {
        snprintf(why, whySize, "its trailer is damaged");
        return 0;
    }
    if (schemaHash != NULL) *schemaHash = get64(head + 24);
    if (safePoint != NULL) *safePoint = (int32_t)get32(head + 32);
    return 1;
}

int stateFileReadPortable(const char* path, StatePortable* out, char* why, size_t whySize) {
    Layout L;
    memset(out, 0, sizeof(*out));
    FILE* f = openLayout(path, &L, why, whySize);
    if (f == NULL) {
        return 0;
    }
    Src s = {f, NULL, 0};
    int ok = readPortable(&s, &L, out, why, whySize);
    fclose(f);
    return ok;
}

int stateFileReadPortableHeader(const char* path, uint64_t* schemaHash, int32_t* safePoint, char* why,
                                size_t whySize) {
    Layout L;
    if (schemaHash != NULL) *schemaHash = 0;
    if (safePoint != NULL) *safePoint = 0;
    FILE* f = openLayout(path, &L, why, whySize);
    if (f == NULL) {
        return 0;
    }
    Src s = {f, NULL, 0};
    int ok = readPortableHeader(&s, &L, schemaHash, safePoint, why, whySize);
    fclose(f);
    return ok;
}

/* ---- a state file read whole: the load ------------------------------------------------ */

struct StateFileImageParts {
    Layout L;
};

int stateFileImageRead(const char* path, StateFileImage* f, char* why, size_t whySize) {
    memset(f, 0, sizeof(*f));
    int openError = 0;
    FILE* in = openRegularRead(path, &openError);
    if (in == NULL) {
        snprintf(why, whySize, "%s",
                 openError == ENOENT ? "there is no such file" : "the file cannot be read");
        return 0;
    }
    long size = fseek(in, 0, SEEK_END) == 0 ? ftell(in) : -1;
    if (size < 0) {
        fclose(in);
        snprintf(why, whySize, "the file cannot be read");
        return 0;
    }
    if ((uint64_t)size > STATE_FILE_MAX) {
        fclose(in);
        snprintf(why, whySize, "the file is too large");
        return 0;
    }
    if (size < HEADER_SIZE) {
        fclose(in);
        snprintf(why, whySize, "it is no save state of this format");
        return 0;
    }
    uint8_t head[HEADER_SIZE];
    if (fseek(in, 0, SEEK_SET) != 0 || fread(head, 1, HEADER_SIZE, in) != HEADER_SIZE) {
        fclose(in);
        snprintf(why, whySize, "the file cannot be read");
        return 0;
    }
    StateHeader h0;
    uint32_t tp0;
    uint64_t bp0;
    if (!headerUnpack(head, &h0, &tp0, &bp0)) {
        fclose(in);
        snprintf(why, whySize, "it is no save state of this format");
        return 0;
    }
    uint8_t* bytes = malloc((size_t)size);
    size_t rem = (size_t)size - HEADER_SIZE;
    int ok = bytes != NULL && (memcpy(bytes, head, HEADER_SIZE), rem == 0 || fread(bytes + HEADER_SIZE, 1, rem, in) == rem);
    fclose(in);
    f->parts = ok ? calloc(1, sizeof(*f->parts)) : NULL;
    Src s = {NULL, bytes, ok ? (uint64_t)size : 0};
    if (f->parts == NULL || !layoutRead(&s, &f->parts->L)) {
        const char* what = "it is no save state of this format";
        if (bytes != NULL && !ok) {
            what = "the file cannot be read";
        } else if (bytes == NULL || (ok && f->parts == NULL)) {
            what = "out of memory";
        }
        snprintf(why, whySize, "%s", what);
        free(bytes);
        free(f->parts);
        f->parts = NULL;
        return 0;
    }
    f->bytes = bytes;
    f->size = (size_t)size;
    f->header = f->parts->L.h;
    f->hasExact = f->parts->L.exact;
    if (f->hasExact) {
        f->exact = f->parts->L.exactH;
    }
    f->trusted = macValid(bytes, (uint64_t)size, &f->parts->L);
    return 1;
}

int stateFileImageBody(const StateFileImage* f, int exact, StateHeader* h, uint8_t** body, char* why,
                       size_t whySize) {
    const Layout* L = &f->parts->L;
    Src s = {NULL, f->bytes, f->size};
    *body = NULL;
    if (exact && !L->exact) {
        snprintf(why, whySize, "it has no exact moment");
        return 0;
    }
    *h = exact ? L->exactH : L->h;
    return readBody(&s, exact ? L->exactBodyAt : HEADER_SIZE + (uint64_t)L->tp, exact ? L->exactBp : L->bp, h, body, 0,
                    why, whySize);
}

int stateFileImageStored(const StateFileImage* f, StateHeader* h, uint8_t** body, char* why, size_t whySize) {
    const Layout* L = &f->parts->L;
    Src s = {NULL, f->bytes, f->size};
    *body = NULL;
    *h = L->h;
    return readBody(&s, HEADER_SIZE + (uint64_t)L->tp, L->bp, h, body, 1, why, whySize);
}

int stateFileImagePortable(const StateFileImage* f, StatePortable* out, char* why, size_t whySize) {
    Src s = {NULL, f->bytes, f->size};
    return readPortable(&s, &f->parts->L, out, why, whySize);
}

int stateFileImagePortableHeader(const StateFileImage* f, uint64_t* schemaHash, int32_t* safePoint, char* why,
                                 size_t whySize) {
    Src s = {NULL, f->bytes, f->size};
    return readPortableHeader(&s, &f->parts->L, schemaHash, safePoint, why, whySize);
}

void stateFileImageFree(StateFileImage* f) {
    free(f->bytes);
    free(f->parts);
    memset(f, 0, sizeof(*f));
}

int stateFileTrusted(const char* path) {
    StateFileImage f;
    char why[100];
    if (!stateFileImageRead(path, &f, why, sizeof why)) {
        return 0;
    }
    int trusted = f.trusted;
    stateFileImageFree(&f);
    return trusted;
}

/* ---- slots ------------------------------------------------------------------------ */

#ifdef VERSION_JP
#define REGION "JP"
#else
#define REGION "US"
#endif

const char* stateDir(void) {
    static char dir[1100];
    static int known;
    if (!known) {
        known = 1;
        const char* env = envText("XG_STATE_DIR");
        const char* settings = settingsPath();
        const char* tooLong = NULL;
        if (env != NULL) {
            if (!pathWhole(snprintf(dir, sizeof dir, "%s", env), sizeof dir)) {
                tooLong = "XG_STATE_DIR";
            }
        } else if (settings != NULL && settings[0] != '\0') {
            if (!pathWhole(snprintf(dir, sizeof dir, "%s", settings), sizeof dir)) {
                tooLong = "the settings file's path";
            } else {
                char* slash = strrchr(dir, '/');
#ifdef _WIN32
                char* back = strrchr(dir, '\\');
                if (back != NULL && (slash == NULL || back > slash)) {
                    slash = back;
                }
#endif
                size_t at = slash != NULL ? (size_t)(slash - dir + 1) : 0;
                if (!pathWhole(snprintf(dir + at, sizeof dir - at, "states/%s", REGION), sizeof dir - at)) {
                    tooLong = "the path of states/" REGION " beside the settings file";
                }
            }
        } else {
            dir[0] = 0;
        }
        if (tooLong != NULL) {
            dir[0] = 0;
            fprintf(stderr, "state: no folder for save states: %s is too long (more than %d bytes)\n", tooLong,
                    (int)sizeof dir - 1);
        } else if (dir[0] != 0 && !SDL_CreateDirectory(dir)) {
            fprintf(stderr, "state: cannot make %s: %s\n", dir, SDL_GetError());
        }
    }
    return dir[0] != 0 ? dir : NULL;
}

int stateSlotPath(int slot, char* out, size_t size) {
    const char* dir = stateDir();
    if (dir == NULL) {
        return 0;
    }
    if (slot == 0) {
        return pathWhole(snprintf(out, size, "%s/undo.xgs", dir), size);
    }
    return pathWhole(snprintf(out, size, "%s/slot%d.xgs", dir, slot), size);
}

/* ---- the schemas of portable slots ------------------------------------------------ */

#define SCHEMA_MAGIC "XGSCHEMA"

/* A filed schema's MAC, beside it (<hash>.xgschema.mac, so that older builds read the schema file
 * as it always was): "XGSMAC\0\0", u32 version (1), u32 0, the tag over the schema file's bytes. */
#define SCHEMA_MAC_MAGIC "XGSMAC\0"
#define SCHEMA_MAC_SIZE (16 + STATE_MAC_SIZE)

static int schemaMacWrite(const char* path, const uint8_t* bytes, size_t n) {
    const uint8_t* key = stateKey();
    char macPath[1120], tmp[1130];
    uint8_t out[SCHEMA_MAC_SIZE];
    if (key == NULL || !pathWhole(snprintf(macPath, sizeof macPath, "%s.mac", path), sizeof macPath) ||
        !pathWhole(snprintf(tmp, sizeof tmp, "%s.tmp", macPath), sizeof tmp)) {
        return 0;
    }
    memset(out, 0, sizeof out);
    memcpy(out, SCHEMA_MAC_MAGIC, 8);
    put32(out + 8, MAC_VERSION);
    const uint8_t* parts[] = {bytes};
    size_t sizes[] = {n};
    macOf(key, MAC_SCHEMA, parts, sizes, 1, out + 16);
    FILE* f = openTempWrite(tmp);
    int ok = f != NULL && fwrite(out, 1, sizeof out, f) == sizeof out;
    ok = f != NULL && flushClose(f) && ok;
    ok = ok && SDL_RenamePath(tmp, macPath);
    if (!ok) {
        SDL_RemovePath(tmp);
    }
    return ok;
}

static int schemaMacValid(const char* path, const uint8_t* bytes, size_t n) {
    const uint8_t* key = stateKey();
    char macPath[1120];
    uint8_t in[SCHEMA_MAC_SIZE], tag[STATE_MAC_SIZE];
    if (key == NULL || !pathWhole(snprintf(macPath, sizeof macPath, "%s.mac", path), sizeof macPath)) {
        return 0;
    }
    FILE* f = openRegularRead(macPath, NULL);
    int ok = f != NULL && fread(in, 1, sizeof in, f) == sizeof in && fgetc(f) == EOF;
    if (f != NULL) {
        fclose(f);
    }
    if (!ok || memcmp(in, SCHEMA_MAC_MAGIC, 8) != 0 || get32(in + 8) != MAC_VERSION) {
        return 0;
    }
    const uint8_t* parts[] = {bytes};
    size_t sizes[] = {n};
    macOf(key, MAC_SCHEMA, parts, sizes, 1, tag);
    return crypto_verify32(tag, in + 16) == 0;
}


int stateSchemaFilePath(uint64_t hash, char* out, size_t size) {
    const char* dir = stateDir();
    if (dir == NULL) {
        return 0;
    }
    return pathWhole(snprintf(out, size, "%s/schemas/%016llx.xgschema", dir, (unsigned long long)hash), size);
}

int stateSchemaFileWrite(const char* path, const uint8_t* json, size_t n, char* why, size_t whySize) {
    char dir[1100], tmp[sizeof dir + sizeof ".tmp" - 1]; /* room for the suffix even with a full schema path */
    if (!pathWhole(snprintf(tmp, sizeof tmp, "%s.tmp", path), sizeof tmp)) {
        snprintf(why, whySize, "the schema's path is too long");
        return 0;
    }
    snprintf(dir, sizeof dir, "%s", path); /* (it fits: with its suffix it fits tmp) */
    char* slash = strrchr(dir, '/');
    if (slash != NULL) {
        *slash = 0;
        SDL_CreateDirectory(dir); /* (fails when it is there) */
    }
    uint8_t* packed = malloc(16 + statePackBound(n));
    if (packed == NULL) {
        snprintf(why, whySize, "out of memory");
        return 0;
    }
    memcpy(packed, SCHEMA_MAGIC, 8);
    put64(packed + 8, n);
    size_t size = 16 + statePack(json, n, packed + 16);
    FILE* f = openTempWrite(tmp);
    int ok = f != NULL && fwrite(packed, 1, size, f) == size;
    if (f != NULL && !flushClose(f)) {
        ok = 0;
    }
    if (!ok) {
        snprintf(why, whySize, "cannot write %s", tmp);
    } else if (!SDL_RenamePath(tmp, path)) {
        snprintf(why, whySize, "cannot replace %s: %s", path, SDL_GetError());
        ok = 0;
    }
    if (!ok) {
        SDL_RemovePath(tmp);
    } else if (!schemaMacWrite(path, packed, size)) {
        /* (the schema is filed: without its MAC, this installation trusts it when a release's or its own) */
        fprintf(stderr, "state: cannot write %s's MAC\n", path);
    }
    free(packed);
    if (ok) {
        stateFileSyncFolder(path);
    }
    return ok;
}

int stateSchemaFileRead(const char* path, uint8_t** json, size_t* n, char* why, size_t whySize) {
    return stateSchemaFileReadTrusted(path, json, n, NULL, why, whySize);
}

int stateSchemaFileReadTrusted(const char* path, uint8_t** json, size_t* n, int* trusted, char* why, size_t whySize) {
    *json = NULL;
    *n = 0;
    if (trusted != NULL) {
        *trusted = 0;
    }
    int openError = 0;
    FILE* f = openRegularRead(path, &openError);
    if (f == NULL) {
        snprintf(why, whySize, "%s",
                 openError == ENOENT ? "there is no such file" : "the file cannot be read");
        return 0;
    }
    long size = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    uint8_t head[16];
    int headOk = size >= 16 && (uint64_t)size <= STATE_SCHEMA_FILE_MAX && fseek(f, 0, SEEK_SET) == 0 &&
                 fread(head, 1, sizeof head, f) == sizeof head && memcmp(head, SCHEMA_MAGIC, 8) == 0;
    uint64_t raw = headOk ? get64(head + 8) : 0;
    headOk = headOk && raw <= STATE_SCHEMA_MOST && raw / STATE_PACK_RATIO <= (uint64_t)(size - 16);
    uint8_t* data = headOk ? malloc((size_t)size) : NULL;
    size_t rem = headOk ? (size_t)size - sizeof head : 0;
    int ok = data != NULL && (memcpy(data, head, sizeof head), rem == 0 || fread(data + sizeof head, 1, rem, f) == rem);
    fclose(f);
    uint8_t* text = ok ? malloc((size_t)raw + 1) : NULL;
    ok = text != NULL && stateUnpack(data + 16, (size_t)size - 16, text, (size_t)raw);
    if (ok && trusted != NULL) {
        *trusted = schemaMacValid(path, data, (size_t)size);
    }
    free(data);
    if (!ok) {
        free(text);
        snprintf(why, whySize, "it is damaged");
        return 0;
    }
    text[raw] = 0;
    *json = text;
    *n = (size_t)raw;
    return 1;
}
