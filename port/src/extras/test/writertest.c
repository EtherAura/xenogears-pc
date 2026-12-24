/*
 * The extras' writers (writers.h) on known data, for checking the files with
 * outside tools (an image viewer, a WAV reader, Khronos glTF-Validator or
 * Blender):
 *
 *   cmake --build <build> --target extras_writertest
 *   <build>/extras_writertest <dir>
 *
 * writes <dir>/test.png (a 64 x 48 gradient with a clear corner),
 * <dir>/test.wav (a second of a 440 Hz tone, stereo, 44.1 kHz),
 * <dir>/test.glb (a textured quad and a coloured triangle under a parent node,
 * with a two-second animation of each kind: translation, rotation, scale,
 * plus a STEP scale channel, two morph targets on the triangle and a STEP
 * weights channel; a third child node has a name that needs JSON escapes) and
 * <dir>/test_align.glb (a triangle whose texture is 5 bytes that are no PNG:
 * for this test only, not for a viewer).
 *
 * It reads both GLB files back, in 14 checks: test.glb's header and chunk
 * lengths, and in its JSON the buffer's length, the escaped name, the node
 * hierarchy, the interpolations, the animation times' ranges and the morph
 * targets, weights and channel; test_align.glb's buffer view offsets, padding
 * and positions, and that a morph target without weights is not written. The
 * PNG and the WAV are not read back.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../writers.h"

/* A GLB file read back. json and bin are its chunks' data, inside `data`: NULL
 * and of size 0 unless the chunk has its type and lies within the file. */
typedef struct {
    uint8_t* data;
    size_t size;
    const uint8_t* json;
    size_t jsonSize;
    const uint8_t* bin;
    size_t binSize;
} Glb;

/* The little-endian u32 at an offset; past the file's end ~0, which no check
 * accepts. */
static uint32_t u32At(const Glb* f, size_t at) {
    if (at > f->size || f->size - at < 4) {
        return 0xFFFFFFFFu;
    }
    const uint8_t* p = f->data + at;
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* Reads a file whole into a zeroed Glb; what is missing or damaged stays zero. */
static void readGlb(Glb* f, const char* path) {
    FILE* in = fopen(path, "rb");
    long size = 0;
    if (in != NULL && fseek(in, 0, SEEK_END) == 0 && (size = ftell(in)) > 0 && fseek(in, 0, SEEK_SET) == 0) {
        f->data = malloc((size_t)size);
        if (f->data != NULL && fread(f->data, 1, (size_t)size, in) == (size_t)size) {
            f->size = (size_t)size;
        }
    }
    if (in != NULL) {
        fclose(in);
    }
    if (f->size == 0) {
        fprintf(stderr, "glb: cannot read %s back\n", path);
        return;
    }
    uint32_t length = u32At(f, 12);
    if (u32At(f, 16) != 0x4E4F534Au || length > f->size - 20) {
        return;
    }
    f->json = f->data + 20;
    f->jsonSize = length;
    size_t at = 20 + f->jsonSize;
    length = u32At(f, at);
    if (u32At(f, at + 4) != 0x004E4942u || length > f->size - at - 8) {
        return;
    }
    f->bin = f->data + at + 8;
    f->binSize = length;
}

/* How often a text occurs in the JSON chunk, which no NUL ends. */
static int occurrences(const Glb* f, const char* text) {
    size_t length = strlen(text);
    int n = 0;
    for (size_t i = 0; i + length <= f->jsonSize; i++) {
        n += memcmp(f->json + i, text, length) == 0;
    }
    return n;
}

/* One of the read-back checks: 1, with its message, if it failed. */
static int check(int number, int ok, const char* message) {
    if (!ok) {
        fprintf(stderr, "glb: check %d: %s\n", number, message);
    }
    return !ok;
}

int main(int argc, char** argv) {
    const char* dir = argc > 1 ? argv[1] : ".";
    char path[1024];
    int failed = 0;

    static uint32_t rgba[48][64];
    for (int y = 0; y < 48; y++) {
        for (int x = 0; x < 64; x++) {
            rgba[y][x] = x < 8 && y < 8 ? 0 : (uint32_t)(x * 4) | (uint32_t)(y * 5) << 8 | 0x80u << 16 | 0xFFu << 24;
        }
    }
    snprintf(path, sizeof(path), "%s/test.png", dir);
    if (!xgPngWrite(path, &rgba[0][0], 64, 48)) {
        fprintf(stderr, "png: %s\n", xgWriterError());
        failed++;
    }

    static int16_t pcm[44100 * 2];
    for (int i = 0; i < 44100; i++) {
        pcm[i * 2] = pcm[i * 2 + 1] = (int16_t)(sin(i * 2 * M_PI * 440 / 44100) * 12000);
    }
    snprintf(path, sizeof(path), "%s/test.wav", dir);
    if (!xgWavWrite(path, pcm, 44100, 2, 44100)) {
        fprintf(stderr, "wav: %s\n", xgWriterError());
        failed++;
    }

    XgGltf* g = xgGltfCreate();
    size_t pngSize;
    uint8_t* png = xgPngEncode(&rgba[0][0], 64, 48, &pngSize);
    int textured = png != NULL ? xgGltfAddTexturedMaterial(g, "picture", png, pngSize, 0) : -1;
    int coloured = xgGltfAddColourMaterial(g, "colours");
    free(png);
    const float quad[] = {-1, -1, 0, 1, -1, 0, -1, 1, 0, 1, 1, 0};
    const float quadUv[] = {0, 1, 1, 1, 0, 0, 1, 0};
    const uint32_t quadIdx[] = {0, 1, 2, 1, 3, 2};
    const float tri[] = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    const float triCol[] = {1, 0, 0, 1, 0, 1, 0, 1, 0, 0, 1, 1};
    const uint32_t triIdx[] = {0, 1, 2};
    int m0 = xgGltfAddMesh(g, "quad", textured, quad, quadUv, NULL, 4, quadIdx, 6);
    int m1 = xgGltfAddMesh(g, "triangle", coloured, tri, NULL, triCol, 3, triIdx, 3);
    const float up[3] = {0, 1.5f, 0};
    int root = xgGltfAddNode(g, "root", -1, -1, NULL, NULL, NULL);
    int n0 = xgGltfAddNode(g, "quad", m0, root, NULL, NULL, NULL);
    int n1 = xgGltfAddNode(g, "triangle", m1, root, up, NULL, NULL);
    if (xgGltfAddNode(g, "a\"b\\c\x01", -1, root, NULL, NULL, NULL) < 0) {
        fprintf(stderr, "gltf: could not add the node with a name to escape\n");
        failed++;
    }
    const float delta0[9] = {0, 0, 0, 1, 0, 0, 0, 0, 0};
    const float delta1[9] = {0, 0, 0, 0, 0, 0, 0, 1, 0};
    const float initial[2] = {0.25f, 0.5f};
    if (xgGltfAddMorphTarget(g, m1, 0, delta0, 3) < 0 ||
        xgGltfAddMorphTarget(g, m1, 0, delta1, 3) < 0 ||
        !xgGltfSetMorphWeights(g, m1, initial, 2)) failed++;
    int a = xgGltfAddAnimation(g, "test");
    const float times[3] = {0, 1, 2};
    const float moves[9] = {0, 0, 0, 0, 1, 0, 0, 0, 0};
    const float turns[12] = {0, 0, 0, 1, 0, 0.7071068f, 0, 0.7071068f, 0, 1, 0, 0};
    const float sizes[9] = {1, 1, 1, 2, 2, 2, 1, 1, 1};
    const float weights[6] = {0, 0, 1, 0, 0, 1};
    if (m0 < 0 || m1 < 0 || n0 < 0 || n1 < 0 || a < 0 || xgGltfAddChannel(g, a, root, 't', times, moves, 3) < 0 ||
        xgGltfAddChannel(g, a, n0, 'r', times, turns, 3) < 0 || xgGltfAddChannel(g, a, n1, 's', times, sizes, 3) < 0 ||
        xgGltfAddWeightsChannel(g, a, n1, times, weights, 3, 2) < 0 ||
        xgGltfAddStepChannel(g, a, n0, 's', times, sizes, 3) < 0) {
        fprintf(stderr, "gltf: could not build the scene\n");
        failed++;
    }
    const float badTimes[3] = {0, 0, 2};
    const float badWeights[6] = {0, 0, NAN, 0, 0, 1};
    if (xgGltfAddMorphTarget(g, m1, 0, delta0, 2) >= 0 ||
        xgGltfSetMorphWeights(g, m1, initial, 1) ||
        xgGltfAddWeightsChannel(g, a, n0, times, weights, 3, 2) >= 0 ||
        xgGltfAddWeightsChannel(g, a, n1, badTimes, weights, 3, 2) >= 0 ||
        xgGltfAddWeightsChannel(g, a, n1, times, badWeights, 3, 2) >= 0) {
        fprintf(stderr, "gltf: invalid morph data accepted\n");
        failed++;
    }
    snprintf(path, sizeof(path), "%s/test.glb", dir);
    Glb glb = {0};
    if (!xgGltfWriteGlb(g, path)) {
        fprintf(stderr, "glb: %s\n", xgWriterError());
        failed++;
    } else {
        readGlb(&glb, path);
    }
    xgGltfDestroy(g);

    failed += check(1, u32At(&glb, 0) == 0x46546C67u && u32At(&glb, 4) == 2 && u32At(&glb, 8) == glb.size,
                    "the header's magic, version or file size is wrong");
    failed += check(2, u32At(&glb, 12) % 4 == 0 && u32At(&glb, 16) == 0x4E4F534Au,
                    "the JSON chunk's length or type is wrong");
    failed += check(3, glb.bin != NULL && glb.binSize % 4 == 0 && 28 + glb.jsonSize + glb.binSize == glb.size,
                    "the BIN chunk's place, length or type is wrong");
    char buffers[64];
    snprintf(buffers, sizeof(buffers), "\"buffers\":[{\"byteLength\":%zu}]", glb.binSize);
    failed += check(4, glb.bin != NULL && occurrences(&glb, buffers) == 1,
                    "the JSON's buffer is not one of the BIN chunk's length");
    failed += check(5, occurrences(&glb, "a\\\"b\\\\c\\u0001") == 1, "the escaped node name is not there once");
    failed += check(6, occurrences(&glb, "\"nodes\":[0]") == 1 && occurrences(&glb, "\"children\":[1,2,3]") == 1,
                    "the scene's root or its children are wrong");
    failed += check(7, occurrences(&glb, "\"STEP\"") == 2 && occurrences(&glb, "\"LINEAR\"") == 3,
                    "the channels are not 2 STEP and 3 LINEAR");
    failed += check(8, occurrences(&glb, "\"type\":\"SCALAR\",\"min\":[0],\"max\":[2]") == 5,
                    "the 5 channels' times do not all range from 0 to 2");
    failed += check(9, occurrences(&glb, "\"weights\":[0.25,0.5]") == 1, "the mesh's morph weights are wrong");
    failed += check(10, occurrences(&glb, "\"targets\":[{\"POSITION\":6},{\"POSITION\":7}]") == 1,
                    "the morph targets are wrong");
    /* One: the refused calls above left no channel behind. */
    failed += check(11, occurrences(&glb, "\"path\":\"weights\"") == 1, "there is not one weights channel");
    free(glb.data);

    /* The alignment in the BIN chunk: the bytes 1 to 5 stand in for a picture
     * (no real PNG), so 3 bytes of padding come before the positions. */
    snprintf(path, sizeof(path), "%s/test_align.glb", dir);
    const uint8_t picture[5] = {1, 2, 3, 4, 5};
    XgGltf* g2 = xgGltfCreate();
    int material = g2 != NULL ? xgGltfAddTexturedMaterial(g2, "5 bytes", picture, sizeof(picture), 0) : -1;
    int mesh = material >= 0 ? xgGltfAddMesh(g2, "triangle", material, tri, NULL, NULL, 3, triIdx, 3) : -1;
    Glb align = {0};
    if (mesh < 0) {
        fprintf(stderr, "gltf: could not build the second scene\n");
        failed++;
    } else if (!xgGltfWriteGlb(g2, path)) {
        fprintf(stderr, "glb: %s\n", xgWriterError());
        failed++;
    } else {
        readGlb(&align, path);
    }
    failed += check(12, occurrences(&align, "\"byteOffset\":8,\"byteLength\":36") == 1 &&
                            occurrences(&align, "\"byteOffset\":44,\"byteLength\":12") == 1,
                    "the positions' or the indices' buffer view is wrong");
    failed += check(13, align.binSize >= 8 + sizeof(tri) && align.bin[5] == 0 && align.bin[6] == 0 &&
                            align.bin[7] == 0 && memcmp(align.bin + 8, tri, sizeof(tri)) == 0,
                    "the padding or the positions in the BIN chunk are wrong");
    /* The same scene was just written to this path, so a 0 is the refusal. */
    failed += check(14, align.size > 0 && xgGltfAddMorphTarget(g2, mesh, 0, delta0, 3) >= 0 &&
                            !xgGltfWriteGlb(g2, path),
                    "a morph target without weights was not refused");
    free(align.data);
    xgGltfDestroy(g2);

    printf("writertest: %s (%s)%s\n", failed ? "FAILED" : "written", dir, failed ? "" : ", 14 checks");
    return failed;
}
