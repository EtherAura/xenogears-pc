/*
 * spirv_compat.c: the renderer's shaders said in SPIR-V 1.3 for a Vulkan 1.1 or 1.2 device (xg-mrj.3.5).
 *
 * Every shader the build compiles (gpu.cmake's list, and the extras' two in a build with them) is downgraded and read back: version 1.3, an entry point
 * whose interface holds only Input and Output variables, no SignExtend or ZeroExtend image operand, the demote
 * extension where the module demotes, and nothing else changed (every other instruction word for word). Where
 * spirv-val is installed, each result is also checked by it for Vulkan 1.1 (as a device of 1.1 takes it) and
 * the original for Vulkan 1.3, the control. Small made-up modules cover the refusals and the edge cases.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gpu/spirv_compat.h"
#include "xg_spv_all.h"
#include "xg_spv_list.h"

#ifndef _WIN32
#include <unistd.h>
#endif

static int failures;

#define CHECK(cond, ...)                                  \
    do {                                                  \
        if (!(cond)) {                                    \
            failures++;                                   \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
            fprintf(stderr, __VA_ARGS__);                 \
            fputc('\n', stderr);                          \
        }                                                 \
    } while (0)

typedef struct {
    const char* name;
    const uint32_t* words;
    size_t count;
} Shader;

#ifdef XG_SPV_EXTRAS /* the extras' viewer (src/extras/extras.cmake), in a build with them */
static const uint32_t extrasVert[] =
#include "view.vert.spv.inc"
    ;
static const uint32_t extrasFrag[] =
#include "view.frag.spv.inc"
    ;
#define EXTRAS_SHADERS {"extras view.vert", extrasVert, sizeof extrasVert / 4}, {"extras view.frag", extrasFrag, sizeof extrasFrag / 4},
#else
#define EXTRAS_SHADERS
#endif

#define SHADER_ENTRY(id, file) {file, xgSpv_##id, sizeof xgSpv_##id / sizeof xgSpv_##id[0]},
static const Shader shaders[] = {XG_SPV_LIST(SHADER_ENTRY) EXTRAS_SHADERS};

/* The storage class of each variable, by id (0xffffffff: not one). */
static uint32_t* storageClasses(const uint32_t* w, size_t n) {
    uint32_t* sc = malloc(w[3] * sizeof *sc);
    memset(sc, 0xff, w[3] * sizeof *sc);
    for (size_t i = 5; i < n; i += w[i] >> 16) {
        if ((w[i] & 0xffff) == 59 && w[i + 2] < w[3]) sc[w[i + 2]] = w[i + 3];
    }
    return sc;
}

static size_t nameWords(const uint32_t* w) {
    size_t k = 0;
    while (1) {
        uint32_t v = w[k++];
        if ((v & 0xff) == 0 || (v & 0xff00) == 0 || (v & 0xff0000) == 0 || (v & 0xff000000u) == 0) return k;
    }
}

static int imageMaskAt(uint32_t op) {
    if (op == 87 || op == 88 || op == 91 || op == 92 || op == 95 || op == 98) return 5;
    if (op == 89 || op == 90 || op == 93 || op == 94 || op == 96 || op == 97) return 6;
    if (op == 99) return 4;
    return 0;
}

/* The checks on one downgraded module against its original. */
static void checkModule(const char* name, const uint32_t* in, size_t inN, const uint32_t* out, size_t outN) {
    CHECK(out[1] == 0x00010300u, "%s: version %08x", name, out[1]);
    uint32_t* sc = storageClasses(out, outN);
    int demotes = 0, extension = 0;
    size_t i = 5, j = 5; /* the original's instruction and the result's, in step */
    while (i < inN && j < outN) {
        uint32_t op = in[i] & 0xffff, n = in[i] >> 16, m = out[j] >> 16, outOp = out[j] & 0xffff;
        int same = n == m && memcmp(&in[i], &out[j], n * 4) == 0;
        if (!same && outOp == 10 && strcmp((const char*)&out[j + 1], "SPV_EXT_demote_to_helper_invocation") == 0) {
            extension = 1; /* the one added */
            j += m;
            continue;
        }
        if (!same && ((outOp == 23 && m == 4 && out[j + 1] >= in[3]) || (outOp == 80 && m >= 5 && out[j + 2] >= in[3]))) {
            /* An added vector of bools, or a bool made one for the select that follows. */
            CHECK(outOp != 80 || ((out[j + 4 + m - 5] == out[j + 3]) && (out[j + m] & 0xffff) == 169 &&
                                  out[j + m + 3] == out[j + 2]),
                  "%s: an added OpCompositeConstruct is not one bool's for the next select", name);
            j += m;
            continue;
        }
        if (!same && op == 10 && strcmp((const char*)&in[i + 1], "SPV_KHR_terminate_invocation") == 0) {
            i += n; /* the terminate extension, left out */
            continue;
        }
        if (!same && op == 4416 && out[j] == 0x000100fc) {
            i += n; /* OpTerminateInvocation as OpKill */
            j += m;
            continue;
        }
        if (!same && op == 71 && n == 3 && in[i + 2] == 24 && in[i + 1] < in[3] && (sc[in[i + 1]] == 6 || sc[in[i + 1]] == 7)) {
            i += n; /* NonWritable on a Function or Private variable, left out */
            continue;
        }
        CHECK((out[j] & 0xffff) == op, "%s: word %zu: opcode %u, the original's %u", name, j, out[j] & 0xffff, op);
        if (op == 10) extension |= strcmp((const char*)&in[i + 1], "SPV_EXT_demote_to_helper_invocation") == 0;
        if (op == 5380 || op == 5381) demotes = 1;
        if (op == 15) {
            size_t first = 3 + nameWords(&out[j + 3]);
            for (size_t k = first; k < m; k++) {
                uint32_t id = out[j + k];
                CHECK(id < out[3] && (sc[id] == 1 || sc[id] == 3), "%s: entry point lists %u (storage class %u)",
                      name, id, id < out[3] ? sc[id] : 0xffffffffu);
            }
            /* Every Input and Output variable the original listed is still there. */
            for (size_t k = first; k < n; k++) {
                uint32_t id = in[i + k];
                if (sc[id] != 1 && sc[id] != 3) continue;
                int kept = 0;
                for (size_t l = first; l < m; l++) kept |= out[j + l] == id;
                CHECK(kept, "%s: entry point lost %u", name, id);
            }
        } else if (imageMaskAt(op) && n > (uint32_t)imageMaskAt(op)) {
            int at = imageMaskAt(op);
            uint32_t mask = m > (uint32_t)at ? out[j + at] : 0;
            CHECK(!(mask & 0x3000), "%s: an image operand mask %08x still extends", name, mask);
            CHECK(mask == (in[i + at] & ~0x3000u), "%s: an image operand mask %08x, the original's %08x", name, mask,
                  in[i + at]);
            for (uint32_t k = (uint32_t)at + 1; k < n; k++) {
                CHECK(out[j + k - (n - m)] == in[i + k], "%s: an image instruction's operand %u changed", name, k);
            }
        } else if (op == 169 && n == 6 && m == 6 && out[j + 3] >= in[3]) {
            CHECK(out[j + 1] == in[i + 1] && out[j + 2] == in[i + 2] && out[j + 4] == in[i + 4] && out[j + 5] == in[i + 5],
                  "%s: a select by a made vector changed more than its condition", name);
        } else {
            CHECK(same, "%s: instruction %u at word %zu changed", name, op, i);
        }
        i += n;
        j += m;
    }
    CHECK(i == inN && j == outN, "%s: the instructions do not end together (%zu of %zu, %zu of %zu)", name, i, inN, j,
          outN);
    CHECK(!demotes || extension, "%s: demotes without the extension", name);
    free(sc);
}

/* spirv-val on words for env (vulkan1.1, vulkan1.3): 1 valid, 0 not, -1 not run. */
static int spirvVal(const uint32_t* w, size_t n, const char* env, const char* name) {
#ifdef _WIN32
    (void)w; (void)n; (void)env; (void)name;
    return -1;
#else
    char path[] = "/tmp/spirvcompattest-XXXXXX";
    int fd = mkstemp(path);
    if (fd < 0) return -1;
    FILE* f = fdopen(fd, "wb");
    fwrite(w, 4, n, f);
    fclose(f);
    char command[256];
    snprintf(command, sizeof command, "spirv-val --target-env %s %s 2>&1", env, path);
    FILE* p = popen(command, "r");
    char line[512];
    int said = 0;
    while (p != NULL && fgets(line, sizeof line, p) != NULL) {
        if (!said++) fprintf(stderr, "spirv-val %s %s:\n", env, name);
        fputs(line, stderr);
    }
    int status = p != NULL ? pclose(p) : -1;
    remove(path);
    return status == 0;
#endif
}

static int haveSpirvVal(void) {
#ifdef _WIN32
    return 0;
#else
    return system("spirv-val --version >/dev/null 2>&1") == 0;
#endif
}

/* A made-up module: the header, then the instructions given (each as its words). */
static size_t module(uint32_t* m, uint32_t version, const uint32_t* body, size_t n) {
    m[0] = 0x07230203u;
    m[1] = version;
    m[2] = 0;
    m[3] = 64;
    m[4] = 0;
    memcpy(&m[5], body, n * 4);
    return 5 + n;
}

/* spvCompatDowngrade into out (room for 160 words): 1 done, 0 refused. */
static int down(const uint32_t* m, size_t n, uint32_t* out, size_t* outN, char* why, size_t whySize) {
    uint32_t* d = spvCompatDowngrade(m, n, outN, why, whySize);
    if (d == NULL) return 0;
    if (*outN > 160) {
        free(d);
        return 0;
    }
    memcpy(out, d, *outN * 4);
    free(d);
    return 1;
}

static void madeUp(void) {
    uint32_t m[160], out[160];
    size_t n, outN;
    char why[160];
    /* 1.3 and below: copied as it is. */
    static const uint32_t capability[] = {0x00020011, 1};
    n = module(m, 0x00010300u, capability, 2);
    CHECK(!spvCompatNewer(m, n), "1.3 counted newer");
    CHECK(down(m, n, out, &outN, why, sizeof why) && outN == n && memcmp(m, out, n * 4) == 0,
          "1.3 not copied as it is");
    /* Not SPIR-V. */
    m[0] = 0x12345678u;
    CHECK(!down(m, n, out, &outN, why, sizeof why), "not SPIR-V taken");
    /* Newer instructions and decorations: refused, named. */
    static const uint32_t copyLogical[] = {0x00020011, 1, 0x00040000 | 400, 1, 2, 3};
    n = module(m, 0x00010600u, copyLogical, 6);
    CHECK(!down(m, n, out, &outN, why, sizeof why) && strstr(why, "400") != NULL, "OpCopyLogical taken (%s)", why);
    static const uint32_t noWrap[] = {0x00020011, 1, 0x00030047, 5, 4469};
    n = module(m, 0x00010600u, noWrap, 5);
    CHECK(!down(m, n, out, &outN, why, sizeof why) && strstr(why, "4469") != NULL, "NoSignedWrap taken (%s)", why);
    static const uint32_t pastEnd[] = {0x00020011, 1, 0x00090047, 5};
    n = module(m, 0x00010600u, pastEnd, 4);
    CHECK(!down(m, n, out, &outN, why, sizeof why), "an instruction past the end taken");
    /* A demote without its capability: refused. */
    static const uint32_t bareDemote[] = {0x00020011, 1, 0x00010000 | 5380};
    n = module(m, 0x00010600u, bareDemote, 3);
    CHECK(!down(m, n, out, &outN, why, sizeof why), "a demote without its capability taken");
    /* With it: the extension after the last capability, once. */
    static const uint32_t demote[] = {0x00020011, 1, 0x00020011, 5379, 0x0003000e, 0, 1, 0x00010000 | 5380};
    n = module(m, 0x00010600u, demote, 8);
    CHECK(down(m, n, out, &outN, why, sizeof why), "a demote refused (%s)", why);
    CHECK(outN == n + 10 && (out[9] & 0xffff) == 10 && (out[9] >> 16) == 10 &&
              strcmp((const char*)&out[10], "SPV_EXT_demote_to_helper_invocation") == 0 && out[19] == 0x0003000e,
          "the demote extension not after the capabilities");
    CHECK(down(out, outN, m, &n, why, sizeof why) && n == outN, "a 1.3 module with it changed again");
    /* An image read whose mask is ZeroExtend alone: the mask goes; one with Lod and SignExtend keeps Lod and its
     * operand. */
    static const uint32_t reads[] = {0x00020011, 1, 0x00060062, 2, 3, 4, 5, 0x2000, 0x00070062, 2, 6, 4, 5, 0x1002, 9};
    n = module(m, 0x00010600u, reads, 15);
    CHECK(down(m, n, out, &outN, why, sizeof why) && outN == n - 1, "ZeroExtend alone not dropped");
    CHECK(out[7] == 0x00050062 && out[8] == 2 && out[11] == 5, "the read without its mask is wrong");
    CHECK(out[12] == 0x00070062 && out[17] == 0x0002 && out[18] == 9, "the read with Lod lost it");
    /* An entry point: the name kept, the interface's Uniform variable dropped, its Input and Output kept. */
    static const uint32_t entry[] = {0x00020011, 1,
                                     0x0008000f, 4, 1, 0x6e69616d, 0, 10, 11, 12, /* Fragment "main" 10 11 12 */
                                     0x0004003b, 7, 10, 1,  /* %10 Input */
                                     0x0004003b, 7, 11, 2,  /* %11 Uniform */
                                     0x0004003b, 7, 12, 3}; /* %12 Output */
    n = module(m, 0x00010600u, entry, sizeof entry / 4);
    CHECK(down(m, n, out, &outN, why, sizeof why) && outN == n - 1, "the interface not trimmed");
    CHECK(out[7] == 0x0007000f && out[10] == 0x6e69616d && out[11] == 0 && out[12] == 10 && out[13] == 12,
          "the entry point is wrong");
    /* A select of vec3s by one bool: a vector of three bools declared after the bool (the module has none), the
     * bool made one, the select by it; a select of scalars stays. The bound grows by the two new ids. */
    static const uint32_t select[] = {0x00020011, 1,
                                      0x00020014, 2,             /* %2 bool */
                                      0x00030016, 3, 32,         /* %3 float */
                                      0x00040017, 4, 3, 3,       /* %4 vec3 */
                                      0x00030029, 2, 5,          /* %5 true */
                                      0x00030001, 4, 6,          /* %6 undef vec3 */
                                      0x00030001, 3, 8,          /* %8 undef float */
                                      0x000600a9, 4, 7, 5, 6, 6, /* %7 select vec3 by %5 */
                                      0x000600a9, 3, 9, 5, 8, 8};/* %9 select float by %5 */
    n = module(m, 0x00010600u, select, sizeof select / 4);
    CHECK(down(m, n, out, &outN, why, sizeof why) && outN == n + 4 + 6, "the select not rewritten (%s)", why);
    CHECK(out[3] == 66, "the bound %u, not 66", out[3]);
    CHECK(out[7] == 0x00020014 && out[9] == 0x00040017 && out[10] == 64 && out[11] == 2 && out[12] == 3,
          "no vector of three bools after the bool");
    CHECK(out[29] == 0x00060050 && out[30] == 64 && out[31] == 65 && out[32] == 5 && out[33] == 5 && out[34] == 5,
          "the bool not made a vector");
    CHECK(out[35] == 0x000600a9 && out[36] == 4 && out[37] == 7 && out[38] == 65 && out[39] == 6,
          "the select not by the vector");
    CHECK(out[41] == 0x000600a9 && out[44] == 5, "the select of scalars changed");
    /* ... and with the module's own vector of three bools, that one. */
    static const uint32_t own[] = {0x00020011, 1, 0x00020014, 2, 0x00030016, 3, 32, 0x00040017, 4, 3, 3,
                                   0x00040017, 10, 2, 3, 0x00030029, 2, 5, 0x00030001, 4, 6,
                                   0x000600a9, 4, 7, 5, 6, 6};
    n = module(m, 0x00010600u, own, sizeof own / 4);
    CHECK(down(m, n, out, &outN, why, sizeof why) && outN == n + 6 && out[3] == 65, "the own vector not used");
    CHECK(out[26] == 0x00060050 && out[27] == 10, "the bool not made the module's own vector");
    /* NonWritable on a Function variable goes; on a StorageBuffer one it stays. */
    static const uint32_t nonWritable[] = {0x00020011, 1, 0x00030047, 20, 24, 0x00030047, 21, 24,
                                           0x0004003b, 7, 20, 7, 0x0004003b, 7, 21, 12};
    n = module(m, 0x00010600u, nonWritable, sizeof nonWritable / 4);
    CHECK(down(m, n, out, &outN, why, sizeof why) && outN == n - 3 && out[7] == 0x00030047 && out[8] == 21,
          "NonWritable on a Function variable not left out alone");
    /* OpTerminateInvocation: OpKill, and the extension it was named with gone. */
    static const uint32_t terminate[] = {0x00020011, 1, 0x0009000a, 0x5f565053, 0x5f52484b, 0x6d726574, 0x74616e69,
                                         0x6e695f65, 0x61636f76, 0x6e6f6974, 0, 0x00011140};
    n = module(m, 0x00010600u, terminate, sizeof terminate / 4);
    CHECK(down(m, n, out, &outN, why, sizeof why) && outN == 8 && out[7] == 0x000100fc, "terminate not OpKill (%s)", why);
    /* A select of a composite (1.4): refused. */
    static const uint32_t composite[] = {0x00020011, 1, 0x00020014, 2, 0x0003001e, 3, 2, 0x00030029, 2, 5,
                                         0x00030001, 3, 6, 0x000600a9, 3, 7, 5, 6, 6};
    n = module(m, 0x00010600u, composite, sizeof composite / 4);
    CHECK(!down(m, n, out, &outN, why, sizeof why) && strstr(why, "composite") != NULL,
          "a select of a struct taken (%s)", why);
}

int main(void) {
    madeUp();
    int validate = haveSpirvVal();
    if (!validate) fprintf(stderr, "spirvcompattest: no spirv-val here: the modules' own checks only\n");
    size_t count = sizeof shaders / sizeof shaders[0], invalid = 0, controlInvalid = 0;
    for (size_t s = 0; s < count; s++) {
        const Shader* sh = &shaders[s];
        CHECK(spvCompatNewer(sh->words, sh->count), "%s: not newer than 1.3 (%08x)", sh->name, sh->words[1]);
        size_t outN = 0;
        char why[160] = "";
        uint32_t* out = spvCompatDowngrade(sh->words, sh->count, &outN, why, sizeof why);
        int ok = out != NULL;
        CHECK(ok, "%s: refused: %s", sh->name, why);
        if (ok) {
            checkModule(sh->name, sh->words, sh->count, out, outN);
            if (validate) {
                if (spirvVal(sh->words, sh->count, "vulkan1.3", sh->name) == 0) controlInvalid++;
                if (spirvVal(out, outN, "vulkan1.1", sh->name) == 0) invalid++;
            }
        }
        free(out);
    }
    CHECK(invalid == 0, "%zu of %zu shaders not valid SPIR-V for Vulkan 1.1", invalid, count);
    CHECK(controlInvalid == 0, "%zu of %zu original shaders not valid for Vulkan 1.3 (the control)", controlInvalid,
          count);
    printf("spirvcompattest: %zu shaders%s, %d failure%s\n", count, validate ? " (spirv-val for Vulkan 1.1)" : "",
           failures, failures == 1 ? "" : "s");
    return failures != 0;
}
