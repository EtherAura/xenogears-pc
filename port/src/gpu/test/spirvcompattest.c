/*
 * spirv_compat.c: the renderer's shaders said in SPIR-V 1.3 for a Vulkan 1.1 or 1.2 device (xg-mrj.3.5).
 *
 * Every shader the build compiles (gpu.cmake's list, and the extras' two in a build with them) is downgraded and read back: version 1.3, an entry point
 * whose interface holds only Input and Output variables, no SignExtend or ZeroExtend image operand, the demote
 * extension where the module demotes, and nothing else changed (every other instruction word for word). Where
 * spirv-val is installed, each result is also checked by it for Vulkan 1.1 (as a device of 1.1 takes it) and
 * the original for Vulkan 1.3, the control. Small made-up modules cover the refusals and the edge cases.
 *
 * And for a device without the demotion to a helper invocation (spvCompatTerminate, xg-8tzb0): every shader taken
 * with each discard ending the invocation (none refused: nothing that takes the other invocations of a quad or
 * subgroup follows a discard in any of them), each demotion a call of the one function added, nothing else
 * changed; checked by spirv-val for Vulkan 1.3, then downgraded as above and checked for Vulkan 1.1.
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

/* The made-up modules of spvCompatTerminate's tests (spirv-as for Vulkan 1.3): Shader and DemoteToHelperInvocation,
 * Logical GLSL450, Fragment %1 "main" OriginUpperLeft, %2 void, %3 void(), %4 float, %5 1.0, %6 bool, %7 true; then
 * a body. */
static const uint32_t fragmentPrefix[] = {0x00020011, 1, 0x00020011, 5379, 0x0003000e, 0, 1,
                                          0x0005000f, 4, 1, 0x6e69616d, 0, 0x00030010, 1, 7,
                                          0x00020013, 2, 0x00030021, 3, 2, 0x00030016, 4, 32,
                                          0x0004002b, 4, 5, 0x3f800000, 0x00020014, 6, 0x00030029, 6, 7};
#define FRAGMENT_PREFIX (sizeof fragmentPrefix / 4)

static size_t fragment(uint32_t* m, uint32_t version, const uint32_t* body, size_t n) {
    uint32_t words[200];
    memcpy(words, fragmentPrefix, sizeof fragmentPrefix);
    memcpy(&words[FRAGMENT_PREFIX], body, n * 4);
    return module(m, version, words, FRAGMENT_PREFIX + n);
}

/* spvCompatTerminate into out (room for 200 words): 1 done, 0 refused. */
static int end(const uint32_t* m, size_t n, uint32_t* out, size_t* outN, char* why, size_t whySize) {
    uint32_t* d = spvCompatTerminate(m, n, outN, why, whySize);
    if (d == NULL) return 0;
    if (*outN > 200) {
        free(d);
        return 0;
    }
    memcpy(out, d, *outN * 4);
    free(d);
    return 1;
}

static int validate; /* spirv-val is here */

static void madeUpEnded(void) {
    uint32_t m[200], out[200], down13[200];
    size_t n, outN, downN;
    char why[160];
    /* A derivative, then a demotion in a branch, then the merge: taken. The capability goes, the demotion is a call
     * (result 66) of the function added at the end (64, its label 65), and the bound is 67. */
    static const uint32_t before[] = {0x00050036, 2, 1, 0, 3, 0x000200f8, 8,
                                      0x000400cf, 4, 9, 5,           /* %9 = OpDPdx %5 */
                                      0x000300f7, 10, 0, 0x000400fa, 7, 11, 10,
                                      0x000200f8, 11, 0x00011504,    /* OpDemoteToHelperInvocation */
                                      0x000200f9, 10, 0x000200f8, 10, 0x000100fd, 0x00010038};
    n = fragment(m, 0x00010600u, before, sizeof before / 4);
    CHECK(end(m, n, out, &outN, why, sizeof why), "a derivative before the discard refused (%s)", why);
    CHECK(outN == n - 2 + 3 + 9 && out[3] == 67, "ended: %zu words (not %zu), bound %u", outN, n - 2 + 3 + 9, out[3]);
    CHECK(out[5] == 0x00020011 && out[6] == 1 && out[7] == 0x0003000e, "the demotion's capability still there");
    size_t call = 5 + FRAGMENT_PREFIX - 2 + 20;
    CHECK(out[call] == 0x00040039 && out[call + 1] == 2 && out[call + 2] == 66 && out[call + 3] == 64,
          "the demotion not a call of the end");
    CHECK(out[outN - 9] == 0x00050036 && out[outN - 7] == 64 && out[outN - 5] == 3 && out[outN - 4] == 0x000200f8 &&
              out[outN - 3] == 65 && out[outN - 2] == 0x00011140 && out[outN - 1] == 0x00010038,
          "the end is not OpTerminateInvocation in a function of its own");
    if (validate) CHECK(spirvVal(out, outN, "vulkan1.3", "made-up ended") == 1, "the ended module is not valid");
    CHECK(down(out, outN, down13, &downN, why, sizeof why), "the ended module not downgraded (%s)", why);
    CHECK(down13[downN - 2] == 0x000100fc, "the end not OpKill in SPIR-V 1.3");
    if (validate) {
        CHECK(spirvVal(down13, downN, "vulkan1.1", "made-up ended, 1.3") == 1, "the ended module in 1.3 is not valid");
    }
    /* ... said in SPIR-V 1.3 to begin with: OpKill. */
    n = fragment(m, 0x00010300u, before, sizeof before / 4);
    CHECK(end(m, n, out, &outN, why, sizeof why) && out[outN - 2] == 0x000100fc, "a 1.3 module's end not OpKill");
    /* A demotion in a function called after the derivative: taken, the callee's demotion a call too. */
    static const uint32_t calledAfter[] = {0x00050036, 2, 1, 0, 3, 0x000200f8, 8,
                                           0x000400cf, 4, 11, 5, 0x00040039, 2, 9, 10, 0x000100fd, 0x00010038,
                                           0x00050036, 2, 10, 0, 3, 0x000200f8, 12, 0x00011504, 0x000100fd, 0x00010038};
    n = fragment(m, 0x00010600u, calledAfter, sizeof calledAfter / 4);
    CHECK(end(m, n, out, &outN, why, sizeof why), "a discarding function called last refused (%s)", why);
    if (validate) CHECK(spirvVal(out, outN, "vulkan1.3", "made-up called") == 1, "the called one is not valid");
    /* A switch after the discard whose case literal (8) is the number of the derivative's block: a literal, not a
     * way back there. Taken. */
    static const uint32_t switchCase[] = {0x00040015, 20, 32, 0, 0x0004002b, 20, 21, 0, /* %20 uint, %21 0 */
                                          0x00050036, 2, 1, 0, 3, 0x000200f8, 8, 0x000400cf, 4, 30, 5,
                                          0x000200f9, 9, 0x000200f8, 9, 0x00011504, 0x000300f7, 11, 0,
                                          0x000500fb, 21, 11, 8, 10, /* OpSwitch %21 default %11, case 8: %10 */
                                          0x000200f8, 10, 0x000200f9, 11, 0x000200f8, 11, 0x000100fd, 0x00010038};
    n = fragment(m, 0x00010600u, switchCase, sizeof switchCase / 4);
    CHECK(end(m, n, out, &outN, why, sizeof why), "a switch's literal taken as a block (%s)", why);
    if (validate) CHECK(spirvVal(out, outN, "vulkan1.3", "made-up switch") == 1, "the switch one is not valid");
    /* Refused: a derivative after the demotion in its block, in the block it leads to, in a loop's header that the
     * back edge reaches again, after a call of a function that demotes; and a module asking whether it is a helper. */
    static const uint32_t sameBlock[] = {0x00050036, 2, 1, 0, 3, 0x000200f8, 8, 0x00011504, 0x000400cf, 4, 9, 5,
                                         0x000100fd, 0x00010038};
    static const uint32_t later[] = {0x00050036, 2, 1, 0, 3, 0x000200f8, 8, 0x000300f7, 9, 0, 0x000400fa, 7, 10, 9,
                                     0x000200f8, 10, 0x00011504, 0x000200f9, 9,
                                     0x000200f8, 9, 0x000400d1, 4, 11, 5, /* %11 = OpFwidth %5 */
                                     0x000100fd, 0x00010038};
    static const uint32_t loop[] = {0x00050036, 2, 1, 0, 3, 0x000200f8, 8, 0x000200f9, 9,
                                    0x000200f8, 9, 0x000400d0, 4, 10, 5, /* %10 = OpDPdy %5, in the header */
                                    0x000400f6, 11, 12, 0, 0x000400fa, 7, 13, 11,
                                    0x000200f8, 13, 0x00011504, 0x000200f9, 12,
                                    0x000200f8, 12, 0x000200f9, 9, /* the back edge */
                                    0x000200f8, 11, 0x000100fd, 0x00010038};
    static const uint32_t callee[] = {0x00050036, 2, 1, 0, 3, 0x000200f8, 8, 0x00040039, 2, 9, 10,
                                      0x000400cf, 4, 11, 5, 0x000100fd, 0x00010038,
                                      0x00050036, 2, 10, 0, 3, 0x000200f8, 12, 0x00011504, 0x000100fd, 0x00010038};
    static const uint32_t helper[] = {0x00050036, 2, 1, 0, 3, 0x000200f8, 8, 0x00031505, 6, 9, 0x000100fd,
                                      0x00010038};
    static const struct {
        const char* name;
        const uint32_t* body;
        size_t n;
        const char* named;
    } refused[] = {{"a derivative after the discard in its block", sameBlock, sizeof sameBlock / 4, "207"},
                   {"a derivative in the block after the discard", later, sizeof later / 4, "209"},
                   {"a derivative the loop's back edge reaches after the discard", loop, sizeof loop / 4, "208"},
                   {"a derivative after a call of a discarding function", callee, sizeof callee / 4, "207"},
                   {"OpIsHelperInvocationEXT", helper, sizeof helper / 4, "helper"}};
    for (size_t i = 0; i < sizeof refused / sizeof refused[0]; i++) {
        n = fragment(m, 0x00010600u, refused[i].body, refused[i].n);
        why[0] = '\0';
        CHECK(!end(m, n, out, &outN, why, sizeof why) && strstr(why, refused[i].named) != NULL, "%s taken (%s)",
              refused[i].name, why);
    }
    /* A module that does not demote: the capability goes, the rest stays word for word. */
    static const uint32_t plain[] = {0x00050036, 2, 1, 0, 3, 0x000200f8, 8, 0x000100fd, 0x00010038};
    n = fragment(m, 0x00010600u, plain, sizeof plain / 4);
    CHECK(end(m, n, out, &outN, why, sizeof why) && outN == n - 2 && out[3] == m[3] &&
              memcmp(&out[7], &m[9], (n - 9) * 4) == 0,
          "a module without a discard changed beyond its capability");
}

/* The checks on one ended module against its original: demotions calls of the one end, the capability and the
 * extension gone, the end last; every other instruction word for word. The number of demotions. */
static size_t checkEnded(const char* name, const uint32_t* in, size_t inN, const uint32_t* out, size_t outN) {
    size_t i = 5, j = 5, demotes = 0;
    uint32_t voidType = 0, ender = in[3];
    while (i < inN && j < outN) {
        uint32_t op = in[i] & 0xffff, n = in[i] >> 16, m = out[j] >> 16;
        if (op == 19) voidType = in[i + 1];
        if ((op == 17 && n == 2 && in[i + 1] == 5379) ||
            (op == 10 && strcmp((const char*)&in[i + 1], "SPV_EXT_demote_to_helper_invocation") == 0)) {
            i += n; /* left out */
            continue;
        }
        if (op == 5380) {
            CHECK(out[j] == 0x00040039 && out[j + 1] == voidType && out[j + 2] >= in[3] + 2 && out[j + 3] == ender,
                  "%s: a demotion at word %zu is not a call of the end", name, i);
            demotes++;
            i += n;
            j += m;
            continue;
        }
        CHECK(n == m && memcmp(&in[i], &out[j], n * 4) == 0, "%s: instruction %u at word %zu changed", name, op, i);
        CHECK(op != 5381, "%s: asks whether it is a helper", name);
        i += n;
        j += m;
    }
    CHECK(i == inN, "%s: the original's end not reached (%zu of %zu)", name, i, inN);
    if (demotes != 0) {
        CHECK(j + 9 == outN && out[j] == 0x00050036 && out[j + 2] == ender && out[j + 7] == 0x00011140 &&
                  out[j + 8] == 0x00010038 && out[3] == in[3] + 2 + demotes,
              "%s: the end is not the last function, or the bound is wrong", name);
    } else {
        CHECK(j == outN && out[3] == in[3], "%s: something added to a module that does not demote", name);
    }
    return demotes;
}

int main(void) {
    /* Some phone drivers refuse every pipeline of a lighting module that gets too large, however little of it the
     * pipeline keeps: one took 75146 words with 45490 ids and refused 78981 with 48775 (gpu.cmake splits them). */
    int lighting = 0;
    for (size_t s = 0; s < sizeof shaders / sizeof shaders[0]; s++) {
        const Shader* sh = &shaders[s];
        if (strncmp(sh->name, "light", 5) != 0) continue;
        lighting++;
        CHECK(sh->count < 70000, "%s: %zu words, expected fewer than 70000", sh->name, sh->count);
        CHECK(sh->words[3] < 42000, "%s: %u ids, expected fewer than 42000", sh->name, sh->words[3]);
    }
    CHECK(lighting >= 6, "%d lighting modules, expected 6 or more", lighting);
    madeUp();
    validate = haveSpirvVal();
    madeUpEnded();
    if (!validate) fprintf(stderr, "spirvcompattest: no spirv-val here: the modules' own checks only\n");
    size_t count = sizeof shaders / sizeof shaders[0], invalid = 0, controlInvalid = 0, endedInvalid = 0, discarding = 0;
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
        /* For a device without the demotion: each discard ends the invocation, then (below 1.3) in SPIR-V 1.3. */
        size_t endedN = 0;
        uint32_t* ended = spvCompatTerminate(sh->words, sh->count, &endedN, why, sizeof why);
        CHECK(ended != NULL, "%s: not ended: %s", sh->name, why);
        if (ended == NULL) continue;
        discarding += checkEnded(sh->name, sh->words, sh->count, ended, endedN) != 0;
        out = spvCompatDowngrade(ended, endedN, &outN, why, sizeof why);
        CHECK(out != NULL, "%s: ended, not downgraded: %s", sh->name, why);
        if (out != NULL) {
            checkModule(sh->name, ended, endedN, out, outN);
            if (validate) {
                if (spirvVal(ended, endedN, "vulkan1.3", sh->name) == 0) endedInvalid++;
                if (spirvVal(out, outN, "vulkan1.1", sh->name) == 0) endedInvalid++;
            }
            /* Also validate Adreno 530 / Vulkan 1.1 baseline transforms: R16ui -> R32ui and readonly -> sampled. */
            size_t no16N = 0, sampN = 0;
            uint32_t* no16 = spvCompatNoR16ui(out, outN, &no16N, why, sizeof why);
            CHECK(no16 != NULL, "%s: noR16ui refused: %s", sh->name, why);
            if (no16 != NULL) {
                int leftR16 = 0, leftExtFmtCap = 0;
                for (size_t k = 5; k < no16N; k += no16[k] >> 16) {
                    uint32_t op = no16[k] & 0xffff, nw = no16[k] >> 16;
                    if (op == 17 && nw == 2 && no16[k + 1] == 49) leftExtFmtCap++;
                    if (op == 25 && nw >= 9 && no16[k + 7] == 2 && no16[k + 8] == 38) leftR16++;
                }
                CHECK(leftR16 == 0, "%s: %d R16ui storage image types left after spvCompatNoR16ui", sh->name, leftR16);
                CHECK(leftExtFmtCap == 0, "%s: StorageImageExtendedFormats (49) still declared after spvCompatNoR16ui",
                      sh->name);
                if (validate && spirvVal(no16, no16N, "vulkan1.1", sh->name) == 0) endedInvalid++;
                uint32_t mask = (1u << 0) | (1u << 2) | (1u << 5) | (1u << 6) | (1u << 7);
                uint32_t* samp = spvCompatSampledReadonly(no16, no16N, mask, &sampN, why, sizeof why);
                CHECK(samp != NULL, "%s: sampledReadonly refused: %s", sh->name, why);
                if (samp != NULL) {
                    if (validate && spirvVal(samp, sampN, "vulkan1.1", sh->name) == 0) endedInvalid++;
                    /* Non-scene shaders must fit within Vulkan 1.1's 4 storage images per stage on set 0. */
                    int coreShader = strncmp(sh->name, "draw", 4) == 0 || strncmp(sh->name, "hires", 5) == 0 ||
                                     strncmp(sh->name, "present", 7) == 0 || strncmp(sh->name, "capture", 7) == 0 ||
                                     strncmp(sh->name, "rotate", 6) == 0 || strcmp(sh->name, "ordered.comp") == 0;
                    if (coreShader && strstr(sh->name, "depth") == NULL) {
                        uint32_t bound = samp[3];
                        unsigned char* isStorImg = calloc(bound, 1);
                        unsigned char* isStorPtr = calloc(bound, 1);
                        uint32_t* varSet = calloc(bound, sizeof *varSet);
                        unsigned char* hasSet = calloc(bound, 1);
                        int set0Stor = 0;
                        for (size_t k = 5; k < sampN; k += samp[k] >> 16) {
                            uint32_t op = samp[k] & 0xffff, nw = samp[k] >> 16;
                            if (op == 71 && nw >= 4 && samp[k + 2] == 34 && samp[k + 1] < bound) {
                                varSet[samp[k + 1]] = samp[k + 3];
                                hasSet[samp[k + 1]] = 1;
                            } else if (op == 25 && nw >= 9 && samp[k + 1] < bound && samp[k + 7] == 2) {
                                isStorImg[samp[k + 1]] = 1;
                            } else if (op == 32 && nw == 4 && samp[k + 1] < bound && samp[k + 2] == 0 &&
                                       samp[k + 3] < bound && isStorImg[samp[k + 3]]) {
                                isStorPtr[samp[k + 1]] = 1;
                            } else if (op == 59 && nw >= 4 && samp[k + 2] < bound && samp[k + 3] == 0 &&
                                       samp[k + 1] < bound && isStorPtr[samp[k + 1]]) {
                                if (!hasSet[samp[k + 2]] || varSet[samp[k + 2]] == 0) set0Stor++;
                            }
                        }
                        CHECK(set0Stor <= 4, "%s: %d set-0 storage images remain (> 4 baseline limit)", sh->name, set0Stor);
                        free(isStorImg); free(isStorPtr); free(varSet); free(hasSet);
                    }
                }
                free(samp);
                free(no16);
            }
        }
        free(out);
        free(ended);
    }
    CHECK(invalid == 0, "%zu of %zu shaders not valid SPIR-V for Vulkan 1.1", invalid, count);
    CHECK(endedInvalid == 0, "%zu ended shaders (in SPIR-V 1.6 or 1.3) not valid", endedInvalid);
    CHECK(discarding > 0, "no shader discards: the ended way is not tested");
    CHECK(controlInvalid == 0, "%zu of %zu original shaders not valid for Vulkan 1.3 (the control)", controlInvalid,
          count);
    printf("spirvcompattest: %zu shaders (%zu discard)%s, %d failure%s\n", count, discarding,
           validate ? " (spirv-val for Vulkan 1.1 and 1.3)" : "", failures, failures == 1 ? "" : "s");
    return failures != 0;
}
