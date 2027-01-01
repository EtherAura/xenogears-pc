#version 450
#extension GL_GOOGLE_include_directive : require

// One pixel of the hi-res copy (port/src/gpu/hires.c): what draw.frag does
// for a PS1 pixel, for each of the N x N pixels of the copy, from a real
// triangle the device rasterises (hires.vert has the sample grid).
//
// What stays exact: CLUTs and 4- and 8-bit texels come from the 1x VRAM;
// 15-bit texels (screen captures, frame buffers, uploaded pictures) from
// the copy itself, N x N per texel. Texture coordinates are clamped to the
// texels the 1x pass sampled (vUVMin, vUVMax), so an edge never shows the
// neighbouring image in the same texture page.
//
// The copy's pixels: 8:8:8 colour and the mask bit (bit 24). Colour
// (push constant): 0 true colour; 1 15-bit with the PS1's dither, each 1x
// pixel's index; 2 15-bit, the dither index of each hi-res pixel. True
// colour keeps what each primitive adds as the PS1 computes it (its 5-bit
// colour: a dim glow layer the PS1 drops stays dropped, so blacks stay
// black) and gains the precision the PS1 loses after that: blending results
// stay 8-bit, and shading the PS1 dithers is smooth, at the average of its
// dither pattern. 3 raw 8-bit colour: every colour in 8 bits from the texel
// on, no dither (dark areas come out brighter than the PS1's: the dim parts
// of glow layers it truncates away add up).
//
// Built with WIDE: into the hi-res wide target; 15-bit texels the primitive
// takes from the wide target (vWideTex) come from its hi-res copy.
//
// Built with TILE_IMAGE (VK_EXT_shader_tile_image, as draw.frag's): the copy
// is the pass's colour attachment and the pixel's own word is read from tile
// memory in primitive order (vk.c tileHiPass). Texels still come from the
// storage images: a batch never reads what it writes (gp0.c batchAdd,
// batchAddWide). One pixel a fragment, at the copy's own position (the
// vertices' rasterShift is 0): not with COARSE. With DEPTH as well (a
// registered scene) the pass has a second attachment, the scene's depth
// plane in the copy's pixel grid (vk.c tileHiDepthPass), read and written in
// the same primitive order.
//
// Built with DIRECT (the lists' devices: no interlock, no tile image; vk.c
// hiDirectRun): the pass's colour attachment is a scratch image of its own
// and each fragment's word goes there, so the device keeps the last
// primitive's for every pixel, as it orders any attachment's writes. Only
// for fragments whose word is the same over any pixel (opaque faces, fills)
// and for seam strips, whose one question for the pixel under them the
// copy back asks (direct.comp). At reduced scale the copy expands each fragment
// across its full-resolution footprint. With DEPTH as well (a registered scene's
// batch) a second scratch attachment takes the depth the fragment gives the
// scene, kept and copied back with its word.
// With SMOOTH as well (the scene's edges smoothed without multisampling, vk.c
// gvkSceneEdges): a scene face's fragment within half a pixel of one of its
// triangle's edges says so in the word's six top bits (no face's word uses
// them): which neighbour lies across the edge, and how much of this pixel, or
// of that neighbour, is the other's side of it. direct.comp mixes by it.

#ifdef INTERLOCK
#extension GL_ARB_fragment_shader_interlock : require
layout(pixel_interlock_ordered) in;
#define BEGIN_ORDERED() beginInvocationInterlockARB()
#define END_ORDERED() endInvocationInterlockARB()
#else
#define BEGIN_ORDERED()
#define END_ORDERED()
#endif

#ifdef TILE_IMAGE
#ifdef TILE_ROAA
layout(input_attachment_index = 0, set = 2, binding = 0) uniform usubpassInput tilePixel;
#define TILE_READ(a) subpassLoad(a).r
#ifdef DEPTH
layout(input_attachment_index = 1, set = 2, binding = 1) uniform usubpassInput tileDepth;
#endif
#else
#extension GL_EXT_shader_tile_image : require
layout(location = 0) tileImageEXT uattachmentEXT tilePixel;
#define TILE_READ(a) colorAttachmentReadEXT(a).r
#ifdef DEPTH
layout(location = 1) tileImageEXT uattachmentEXT tileDepth;
#endif
#endif
layout(location = 0) out uint outPixel;
#ifdef DEPTH
layout(location = 1) out uint outDepth;
#endif
#endif

#ifdef DIRECT
layout(location = 0) out uint outPixel;
#ifdef DEPTH
layout(location = 1) out uint outDepth;
#endif
#endif

#ifdef ORDERED_LIST
layout(location = 12) flat in uint vOrder;
#endif
#ifdef SMOOTH
layout(location = 15) noperspective in vec3 vCorner; // hires.vert
const uint DRAW_SCENE_RASTER = 0x80000u;
#endif

#include "hdr.glsl"
#ifdef ORDERED_LIST
#define ORDERED_COLLECT
#ifdef DEPTH
#define ORDERED_DEPTH
#endif
#include "ordered.glsl"
#endif

// GpuVertex.mode (port/src/gpu/gpu_internal.h)
const uint DRAW_RESOLVED = 0x4000u;
const uint DRAW_TEXTURED = 0x001u;
const uint DRAW_RAW = 0x002u;
const uint DRAW_SEMI = 0x004u;
const uint DRAW_FADE = 0x8000u; // PC: every texel blended half and half (pcFadePrim)
const uint DRAW_DITHER = 0x020u;
const uint DRAW_SET_MASK = 0x040u;
const uint DRAW_CHECK_MASK = 0x080u;
const uint DRAW_FILL = 0x100u;
const uint DRAW_PRECISE = 0x400u;
const uint DRAW_SURFACE = 0x800u;
const uint DRAW_FRINGE = 0x1000u;
const uint DRAW_HDR_EMISSION = 0x10000u;
const uint DRAW_NATIVE_TEXEL = 0x100000u;
const uint DRAW_SPRITE_SEAM = 0x200000u;
#ifdef XG_PRE_LOOK
const uint DRAW_MOD_PIX_SHIFT = 24u;
const uint DRAW_MOD_BLUR_SHIFT = 26u;
const uint DRAW_MOD_PS1_SHIFT = 28u;
const uint DRAW_MOD_MASK = 0x3F000000u;
const uint DRAW_MOD_SOURCE_INDEXED = 0x2000u;
#endif

const uint MASK = 0x1000000u; // the hi-res pixel's mask (STP) bit
// Display-only coverage, independent of the PS1 mask bit. Original faces
// always draw in game order; seam strips only fill uncovered pixels.
const uint COVERED = 0x2000000u;

layout(set = 0, binding = 0, r16ui) uniform readonly uimage2D vram;
layout(set = 0, binding = 3, r32ui) uniform coherent uimage2D hiVram;
layout(set = 0, binding = 4, r32ui) uniform coherent uimage2D hiWide;
layout(set = 0, binding = 6, r32ui) uniform readonly uimage2D replayCache;
layout(set = 0, binding = 7, r32ui) uniform readonly uimage2D otherWide;
#ifdef WIDE
#define DST hiWide
#define REPLAY_SOURCE hiVram
#else
#define DST hiVram
#define REPLAY_SOURCE hiWide
#endif

layout(push_constant) uniform Hi {
    int n;
    int color;
    ivec2 target;
    ivec2 wideSize;
    ivec2 ditherOrigin;
    int rasterScale; // samples per native pixel in the COARSE build
    int wideSplit;   // the first wide image's height (hi-res pixels)
#if defined(DEPTH) || defined(MSAA) || defined(FUSED)
    ivec2 depthOrigin; // the depth image's pixel (0, 0) in the target (hi-res pixels)
    ivec2 depthSize;   // its size
#endif
#ifdef FUSED
    ivec2 wideDepthOrigin;
    ivec2 wideDepthSize;
    ivec2 nativeArea;
#endif
#ifdef MSAA
    int sampleX;
    int sampleY;
    int sampleStride;
    uint sampleEpoch;
#ifdef FUSED
    uint sampleHalf;
#endif
#endif
} pc;
#ifdef MSAA
// Rasterizer coverage at one shade per pixel. Keep the packed sample words
// until this ordered run ends so adjacent faces and translucent overlaps
// see each sample's original colour, mask and seam coverage.
layout(constant_id = 1) const uint sampleCount = 4u;
#ifdef FUSED
#define MSAA_SET 3
#else
#define MSAA_SET 2
#endif
layout(set = MSAA_SET, binding = 0, std430) coherent buffer SampleStamps { uint sampleStamps[]; };
layout(set = MSAA_SET, binding = 1, std430) coherent buffer SceneSamples { uint sceneSamples[]; };
#endif
#ifdef TILE_IMAGE
// At Auto's 1x level, texel and output grids coincide. Specializing this
// uniform eliminates integer divisions for both axes of every sample.
layout(constant_id = 0) const int fixedScale = 0;
#define HI_SCALE (fixedScale != 0 ? fixedScale : pc.n)
#else
#define HI_SCALE pc.n
#endif

layout(location = 2) flat in uint vMode;
#ifdef DEPTH
// The scene's depth image (scene.c, vk.c gvkSceneBegin): for each pixel of
// the frame being drawn, the view depth of what replaced it last, in 1/16
// units, with DEPTH_FIGURE when that was a sprite; DEPTH_SHARP a picture
// kept in focus; DEPTH_FAR nothing drawn yet.
// Built with DEPTH only while a registered scene is drawn: without it this
// shader is the one it always was.
#ifndef TILE_IMAGE
layout(set = 1, binding = 0, r32ui) uniform coherent uimage2D sceneDepth;
#endif

#ifdef FUSED
layout(set = 2, binding = 0, r32ui) uniform coherent uimage2D wideSceneDepth;
#endif
layout(location = 14) noperspective in float vInvZ;
#include "wet.glsl"
const uint DRAW_REFLECT = 0x800000u;
// Marks (gpu_internal.h SCENE_Z_LIT, SCENE_Z_WET): a primitive the game lights itself gives its pixels DEPTH_LIT; a
// blended one leaves the depth under it and gives it DEPTH_WET. The vertices' depth came multiplied by 2^24 or
// 2^48, so its inverse is smaller than any real depth's (under 2^-23, under 2^-47).
const uint DEPTH_LIT = 0x20000000u;
const float MARK_LIT_UNDER = 1.1920929e-7, MARK_WET_UNDER = 7.1054274e-15;
bool depthWets() { return vInvZ != 0.0 && abs(vInvZ) < MARK_WET_UNDER; }
// The depth a fragment that replaces its pixel gives it.
uint reflectionMark() { return (vMode & DRAW_REFLECT) != 0u ? DEPTH_REFLECT : 0u; }
uint depthWord() {
    if (vInvZ > 1.5) return DEPTH_SHARP;
    float inverse = abs(vInvZ);
    uint mark = reflectionMark();
    if (inverse < MARK_WET_UNDER) inverse *= 281474976710656.0; // its own opaque texels: no mark
    else if (inverse < MARK_LIT_UNDER) { inverse *= 16777216.0; mark |= DEPTH_LIT; }
    return uint(clamp(16.0 / inverse + 0.5, 1.0, 2.6e8)) | mark | (vInvZ < 0.0 ? DEPTH_FIGURE : 0u);
}
uint depthUnder(uint d, bool blended, uint semiMode) {
    if (!blended || !depthWets()) return d;
    uint surface = semiMode == 1u ? depthWord() : reflectionMark();
    return wetDepth(d, semiMode, surface);
}
#endif

layout(location = 0) in vec2 vUV;
layout(location = 1) noperspective in vec3 vColor;
layout(location = 3) flat in uint vTex;
layout(location = 4) flat in uint vTexWindow;
layout(location = 5) flat in uint vClipMin;
layout(location = 6) flat in uint vClipMax;
layout(location = 7) flat in uint vUVMin;
layout(location = 8) flat in uint vUVMax;
layout(location = 11) flat in uvec4 vSample;
layout(location = 13) flat in ivec2 vRasterShift;
layout(set = 0, binding = 1, std430) readonly buffer Samples { uint pixels[]; };
#define PROMPT_IN_SAMPLES
#include "prompt.glsl"
// Texture pack images kept on the GPU (vk.c resPlace): vSample.w bit 16.
layout(set = 0, binding = 8, std430) readonly buffer Kept { uint kept[]; };
layout(location = 9) flat in uint vWideTex;
layout(location = 10) flat in uint vWideEdge;

const int dither[16] = int[16](-4, 0, -3, 1, 2, -2, 3, -1, -3, 1, -4, 0, 3, -1, 2, -2);

uint fetch(int x, int y) {
    return imageLoad(vram, ivec2(x & 1023, y & 511)).r;
}

ivec3 rgb8(uint w) {
    return ivec3(int(w & 255u), int((w >> 8) & 255u), int((w >> 16) & 255u));
}

uint pack8(ivec3 c) {
    return uint(c.r) | uint(c.g) << 8 | uint(c.b) << 16;
}

// Saturated 5-bit channels widened as the PS1's DAC shows them.
ivec3 expand5(ivec3 c) {
    return (c << 3) + (c >> 2);
}

// A 15-bit VRAM word as a hi-res pixel.
uint word15(uint c) {
    ivec3 c5 = ivec3(int(c & 31u), int((c >> 5) & 31u), int((c >> 10) & 31u));
    return pack8(expand5(c5)) | ((c & 0x8000u) != 0u ? MASK : 0u);
}

ivec2 floorDiv(ivec2 a, int b) {
    // The scale is positive and uniform for the whole draw. An arithmetic
    // shift rounds negative texture coordinates down, just as this path does.
    if ((b & (b - 1)) == 0) return a >> findLSB(b);
    return ivec2(a.x >= 0 ? a.x / b : -((-a.x + b - 1) / b), a.y >= 0 ? a.y / b : -((-a.y + b - 1) / b));
}

// A 4- or 8-bit texel's palette word at texture position `at`, inside the
// face's texels lo..hi, as main() picks one.
uint paletteTexel(vec2 at, ivec2 lo, ivec2 hi, int n, ivec2 page, ivec2 clutAt, uint depth, ivec2 twMask,
                  ivec2 twOffset) {
    ivec2 h = clamp(ivec2(floor(at * float(n))), lo * n, hi * n + (n - 1));
    ivec2 uv = floorDiv(h, n) & 0xFF;
    uv = (uv & ~twMask) | (twOffset & twMask);
    uint w = fetch(page.x + (uv.x >> (depth == 0u ? 2 : 1)), page.y + uv.y);
    int index = depth == 0u ? int((w >> ((uv.x & 3) * 4)) & 0xFu) : int((w >> ((uv.x & 1) * 8)) & 0xFFu);
    return fetch(clutAt.x + index, clutAt.y);
}

// A sprite cell's seam guard (gp0.c hiSpriteCellUv, DRAW_SPRITE_SEAM): a
// clear texel takes an opaque one of the same cell that lies within a short
// reach on screen, so a neighbouring cell that ends a fraction of a pixel
// short leaves no line of ground. The reach is 1.25 copy pixels (an outline
// grows by at most one) and at most 0.2 of a 1x pixel at low scales. `px` is
// the fragment's size in copy pixels.
uint spriteSeamTexel(vec2 at, vec2 dx, vec2 dy, float px, ivec2 lo, ivec2 hi, int n, ivec2 page, ivec2 clutAt,
                     uint depth, ivec2 twMask, ivec2 twOffset) {
    float reach = min(1.25, 0.2 * float(n)) / px;
    vec2 steps[4] = vec2[4](dx * reach, -dx * reach, dy * reach, -dy * reach);
    for (int i = 0; i < 4; i++) {
        uint c = paletteTexel(at + steps[i], lo, hi, n, page, clutAt, depth, twMask, twOffset);
        if (c != 0u) return c;
    }
    return 0u;
}

uvec3 blend5(uint mode, ivec3 b, ivec3 f) {
    ivec3 o;
    if (mode == 0u) {
        o = (b + f) >> 1;
    } else if (mode == 1u) {
        o = b + f;
    } else if (mode == 2u) {
        o = max(b - f, ivec3(0));
    } else {
        o = b + (f >> 2);
    }
    return uvec3(min(o, ivec3(31)));
}

ivec3 blend8(uint mode, ivec3 b, ivec3 f) {
    ivec3 o;
    if (mode == 0u) {
        o = (b + f) >> 1;
    } else if (mode == 1u) {
        o = b + f;
    } else if (mode == 2u) {
        o = max(b - f, ivec3(0));
    } else {
        o = b + (f >> 2);
    }
    return clamp(o, ivec3(0), ivec3(255));
}

// True colour for what the PS1 dithers (shaded primitives): the average of
// its dither pattern over v, without the pattern. The PS1 adds -4..3 and
// drops the low 3 bits (psx-spx "24bit RGB to 15bit RGB Dithering"), so its pattern averages about 4 below v; a plain v
// would lift every dark shaded layer (fog, haze) above the PS1's black.
ivec3 ditherAverage(ivec3 v) {
    // The eight samples span two adjacent 5-bit levels. After expansion
    // they advance by 8, plus 1 at every fourth level. The rounded mean
    // takes that extra unit halfway through the step.
    v = clamp(v, 4, 252);
    return v - 4 + (v >> 5);
}

// RGBA snapshots are immutable for this draw. Alpha encodes clear/STP,
// not translucency: both 128 and 255 contribute full colour coverage.
// A sample's pixel: RGBA (A 0 clear, 128 STP, 255 opaque) from the span
// buffer or the kept images (bit 16); an index map (bit 17, a byte a pixel)
// is coloured with the primitive's live CLUT, as the 1x texel would be.
// Private replay (bit 18) instead owns an exact RGBA palette before the
// indices; the high byte stores its length minus one. No live CLUT is read.
// With a kept index map, the palette follows a word pointing to that map.
// Only cel artwork uses the texture window here. Pass a constant false
// for anisotropic taps so the compiler can omit the wrap calculation.
// With it, Adreno 619 on Vulkan 1.1 can return nearest at both 4x and 8x.
uint samplePixel(ivec2 t, ivec2 lo, ivec2 hi, int scale, bool allowCelWindow) {
    ivec2 origin = ivec2(int(vSample.y << 16) >> 16, int(vSample.y) >> 16);
    ivec2 size = ivec2(vSample.z & 65535u, vSample.z >> 16);
    if (allowCelWindow && (vSample.w & 0x8000u) != 0u && vTexWindow != 0u) {
        ivec2 twMask = ivec2(int(vTexWindow & 31u) * 8, int((vTexWindow >> 5) & 31u) * 8);
        ivec2 twSize = (256 - twMask) * scale;
        ivec2 twOff = (ivec2(int((vTexWindow >> 10) & 31u) * 8, int((vTexWindow >> 15) & 31u) * 8) & twMask) * scale;
        t = twOff + (t & (twSize - 1)) - origin*scale;
    } else {
        t = clamp(t, lo*scale, hi*scale + (scale-1)) - origin*scale;
    }
    t = clamp(t, ivec2(0), size*scale-1);
    uint i = uint(t.y*size.x*scale + t.x);
    bool fromKept = (vSample.w & 0x10000u) != 0u;
    if (!fromKept && (vSample.w & 0x800000u) != 0u) {
        uint c=pixels[vSample.x+(i>>1)]>>((i&1u)*16u)&65535u;
        if(c==0u) {
            uint count=uint(size.x*size.y*scale*scale);
            bool black=(vSample.w&0x1000000u)!=0u && ((pixels[vSample.x+(count+1u)/2u+(i>>5)]>>(i&31u))&1u)!=0u;
            return black?0xff000000u:0u;
        }
        uvec3 c5=uvec3(c&31u,c>>5&31u,c>>10&31u),c8=c5<<3|c5>>2;
        return c8.r|c8.g<<8|c8.b<<16|((c&32768u)!=0u?128u:255u)<<24;
    }
    if ((vSample.w & 0x20000u) == 0u) {
        return fromKept ? kept[vSample.x + i] : pixels[vSample.x + i];
    }
    bool ownedPalette = (vSample.w & 0x40000u) != 0u;
    uint paletteSize = ownedPalette ? (vSample.w >> 24) + 1u : 0u;
    uint keptBase = fromKept && ownedPalette ? pixels[vSample.x] : vSample.x;
    uint w = fromKept ? kept[keptBase + (i >> 2)] : pixels[vSample.x + paletteSize + (i >> 2)];
    uint index = (w >> ((i & 3u) * 8u)) & 255u;
    if (ownedPalette) return pixels[vSample.x + uint(fromKept) + index];
    uint clut = vTex >> 16;
    uint c = fetch(int(clut & 0x3Fu) * 16 + int(index), int((clut >> 6) & 0x1FFu));
    if (c == 0u) {
        return 0u;
    }
    uvec3 c5 = uvec3(c & 31u, (c >> 5) & 31u, (c >> 10) & 31u);
    uvec3 c8 = (c5 << 3) | (c5 >> 2);
    return c8.r | c8.g << 8 | c8.b << 16 | ((c & 0x8000u) != 0u ? 128u : 255u) << 24;
}

// HI_SCALE is positive. A uniform loop bound keeps the driver from
// unrolling a copy of the whole samplePixel decoder per tap. The 4x4 text
// filter alone once took minutes to compile on Mesa. The RX 550 on Windows
// exceeded the quit watchdog in a single compile, even with DontUnroll
// hints on the edge and bilinear loops (xg-xuz6w).
int filterLimit(int limit) { return limit + min(HI_SCALE, 0); }

// Scale2x and xBR both use the centre and its four immediate neighbours.
// xbrBlend only asks for these same pixels, clamped to the patch. Keep
// their words so coverage and the nearest STP need no further fetch.
uint edgeCross[5]; // up, left, centre, right, down
ivec2 edgeCenter;
vec4 edgeColor(uint c) {
    return (c >> 24) != 0u ? vec4(rgb8(c), 255.0) : vec4(0.0);
}
vec4 xbrPixel(ivec2 p) {
    ivec2 d = p - edgeCenter;
    return edgeColor(edgeCross[2 + d.x + 2 * d.y]);
}
#include "edge.glsl"

// Load the cross first, then the rest of xBR's 5x5 neighbourhood without
// its four corners. samplePixel clamps each tap to this face and snapshot.
// Only a non-flat xBR neighbourhood needs all 21 taps and the corner tests.
bool loadEdge(ivec2 e, ivec2 lo, ivec2 hi) {
    const int taps[21] = int[](7, 11, 12, 13, 17,  // cross, in edgeCross order
                               1, 2, 3, 5, 6, 8, 9, 10, 14, 15, 16, 18, 19, 21, 22, 23);
    for (int i = 0; i < 21; ++i) {
        if (i == 5 && (HI_SCALE <= 2 || xbrFlat())) return false;
        int t = taps[i];
        uint c = samplePixel(e + ivec2(t % 5, t / 5) - 2, lo, hi, 1, true);
        if (i < 5) edgeCross[i] = c;
#ifdef XG_ANDROID_HIRES
        // Adreno 830 can leave 3x and larger edges unfiltered with conditional stores.
        xbrYuv[t] = xbrMetric(edgeColor(c));
#else
        if (HI_SCALE > 2) xbrYuv[t] = xbrMetric(edgeColor(c));
#endif
    }
    return true;
}

// Enhanced text with smooth edges (TEXTURE_FILTER_TEXT_SMOOTH): the fraction
// of the copy's pixel the overlay covers, 1 for everything else. The write
// blends the drawn colour over what is there by it.
float textCover = 1.0;

// The texel boundary nudge (filteredPixel's comment), none at 1x.
float boundaryNudge(int scale) { return scale > 1 ? 1.0/256.0 : 0.0; }

vec4 linearTexels(vec2 pos, ivec2 lo, ivec2 hi, int scale, bool allowCelWindow) {
    pos -= 0.5;
    ivec2 base = ivec2(floor(pos));
    vec2 f = fract(pos);
    vec3 rgb = vec3(0);
    float coverage = 0;
    for (int i = 0; i < filterLimit(4); ++i) {
        int x = i & 1, y = i >> 1;
        uint tap = samplePixel(base + ivec2(x, y), lo, hi, scale, allowCelWindow);
        float weight = (x == 0 ? 1.0 - f.x : f.x) * (y == 0 ? 1.0 - f.y : f.y);
        if ((tap >> 24) != 0u) { rgb += vec3(rgb8(tap)) * weight; coverage += weight; }
    }
    return vec4(rgb, coverage);
}

vec4 mipTexel(uint base, uint levelOffset, ivec2 size, ivec2 p, bool levelZero, bool resident, bool owned) {
    p = clamp(p, ivec2(0), size - 1);
    uint index = levelOffset + uint(p.y * size.x + p.x);
    uint c;
    if (owned && (vWideTex & 0x40000u) != 0u) {
        // The snapshot owns one lossless palette for the entire lower chain.
        uint colors = (vWideTex >> 24) + 1u;
        uint word = pixels[base + colors + (index >> 2)];
        c = pixels[base + ((word >> ((index & 3u) * 8u)) & 255u)];
    } else {
        c = resident ? kept[base + index] : pixels[base + index];
    }
    uint alpha = c >> 24;
    if (alpha == 0u) return vec4(0.0);
    if (levelZero) alpha = 255u;
    return vec4(rgb8(c), float(alpha));
}

vec4 mipLinear(uint base, uint levelOffset, ivec2 size, vec2 p, ivec2 lo, ivec2 hi, bool levelZero, bool resident, bool owned) {
    p -= 0.5;
    ivec2 t = ivec2(floor(p));
    vec2 w = fract(p);
    return mix(mix(mipTexel(base, levelOffset, size, clamp(t, lo, hi), levelZero, resident, owned),
                   mipTexel(base, levelOffset, size, clamp(t + ivec2(1, 0), lo, hi), levelZero, resident, owned), w.x),
               mix(mipTexel(base, levelOffset, size, clamp(t + ivec2(0, 1), lo, hi), levelZero, resident, owned),
                   mipTexel(base, levelOffset, size, clamp(t + 1, lo, hi), levelZero, resident, owned), w.x), w.y);
}

uint anisotropicPixel(vec2 at, vec2 dx, vec2 dy, ivec2 lo, ivec2 hi, uint sampling, out bool clear) {
    bool pack = (sampling & 64u) != 0u;
    bool owned = (vSample.w & 0x200000u) != 0u;
    bool baseOnly = (pack || owned) && (vWideEdge & 0x40000000u) != 0u;
    int imageScale = int((vSample.w >> 8) & 127u);
    at *= float(imageScale);
    dx *= float(imageScale);
    dy *= float(imageScale);
    uint nearest = samplePixel(ivec2(floor(at + boundaryNudge(imageScale))), lo, hi, imageScale, false);
    clear = (nearest >> 24) == 0u;
    uint stp = (nearest >> 24) == 128u ? MASK : 0u;
    uint original = (nearest & 0xFFFFFFu) | stp;
    if (pack && (sampling & 32u) != 0u) {
        vec4 bilinear = linearTexels(at, lo, hi, imageScale, false);
        clear = bilinear.a < 0.5;
        if (!clear) original = pack8(ivec3(floor(bilinear.rgb / bilinear.a + 0.5))) | stp;
    }
    if (clear) return 0u; // keep the base image's coverage and STP

    ivec2 origin = ivec2(int(vSample.y << 16) >> 16, int(vSample.y) >> 16);
    ivec2 size = ivec2(vSample.z & 65535u, vSample.z >> 16);
    // Ellipse of the screen pixel in texture space: the eigenvalues of
    // J*transpose(J) give its squared axes, including perspective/shear.
    vec2 u = vec2(dx.x, dy.x), v = vec2(dx.y, dy.y);
    float uu = dot(u, u), vv = dot(v, v), uv = dot(u, v);
    float major2 = 0.5 * (uu + vv + length(vec2(uu - vv, 2.0 * uv)));
    float major = sqrt(major2);
    float majorFloor = (pack && imageScale >= 4) ? 1.25 : 1.0;
    if (isnan(major) || isinf(major) || (major <= majorFloor && (pack || (sampling & 32u) == 0u)))
        return original;
    float minor = abs(dx.x * dy.y - dx.y * dy.x) / max(major, 1e-6);
    int limit = int(sampling & 15u);
    if (pack && imageScale >= 4) limit = min(limit, 4);
    float width = max(1.0, max(minor, major / float(limit)));
    int count = int(clamp(ceil(major / (baseOnly ? 1.0 : width)), 1.0, float(limit)));
    vec2 direction = uu >= vv ? vec2(major2 - vv, uv) : vec2(uv, major2 - uu);
    direction *= major / max(length(direction), 1e-6);

    // Fixed-colour replacement mips share a whole image across faces and
    // may only read complete blocks inside this face. Indexed replacement
    // and native mips are built for the face's patch.
    uint base = pack || owned ? vWideEdge & 0x3FFFFFFFu : vSample.x;
    bool resident = !owned && (pack ? (vWideEdge & 0x80000000u) != 0u : (vSample.w & 0x10000u) != 0u);
    bool sharedPage = pack && (owned ? (vWideEdge & 0x80000000u) != 0u : (vSample.w & 0x20000u) == 0u);
    if ((pack || owned) && !sharedPage) {
        ivec2 start = max(origin, lo);
        size = min(origin + size, hi + 1) - start;
        origin = start;
    }
    size *= imageScale;
    origin *= imageScale;
    ivec2 fullSize = size;
    ivec2 patchStart = max(ivec2(0), lo * imageScale - origin);
    ivec2 patchEnd = min(size, (hi + 1) * imageScale - origin);
    ivec2 firstTap = ivec2(0), lastTap = size - 1;
    float lodBias = (pack && imageScale >= 4) ? 0.75 : 0.5;
    int lod = baseOnly ? 0 : int(clamp(floor(log2(width) + lodBias), 0.0, 11.0));
    int level = 0;
    uint levelOffset = 0u;
    for (; level < lod && any(greaterThan(size, ivec2(1))); level++) {
        ivec2 next = (size + 1) / 2;
        if (sharedPage) {
            int block = 2 << level;
            ivec2 first = (patchStart + block - 1) / block;
            ivec2 last = mix(patchEnd / block, next, equal(patchEnd, fullSize)) - 1;
            if (any(greaterThan(first, last))) break;
            firstTap = first;
            lastTap = last;
        } else {
            lastTap = next - 1;
        }
        if ((!pack && !owned) || level > 0) levelOffset += uint(size.x * size.y);
        size = next;
    }
    float scale = exp2(float(-level));
    vec2 center = (at - vec2(origin)) * scale;
    vec2 step = direction * (scale / float(count));
    vec2 tap = center - 0.5 * float(count - 1) * step;
    vec4 sum = vec4(0.0);
    for (int i = 0; i < count; ++i, tap += step) {
        vec2 pos = clamp(tap, vec2(0), vec2(size));
        if ((pack || owned) && level == 0) {
            if (pack && imageScale >= 4 && (sampling & 32u) == 0u) {
                uint c = samplePixel(ivec2(floor(pos + vec2(origin) + boundaryNudge(imageScale))), lo, hi, imageScale, false);
                if ((c >> 24) != 0u) sum += vec4(rgb8(c), 255.0);
            } else {
                vec4 value = linearTexels(pos + vec2(origin), lo, hi, imageScale, false);
                sum += vec4(value.rgb, value.a * 255.0);
            }
        } else {
            sum += mipLinear(base, levelOffset, size, pos, firstTap, lastTap, level == 0, resident, owned);
        }
    }
    if (sum.a <= 0.0) return original;
    return pack8(ivec3(clamp(floor(sum.rgb * (255.0 / sum.a) + 0.5), 0.0, 255.0))) | stp;
}

#ifdef XG_PRE_LOOK
// PS1-native & Hi-Bit pixel-art cell reduction for one virtual pixel cell
// `vcell` on virtual grid `grid` (1, 2, 4, or `scale` virtual pixels per 1x
// native PS1 texel).
// - Full-RGBA 3D textures & portraits: pure linear-light area average so
//   stone/grass/wood and 512x512 faces match real PS1 1x downsampling with
//   zero black-crushed outlines or hollow-eyed artefacts.
// - Indexed cel sprites: opaque-only linear-light area average blended gently
//   with the dominant color cluster so eyes and hair stay crisp without
//   adding harsh black borders around warm skin edges.
// - 8:1 crisp uses a 16-tap orthogonal+diagonal Latin pattern; blurred 8:1
//   and 4:1 cells use consistent 8-tap / 4-tap Knight-move Latin squares.
vec3 inkCell(ivec2 vcell, int grid, int scale, ivec2 lo, ivec2 hi, bool allowCelWindow,
             bool blurCell, out float cov, out uint stpBit) {
    if (grid >= scale) {
        uint c = samplePixel(vcell, lo, hi, scale, allowCelWindow);
        uint a = c >> 24;
        cov = a != 0u ? 1.0 : 0.0;
        stpBit = a == 128u ? MASK : 0u;
        return a != 0u ? vec3(rgb8(c)) : vec3(0.0);
    }
    bool isSprite = (vMode & DRAW_MOD_SOURCE_INDEXED) != 0u;
    float cellStep = float(scale) / float(grid);
    // Keep the tap pattern numeric through the loop. Adreno 830 otherwise
    // takes the ordinary box for 8:1 cells and misses every even texel.
    int use8 = int(scale == 8) * int(grid == 1);
    int useKnight = use8 * int(blurCell);
    int use4 = int(scale == 8) * int(grid == 2) * int(blurCell);
    int taps = cellStep <= 2.0 ? 2 : 4;
    // Both special blurred patterns start with 16 taps, then use 8 or 4.
    int totalTaps = filterLimit(taps * taps - 8 * useKnight - 12 * use4);
    vec2 base = vec2(vcell) * cellStep;
    float stepTex = cellStep / float(taps);

    int opaqueCount = 0;
    int stpCount = 0;
    vec3 sumLin = vec3(0.0);
    vec3 seedA = vec3(0.0), sumLinA = vec3(0.0);
    vec3 seedB = vec3(0.0), sumLinB = vec3(0.0);
    int countA = 0, countB = 0;

    for (int i = 0; i < totalTaps; ++i) {
        int tx = i % taps;
        int ty = i / taps;
        ivec2 box = ivec2(floor(base + (vec2(tx, ty) + 0.5) * stepTex));
        ivec2 latin = vcell * 8 + ivec2(tx * 2 + (ty & 1), ty * 2 + ((tx + (ty >> 1)) & 1));
        ivec2 knight = vcell * 8 + ivec2(i, (i * 3) & 7);
        ivec2 four = vcell * 4 + ivec2(i, ((i & 1) * 2 + 1 - (i >> 1) + 4) & 3);
        ivec2 sp = box + use8 * (latin - box) + useKnight * (knight - latin) + use4 * (four - box);
        uint c = samplePixel(sp, lo, hi, scale, allowCelWindow);
        uint a = c >> 24;
        if (a != 0u) {
            vec3 rgb = vec3(rgb8(c));
            vec3 lin = rgb * rgb;
            opaqueCount++;
            sumLin += lin;
            if (a == 128u) stpCount++;
            if (isSprite) {
                if (countA == 0) {
                    seedA = rgb; sumLinA = lin; countA = 1;
                } else {
                    vec3 daV = abs(rgb - seedA);
                    float da = daV.r + daV.g + daV.b;
                    if (da <= 96.0) {
                        sumLinA += lin; countA++;
                    } else if (countB == 0) {
                        seedB = rgb; sumLinB = lin; countB = 1;
                    } else {
                        vec3 dbV = abs(rgb - seedB);
                        float db = dbV.r + dbV.g + dbV.b;
                        if (da <= db) {
                            sumLinA += lin; countA++;
                        } else {
                            sumLinB += lin; countB++;
                        }
                    }
                }
            }
        }
    }

    cov = float(opaqueCount) / float(max(totalTaps, 1));
    stpBit = (opaqueCount > 0 && stpCount * 2 >= opaqueCount) ? MASK : 0u;
    if (opaqueCount == 0) return vec3(0.0);

    vec3 cLinAvg = sqrt(sumLin / float(opaqueCount));
    if (!isSprite) return cLinAvg;
    vec3 cDom = countA >= countB
        ? sqrt(sumLinA / float(max(countA, 1)))
        : sqrt(sumLinB / float(max(countB, 1)));
    return mix(cLinAvg, cDom, grid == 1 ? 0.40 : 0.45);
}

// Composable pre-shader pixelate + bilinear / soft-blur sampler (upstream of
// present_shader / CRT chains). Single inkCell() call site avoids unrolling
// samplePixel() across drivers.
uint preShaderSample(vec2 at, ivec2 lo, ivec2 hi, int scale, uint modPix, uint modBlur, out bool clear) {
#ifdef XG_ANDROID_HIRES
    // Adreno 830 drops the entire draw with a separate Gaussian loop.
    // Share the coverage calculation. At grid == scale, inkCell reads one texel.
    bool fullBlur = int(modPix == 0u) * int(modBlur >= 2u) * int(scale > 1) != 0;
#else
    // Keep desktop rounding unchanged for full-resolution blur.
    if (int(modPix == 0u) * int(modBlur >= 2u) * int(scale > 1) != 0) {
        uint nearest = samplePixel(ivec2(floor(at * float(scale) + boundaryNudge(scale))), lo, hi, scale, true);
        int side = modBlur == 2u ? 4 : 5;
        float sigma = (modBlur == 2u ? 0.85 : 1.50) * max(1.0, float(scale) / 4.0);
        float halfSpan = 1.6 * sigma;
        float stepTex = (2.0 * halfSpan) / float(side - 1);
        float inv2s2 = 0.5 / (sigma * sigma);
        vec2 center = at * float(scale);
        vec3 rgbSum = vec3(0.0);
        float covSum = 0.0, wSum = 0.0;
        uint stpFallback = 0u;
        float bestStpW = -1.0;
        int total = filterLimit(side * side);
        for (int i = 0; i < total; ++i) {
            int ix = i % side, iy = i / side;
            vec2 off = vec2(-halfSpan + float(ix) * stepTex, -halfSpan + float(iy) * stepTex);
            float w = exp(-dot(off, off) * inv2s2);
            uint tap = samplePixel(ivec2(floor(center + off)), lo, hi, scale, true);
            uint a = tap >> 24;
            wSum += w;
            if (a != 0u) {
                rgbSum += vec3(rgb8(tap)) * w;
                covSum += w;
                if (w > bestStpW) {
                    bestStpW = w;
                    stpFallback = a == 128u ? MASK : 0u;
                }
            }
        }
        float finalCov = covSum / max(wSum, 1e-6);
        clear = finalCov < 1.0 / 64.0;
        uint cov8 = uint(clamp(floor(finalCov * 255.0 + 0.5), 0.0, 255.0));
        textCover = cov8 >= 255u ? 1.0 : float(max(cov8, 1u)) / 255.0;
        ivec3 col = covSum > 0.0 ? ivec3(clamp(floor(rgbSum / covSum + 0.5), 0.0, 255.0)) : ivec3(0);
        uint stpOut = (nearest >> 24) != 0u ? ((nearest >> 24) == 128u ? MASK : 0u) : stpFallback;
        return pack8(col) | stpOut;
    }
#endif

    // hiSpriteCellUv maps a part to [lo,hi), leaving the last column
    // and row of the authored cell unused. Bilinear and blur must respect
    // that same boundary even when a tap goes beyond the last centre.
    // Projection of a 3D surface sets both PRECISE and SURFACE.
    bool actorCell = modBlur != 0u && scale == 1 &&
                     (vMode & (DRAW_PRECISE | DRAW_SURFACE)) == DRAW_PRECISE;
    if (actorCell) hi = max(lo, hi - 1);

    // The dialogue rim and its shadow share a subtractive sprite. Opaque
    // ink replaces the destination, STP darkens it and clear leaves the
    // separately drawn background tile alone. Filtering across that switch
    // makes a bright line outside the tile and a dark notch just inside it.
    bool subtract = modBlur != 0u && scale == 1 &&
                    (vMode & (DRAW_SEMI | DRAW_FADE | (3u << 3))) == (DRAW_SEMI | (2u << 3));
    uint centerAlpha = 0u;
    if (subtract)
        centerAlpha = samplePixel(ivec2(floor(at + boundaryNudge(1))), lo, hi, 1, true) >> 24;

    int targetGrid = modPix == 1u ? 1 : (modPix == 2u ? 2 : (modPix == 3u ? 4 : scale));
    int grid = min(scale, targetGrid);
    ivec2 vmin = lo * grid;
    ivec2 vmax = hi * grid + (grid - 1);
    vec2 vpos = at * float(grid);

#ifdef XG_ANDROID_HIRES
    int side = modBlur == 2u ? 4 : 5;
    int outer = fullBlur ? 4 : (modBlur == 0u ? 1 : (modBlur == 1u ? 2 : 3));
    int outerTotal = filterLimit(outer == 4 ? side * side : outer == 1 ? 1 : (outer == 2 ? 4 : 6));
    float halfSpan = 0.0, stepTex = 0.0;
#else
    int outer = modBlur == 0u ? 1 : (modBlur == 1u ? 2 : 3);
    int outerTotal = filterLimit(outer == 1 ? 1 : (outer == 2 ? 4 : 6));
#endif
    // The six-tap approximation switches diagonals at texel centres.
    // A complete, symmetric footprint keeps small silhouettes and window
    // corners stationary as they move by fractions of a texel.
    bool symmetric = outer == 3 && (actorCell || subtract);
    if (symmetric) outerTotal = filterLimit(9);
    bool blurCell = outer > 1;
    ivec2 base;
    vec2 f = vec2(0.0);
    float inv2s2 = 0.0;
#ifdef XG_ANDROID_HIRES
    if (outer == 4) {
        float sigma = (modBlur == 2u ? 0.85 : 1.50) * max(1.0, float(scale) / 4.0);
        halfSpan = 1.6 * sigma;
        stepTex = (2.0 * halfSpan) / float(side - 1);
        inv2s2 = 0.5 / (sigma * sigma);
        base = ivec2(0);
    } else
#endif
    if (outer == 1) {
        base = ivec2(floor(vpos + boundaryNudge(grid)));
    } else if (outer == 2) {
        vec2 p = vpos - 0.5;
        base = ivec2(floor(p));
        f = fract(p);
    } else {
        base = ivec2(floor(vpos));
        f = vpos - (vec2(base) + 0.5);
        float sigma = modBlur == 2u ? 0.72 : 1.15;
        inv2s2 = 0.5 / (sigma * sigma);
    }

    vec3 rgbSum = vec3(0.0);
    float covSum = 0.0, wSum = 0.0;
    uint stpOut = 0u;
    float bestStpW = -1.0;

    for (int k = 0; k < outerTotal; ++k) {
        int ox = 0, oy = 0;
        float w = 1.0;
        if (outer == 2) {
            ox = k & 1;
            oy = k >> 1;
            w = (ox == 0 ? 1.0 - f.x : f.x) * (oy == 0 ? 1.0 - f.y : f.y);
        } else if (symmetric) {
            ox = k % 3 - 1;
            oy = k / 3 - 1;
            vec2 d = vec2(float(ox), float(oy)) - f;
            // Taper the departing row/column to zero before the cell changes.
            vec2 window = min(vec2(1.0), 1.5 - abs(d));
            w = window.x * window.y * exp(-dot(d, d) * inv2s2);
        } else if (outer == 3) {
            if (k == 1) ox = -1;
            else if (k == 2) ox = 1;
            else if (k == 3) oy = -1;
            else if (k == 4) oy = 1;
            else if (k == 5) { ox = f.x >= 0.0 ? 1 : -1; oy = f.y >= 0.0 ? 1 : -1; }
            vec2 d = vec2(float(ox), float(oy)) - f;
            w = exp(-dot(d, d) * inv2s2);
        }
        ivec2 vc = clamp(base + ivec2(ox, oy), vmin, vmax);
#ifdef XG_ANDROID_HIRES
        if (outer == 4) {
            vec2 off = vec2(-halfSpan) + vec2(k % side, k / side) * stepTex;
            w = exp(-dot(off, off) * inv2s2);
            // samplePixel applies the source window before clamping.
            vc = ivec2(floor(vpos + off));
        }
#endif
        float cov = 0.0;
        uint stp = 0u;
        vec3 col = inkCell(vc, grid, scale, lo, hi, true, blurCell, cov, stp);
        if (subtract) {
            uint alpha = cov == 0.0 ? 0u : stp != 0u ? 128u : 255u;
            if (alpha != centerAlpha) w = 0.0;
        }
        wSum += w;
        covSum += cov * w;
        rgbSum += col * (cov * w);
        // Preserve STP from the strongest contributing covered cell (never a clear cell).
        if (cov > 0.0 && w > bestStpW) {
            bestStpW = w;
            stpOut = stp;
        }
    }

#ifdef XG_ANDROID_HIRES
    if (outer == 4) {
        uint nearest = samplePixel(ivec2(floor(vpos + boundaryNudge(scale))), lo, hi, scale, true);
        if ((nearest >> 24) != 0u) stpOut = (nearest >> 24) == 128u ? MASK : 0u;
    }
#endif
    float finalCov = covSum / max(wSum, 1e-6);
    if (modBlur == 0u) {
        float thresh = grid < scale ? 0.42 : 0.5;
        clear = finalCov < thresh;
        textCover = 1.0;
    } else {
        clear = finalCov < 1.0 / 64.0;
        uint cov8 = uint(clamp(floor(finalCov * 255.0 + 0.5), 0.0, 255.0));
        textCover = cov8 >= 255u ? 1.0 : float(max(cov8, 1u)) / 255.0;
    }
    ivec3 col = covSum > 0.0 ? ivec3(clamp(floor(rgbSum / covSum + 0.5), 0.0, 255.0)) : ivec3(0);
    return pack8(col) | stpOut;
}
#endif

#ifdef XG_PRE_LOOK
uint filteredPixel(vec2 at, vec2 uvDx, vec2 uvDy, float stepScale, ivec2 lo, ivec2 hi, uint modPix, uint modBlur, out bool clear) {
    int scale = int((vSample.w >> 8) & 127u);
    // Precedence: explicit Pixelate or Blur replaces Edge/Smooth text sampling
    // (including when the pixelation grid matches source scale), whereas PS1
    // colour alone leaves the underlying appearance filter intact.
    if (modPix != 0u || modBlur != 0u) {
        return preShaderSample(at, lo, hi, scale, modPix, modBlur, clear);
    }
#else
uint filteredPixel(vec2 at, vec2 uvDx, vec2 uvDy, float stepScale, ivec2 lo, ivec2 hi, out bool clear) {
    int scale = int((vSample.w >> 8) & 127u);
#endif
    if ((vSample.w & 255u) == 3u && scale == 1) {
        ivec2 size = hi - lo + 1;
        vec2 pos = clamp(at - vec2(lo), vec2(0.0), vec2(size) - 0.00001);
        edgeCenter = min(ivec2(floor(pos)), size - 1);
        bool corners = loadEdge(HI_SCALE <= 2 ? ivec2(floor(at)) : edgeCenter + lo, lo, hi);
        uint nearest = edgeCross[2];
        if (HI_SCALE <= 2) {
            // Exact textureSampleGet Scale2x rule. STP follows the nearest centre.
            ivec2 sub = ivec2(floor(fract(at) * 2.0));
            uint b = edgeCross[0], l = edgeCross[1], r = edgeCross[3], h = edgeCross[4], chosen = nearest;
            if (b != h && l != r) {
                uint side = sub.x == 0 ? l : r;
                if (side == (sub.y == 0 ? b : h)) chosen = side;
            }
            clear = (chosen >> 24) == 0u;
            return (chosen & 0xffffffu) | ((nearest >> 24) == 128u ? MASK : 0u);
        }
        uint code = corners ? xbrCode() : 0u;
        if (code == 0u) {
            clear = (nearest >> 24) == 0u;
            return (nearest & 0xffffffu) | ((nearest >> 24) == 128u ? MASK : 0u);
        }
        vec4 c = xbrBlend(edgeCenter, size, code, fract(pos), vec2(HI_SCALE));
        clear = c.a < 127.5;
        ivec3 rgb = c.a > 0.0 ? ivec3(floor(c.rgb * (255.0 / c.a) + 0.5)) : ivec3(0);
        return pack8(clamp(rgb, ivec3(0), ivec3(255))) | ((nearest >> 24) == 128u ? MASK : 0u);
    }
    uint nearest = samplePixel(ivec2(floor(at * float(scale) + boundaryNudge(scale))), lo, hi, scale, true);
    if ((vSample.w & 255u) == 4u) {
        // The overlay's opaque fraction over this pixel and the mean colour of
        // its opaque part, from 4x4 taps over a box a pixel and a half of the
        // copy wide (in the overlay: 1.5 pixels at 8x, 1 at 12x, 3 at 4x), and
        // never under one overlay pixel: an edge fades over about a pixel and
        // a half at any scale. (A box a pixel wide at 8x puts all four taps of
        // an axis inside one overlay pixel: the nearest result.) The face and
        // outline mix where they meet; the outer edge fades into the picture.
        // STP follows the nearest pixel.
        float box = max(1.5 * float(scale) / float(HI_SCALE), 1.0);
        vec2 origin = at*float(scale) - 0.5*box;
        int taps = filterLimit(4);
        vec3 rgb = vec3(0); float cover = 0.0, total = float(taps * taps);
        for (int y = 0; y < taps; ++y) for (int x = 0; x < taps; ++x) {
            uint tap = samplePixel(ivec2(floor(origin + (vec2(x, y) + 0.5) * (box / float(taps)))),lo,hi,scale, true);
            if ((tap >> 24) != 0u) { rgb += vec3(rgb8(tap)); cover += 1.0; }
        }
        textCover = cover / total;
        clear = textCover < 1.0/64.0;
        ivec3 color = cover > 0.0 ? ivec3(floor(rgb/cover + 0.5)) : ivec3(0);
        return pack8(color) | ((nearest >> 24) == 128u ? MASK : 0u);
    }
    if ((vSample.w & 255u) == 5u && scale > 1) {
        // Scaled cel sprites (TEXTURE_FILTER_CEL_SMOOTH): 4x4 stratified box
        // integration across the fragment's actual texel footprint. Eliminates
        // ink/highlight shimmer under minification (e.g. 8x cel art at 2x..6x
        // or perspective distance) and produces smooth subpixel silhouettes
        // via textCover without darkening borders or blurring 1:1 fills.
        vec2 dX = uvDx * (float(scale) * stepScale);
        vec2 dY = uvDy * (float(scale) * stepScale);
        vec2 span = abs(dX) + abs(dY);
        float footMax = max(span.x, span.y);
        if (isnan(footMax) || isinf(footMax) || footMax <= 0.0) {
            dX = vec2(0.0);
            dY = vec2(0.0);
        } else if (footMax > 6.0) {
            float clampScale = 6.0 / footMax;
            dX *= clampScale;
            dY *= clampScale;
        }
        vec2 center = at * float(scale);
        int taps = filterLimit(4);
        float invTaps = 1.0 / float(taps);
        vec3 rgb = vec3(0.0);
        float cover = 0.0, stpCover = 0.0;
        float total = float(taps * taps);
        float nudge = boundaryNudge(scale);
        for (int y = 0; y < taps; ++y) {
            float oy = (float(y) + 0.5) * invTaps - 0.5;
            for (int x = 0; x < taps; ++x) {
                float ox = (float(x) + 0.5) * invTaps - 0.5;
                vec2 tapPos = center + ox * dX + oy * dY + nudge;
                uint tap = samplePixel(ivec2(floor(tapPos)), lo, hi, scale, true);
                uint alpha = tap >> 24;
                if (alpha != 0u) {
                    rgb += vec3(rgb8(tap));
                    cover += 1.0;
                    if (alpha == 128u) stpCover += 1.0;
                }
            }
        }
        textCover = cover / total;
        clear = textCover < 1.0 / 64.0;
        ivec3 color = cover > 0.0 ? ivec3(floor(rgb / cover + 0.5)) : ivec3(0);
        uint stpBit = ((nearest >> 24) != 0u) ? (((nearest >> 24) == 128u) ? MASK : 0u)
                                              : (stpCover * 2.0 >= cover && cover > 0.0 ? MASK : 0u);
        return pack8(color) | stpBit;
    }
    if ((vSample.w & 255u) != 2u) { // nearest, or already scaled edge pixels
        // Where the copy's pixel pitch is a multiple of a texel's fraction
        // (12x over an 8x image: every third pixel; 4x over 8x: every
        // pixel) the sample point lands exactly on a texel boundary, and
        // the two rasterisations of one quad (the display copy's own and
        // the smooth-motion replay's, with other target sizes and origins)
        // interpolate uv a few ulps apart: they picked different texels
        // along the art's edges, a flicker on the cel portraits as the
        // host's pictures alternated. A 1/256 texel nudge (far below the
        // next sample position, far above the interpolation error) keeps
        // every boundary case on the same texel in both. Only for scaled
        // art: a 1x sample (an unmatched cel sprite keeps its native
        // pixels) must pick the texel the native path below does
        // (celgputest's unmatched check).
        clear = (nearest >> 24) == 0u;
        return (nearest & 0xffffffu) | ((nearest >> 24) == 128u ? MASK : 0u);
    }
    vec4 bilinear = linearTexels(at * float(scale), lo, hi, scale, true);
    float coverage = bilinear.a;
    clear = coverage < 0.5;
    ivec3 color = coverage > 0.0 ? ivec3(floor(bilinear.rgb / coverage + 0.5)) : ivec3(0);
    return pack8(color) | ((nearest >> 24) == 128u ? MASK : 0u);
}

// Whether a fragment may replace the copy's pixel dst: seam strips (fringe)
// only fill uncovered pixels, and the PS1's mask check.
bool hiKeeps(uint dst, uint mode) {
    return ((mode & DRAW_FRINGE) == 0u || (dst & COVERED) == 0u) &&
           ((mode & DRAW_CHECK_MASK) == 0u || (dst & MASK) == 0u);
}

// Full-resolution interlock and priority draws with only native texels can drop the
// sample, capture and colour-mode branches. Keep the scale dynamic.
#if (defined(INTERLOCK) || defined(DIRECT)) && !defined(COARSE)
layout(constant_id = 2) const bool nativeTrueColor = false;
#else
const bool nativeTrueColor = false;
#endif
layout(constant_id = 3) const bool nativeSamplesOnly = false;

#ifdef XG_PRE_LOOK
// Exact inverse of expand5((v<<3)|(v>>2)) for all 32 native 5-bit levels
// while nearest-rounding 8-bit pack values to 0..31.
ivec3 quant5(ivec3 c) {
    return (clamp(c, ivec3(0), ivec3(255)) * 31 + 127) / 255;
}

// Per-class PS1 RGB555 + authentic shaded-only 4x4 ordered dither aligned to
// the active virtual pixel grid (modPix: 0 Off -> 1x grid, 1 1x, 2 2x, 3 4x).
// Matches real PS1 GPU hardware: Gouraud/modulated draws with DRAW_DITHER get
// Sony 4x4 Bayer dither -> RGB555; unshaded portraits/HUD/raw sprites quantize
// cleanly to 15-bit RGB555 without artificial checkerboard noise.
ivec3 applyPs1Color5(ivec3 c, ivec2 pp, ivec2 q, int n, uint modPix, bool useDither) {
    if (!useDither) return quant5(c);
    ivec2 dp;
    if (modPix == 2u) dp = floorDiv(pp * 2, n) + pc.ditherOrigin * 2;
    else if (modPix == 3u) dp = floorDiv(pp * 4, n) + pc.ditherOrigin * 4;
    else dp = q + pc.ditherOrigin;
    int d = dither[(dp.y & 3) * 4 + (dp.x & 3)];
    return clamp((c + d) >> 3, ivec3(0), ivec3(31));
}
#endif

// The copy's new word at pixel pp (inside the 1x pixel q) over dst: colour
// in the push constant's mode, the mask bit and the display coverage.
uint hiPixel(uint dst, ivec2 pp, ivec2 q, uint mode, bool resolved, uint fill, bool raw, bool semi, uint semiMode,
             bool dithered, ivec3 front8, ivec3 front5, uint maskOut, uint emission) {
    int colorMode = nativeTrueColor ? 0 : pc.color;
#ifdef XG_PRE_LOOK
    uint modPix = (mode >> DRAW_MOD_PIX_SHIFT) & 3u;
    uint modBlur = (mode >> DRAW_MOD_BLUR_SHIFT) & 3u;
    uint modPs1 = (mode >> DRAW_MOD_PS1_SHIFT) & 3u;
    bool hasTexMod = (mode & DRAW_TEXTURED) != 0u && (modPix != 0u || modBlur != 0u);
#endif
    uint color;
    if (resolved || (mode & DRAW_FILL) != 0u) {
        color = fill;
#ifdef XG_PRE_LOOK
    } else if (modPs1 == 2u) {
        ivec3 f5 = applyPs1Color5(front8, pp, q, HI_SCALE, modPix, dithered);
        color = pack8(expand5(semi ? ivec3(blend5(semiMode, rgb8(dst) >> 3, f5)) : f5));
    } else if (modPs1 == 1u) {
        ivec3 f5 = applyPs1Color5(front8, pp, q, HI_SCALE, modPix, dithered);
        ivec3 f = (front8 + expand5(f5) + 1) >> 1;
        color = pack8(semi ? blend8(semiMode, rgb8(dst), f) : f);
    } else if (hasTexMod && (raw || colorMode == 0)) {
        ivec3 f = (!raw && dithered) ? ditherAverage(front8) : min(front8, ivec3(255));
        color = pack8(semi ? blend8(semiMode, rgb8(dst), f) : f);
#endif
    } else if (raw) {
        color = pack8(semi ? blend8(semiMode, rgb8(dst), front8) : min(front8, ivec3(255)));
    } else if (colorMode == 0 && dithered) {
        ivec3 f = ditherAverage(front8);
        color = pack8(semi ? blend8(semiMode, rgb8(dst), f) : f);
    } else if (colorMode == 0) {
        ivec3 f = expand5(front5);
        ivec3 b = rgb8(dst);
        ivec3 v = !semi ? f : semiMode == 3u ? b + expand5(front5 >> 2) : blend8(semiMode, b, f);
        color = pack8(clamp(v, ivec3(0), ivec3(255)));
    } else if (dithered) {
        ivec2 dp = colorMode == 1 ? q + pc.ditherOrigin : pp + pc.ditherOrigin * HI_SCALE;
        int d = dither[(dp.y & 3) * 4 + (dp.x & 3)];
        ivec3 f = clamp((front8 + d) >> 3, 0, 31);
        color = pack8(expand5(semi ? ivec3(blend5(semiMode, rgb8(dst) >> 3, f)) : f));
    } else if (semi) {
        color = pack8(expand5(ivec3(blend5(semiMode, rgb8(dst) >> 3, front5))));
    } else {
        color = pack8(expand5(min(front5, ivec3(31))));
    }
    if (textCover < 1.0) { // smooth text: the edge over what is there
        ivec3 under = rgb8(dst), over = rgb8(color);
        color = pack8(clamp(ivec3(floor(mix(vec3(under), vec3(over), textCover) + 0.5)), ivec3(0), ivec3(255)));
    }
    uint coverage = dst & COVERED;
    if ((mode & (DRAW_SURFACE | DRAW_FRINGE)) != 0u) coverage = COVERED;
    else if (resolved || (mode & DRAW_FILL) != 0u) coverage = 0u;
    // Any ordinary draw, including a HUD pixel or fade, replaces the mark.
    if (emission != 0u) emission = max(emission, dst & HDR_MASK);
    return color | maskOut | coverage | emission;
}

#ifdef FUSED
bool ownsClip(ivec2 q, uint low, uint high) {
    return all(greaterThanEqual(q, ivec2(low & 65535u, low >> 16))) &&
           all(lessThanEqual(q, ivec2(high & 65535u, high >> 16)));
}
#endif

void main() {
    uint sampleFlags = (nativeTrueColor || nativeSamplesOnly) ? 0u : vSample.w;
    bool evolving = (sampleFlags & 0x100000u) != 0u;
    bool cachedCapture = (sampleFlags & 0x400000u) != 0u;
    bool replayed = (evolving || cachedCapture) && (sampleFlags & 0x200000u) == 0u && imageLoad(replayCache,ivec2(0,256)).r != 0u;
    int n = HI_SCALE;
    // Expand the reduced grid inside each native pixel. Rounding the two
    // boundaries up partitions even ratios such as a 2x raster in a 5x copy
    // without overlap or crossing native texture, dither or mask boundaries.
#ifdef COARSE
    int raster = pc.rasterScale;
    ivec2 grid = ivec2(gl_FragCoord.xy) - (vRasterShift / n) * raster;
    ivec2 q = (grid - ivec2(lessThan(grid, ivec2(0))) * (raster - 1)) / raster;
    ivec2 local = grid - q * raster;
    ivec2 begin = (local * n + raster - 1) / raster;
    ivec2 p = q * n + begin;
    ivec2 extent = ((local + 1) * n + raster - 1) / raster - begin;
    float step = float(n) / float(raster);
    // The PS1's sample point of the 1x pixel q, in fragment coordinates.
    vec2 nativeAt = vec2(q * raster + (vRasterShift / n) * raster) + 0.5;
#else
    ivec2 p = ivec2(gl_FragCoord.xy) - vRasterShift;
    // Screen coordinates use truncation toward zero. Undoing a raster
    // shift can put either component below zero, so bias just those lanes.
    ivec2 q = ((n & (n - 1)) == 0) ? ((p + ((p >> 31) & (n - 1))) >> findLSB(n)) : p / n;
    const ivec2 extent = ivec2(1);
    const float step = 1.0;
    vec2 nativeAt = vec2(q * n + vRasterShift) + 0.5;
#endif
#ifdef FUSED
    const uint WIDE_ONLY = 0x40000000u, TWIN = 0x80000000u;
    bool isWideOnly = (vMode & WIDE_ONLY) != 0u;
    bool isTwin = (vMode & TWIN) != 0u;
    ivec2 wp = ivec2(gl_FragCoord.xy);
    ivec2 wq = ((n & (n - 1)) == 0) ? wp >> findLSB(n) : wp / n;
    if (isTwin) nativeAt = vec2(wq * n) + 0.5;
#endif
    // Texture coordinates and colour as the PS1 samples them, centred on
    // each 1x pixel's block: the PS1 takes them at its sample point (the
    // block's corner, where coverage is decided) and rounds to the nearest
    // texel (measured, gp0.c buildSpans), so what its pixel shows is put around the block's centre; the
    // copy evaluates there, half a 1x pixel up and left of its own pixel
    // centre. A 1:1 map (2D) gives each texel an exact N x N block.
    // Projected 3D faces instead sample at the actual covered position.
    // A native-block shift can cross a thin face or a quad's diagonal,
    // selecting another texture strip as the face turns. Sprite actor
    // cells with explicit texel boundaries also sample at their projected
    // position. Other pixel art keeps its native-block sampling phase.
    float shift = (vMode & DRAW_PRECISE) != 0u ? 0.0 : (0.5 - 0.5 * float(n)) / step;
    vec2 uvDx = dFdx(vUV), uvDy = dFdy(vUV);
#ifdef XG_PRE_LOOK
    vec3 colorDx = dFdx(vColor), colorDy = dFdy(vColor);
    vec2 uvAt = vUV + shift * (uvDx + uvDy) + 0.5;
    vec3 colorAt = vColor + shift * (colorDx + colorDy);
#else
    vec2 uvAt = vUV + shift * (uvDx + uvDy) + 0.5;
    vec3 colorAt = vColor + shift * (dFdx(vColor) + dFdy(vColor));
#endif
#ifdef WIDE
    // An immutable capture's 1x wide replay can carry exact Gouraud spans.
    // Use the same integer colour sample as draw.frag on those pixels.
    if ((sampleFlags & 0x80000u) != 0u && vSample.z == 2u) {
        uint first = vSample.y;
        int row = q.y - int(pixels[first]);
        if (row >= 0 && row < int(pixels[first + 1u])) {
            uint r = first + 8u + uint(row) * 8u;
            int k = q.x - int(pixels[r]);
            if (k >= 0 && q.x <= int(pixels[r + 1u])) {
                colorAt = vec3(ivec3(uvec3(pixels[r + 4u], pixels[r + 5u], pixels[r + 6u]) +
                                    uint(k) * uvec3(pixels[first + 4u], pixels[first + 5u], pixels[first + 6u])) >> 16);
            }
        }
    }
#endif
    bool spanInside = true;
    if ((evolving || cachedCapture) && n == 1) {
        uint first = vSample.y;
        int row = q.y-int(pixels[first]);
        spanInside = vSample.z != 0u && row >= 0 && row < int(pixels[first+1u]);
        if (spanInside) {
            uint r = first+8u+uint(row)*8u;
            int k = q.x-int(pixels[r]);
            spanInside = k >= 0 && q.x <= int(pixels[r+1u]);
            uvAt = vec2(int(pixels[r+2u]+uint(k)*pixels[first+2u])>>16,
                        int(pixels[r+3u]+uint(k)*pixels[first+3u])>>16);
        }
    }
    uint mode = vMode;
#ifdef FUSED
    mode &= 0x3fffffffu;
#endif
#ifdef SMOOTH
    // The nearest of the triangle's edges, measured from the pixel's centre
    // along the axis the edge is steeper to, and the neighbour on that axis
    // it lies towards. Closer than half a pixel, the edge cuts this pixel:
    // the face has 0.5 + distance of it and the rest is not its own. From
    // half a pixel to one, the edge cuts the neighbour, of which the face
    // has distance - 0.5. Either share (under a half) in fourteenths, 1 to 7:
    // 1 + (neighbour * 2 + which) * 7 + (share - 1), neighbours left, right,
    // up, down: 1 to 56, so the word is never direct.comp's NONE. 0: no edge
    // that close, or not a scene face.
    uint smoothing = 0u;
    {
        vec3 gx = dFdx(vCorner), gy = dFdy(vCorner);
        if ((mode & DRAW_SCENE_RASTER) != 0u) {
            float nearest = 1.0;
            int neighbour = -1;
            for (int i = 0; i < 3; i++) {
                float ax = abs(gx[i]), ay = abs(gy[i]);
                bool along = ax >= ay;
                float slope = along ? ax : ay;
                if (slope <= 0.0) continue;
                float distance = max(vCorner[i], 0.0) / slope;
                if (distance < nearest) {
                    nearest = distance;
                    // The corner's share grows away from its edge: the edge lies where it falls.
                    neighbour = along ? (gx[i] > 0.0 ? 0 : 1) : (gy[i] > 0.0 ? 2 : 3);
                }
            }
            bool beyond = nearest >= 0.5;
            uint share = uint(clamp(floor(abs(nearest - 0.5) * 14.0 + 0.5), 0.0, 7.0));
            if (neighbour >= 0 && share > 0u) smoothing = 1u + (uint(neighbour) * 2u + uint(beyond)) * 7u + (share - 1u);
        }
    }
#endif
#ifdef TILE_IMAGE
    // Derivatives have already run. Covered seam fragments can leave both
    // color and depth untouched before the texture and palette lookups.
    bool checkDestination = (mode & (DRAW_FRINGE | DRAW_CHECK_MASK)) != 0u;
    uint checkedPixel = 0u;
    if (checkDestination) {
        checkedPixel = TILE_READ(tilePixel);
        if (!hiKeeps(checkedPixel, mode)) discard;
    }
#endif
    bool resolved=(mode&DRAW_RESOLVED)!=0u;
    uint resolvedWord=0u;
    if(resolved) {
        ivec2 origin=ivec2(int(vSample.y&65535u),int(vSample.y>>16));
        uint at=uint(q.y-origin.y)*vSample.z+uint(q.x-origin.x);
        uint packed=pixels[vSample.x+at/2u];
        resolvedWord=word15((packed>>((at&1u)*16u))&65535u);
    }
    uint semiMode = (mode >> 3) & 3u;
    bool write = spanInside && !replayed;
#ifdef FUSED
    bool bypassClip = resolved || (mode & DRAW_FILL) != 0u;
    bool writeNative = !isWideOnly && all(lessThan(wp, pc.nativeArea)) &&
        (bypassClip || (all(greaterThanEqual(p, ivec2(0))) && ownsClip(q, vClipMin, vClipMax)));
    bool writeWide = (isWideOnly || isTwin) && all(lessThan(wp, pc.wideSize)) &&
        (bypassClip || ownsClip(wq, isTwin ? vWideTex : vClipMin, isTwin ? vWideEdge : vClipMax));
    write = write && (writeNative || writeWide);
#endif
// Adreno 642L/619 Vulkan 1.1 drivers refuse plain storage-image hi-res pipelines
// that use discard (xg-1anmf); keep discard only on attachment-writing paths.
#if defined(TILE_IMAGE) || defined(DIRECT)
    if (!write) discard;
#endif
    bool semi = (mode & DRAW_SEMI) != 0u;
    bool dithered = (mode & DRAW_DITHER) != 0u;
#ifdef XG_PRE_LOOK
    // Screen-grid pixel lock for crisp Pixelate + Nearest: snap sampled UV and
    // Gouraud colour to the centre of each virtual pixel block (320x216 at 1x,
    // 640x432 at 2x, 1280x864 at 4x) so sprites, 3D textures and portraits
    // share one exact PS1-native pixel grid with uniform block widths.
    if ((mode & DRAW_MOD_MASK) != 0u) {
        uint modPixMain = (mode >> DRAW_MOD_PIX_SHIFT) & 3u;
        uint modBlurMain = (mode >> DRAW_MOD_BLUR_SHIFT) & 3u;
        if (modPixMain != 0u && modBlurMain == 0u && n > 1 && !replayed && !resolved && (mode & DRAW_FILL) == 0u) {
            int targetGrid = modPixMain == 1u ? 1 : (modPixMain == 2u ? 2 : 4);
            if (targetGrid < n) {
                float cellPx = float(n) / float(targetGrid);
                if (step < cellPx - 0.01) {
                    vec2 fragPos = vec2(p) + 0.5 * vec2(extent);
                    vec2 blockCenter = (floor(fragPos / cellPx) + 0.5) * cellPx;
                    vec2 snapDelta = (blockCenter - fragPos) / step;
                    if ((mode & DRAW_TEXTURED) != 0u) {
                        ivec2 sLo = ivec2(int(vUVMin << 16) >> 16, int(vUVMin) >> 16);
                        ivec2 sHi = ivec2(int(vUVMax << 16) >> 16, int(vUVMax) >> 16);
                        uvAt = clamp(uvAt + snapDelta.x * uvDx + snapDelta.y * uvDy,
                                     vec2(sLo), vec2(sHi) + 0.9999);
                    }
                    colorAt = clamp(colorAt + snapDelta.x * colorDx + snapDelta.y * colorDy,
                                    vec3(0.0), vec3(255.0));
                }
            }
        }
    }
#endif
    int colorMode = nativeTrueColor ? 0 : pc.color;
    bool raw = colorMode == 3; // 8-bit fronts everywhere
    uint maskOut = (mode & DRAW_SET_MASK) != 0u ? MASK : 0u;
    ivec3 c8 = clamp(ivec3(floor(colorAt + 0.5)), ivec3(0), ivec3(255));
#ifdef XG_ANDROID_HIRES
    // On Adreno 830, defer the 8-bit product past the branch to keep raw and dithered RGB.
    ivec3 factor8 = ivec3(0), shade8 = ivec3(128);
#else
    ivec3 front8 = ivec3(0);  // the dithered paths: 8-bit (may exceed 255)
#endif
    ivec3 front5 = ivec3(0);  // the others: 5-bit (may exceed 31), as the PS1 has it
    uint fill = 0u;

    if (resolved || (mode & DRAW_FILL) != 0u) {
        fill = resolved ? resolvedWord&0xffffffu : pack8(expand5(c8 >> 3));
        semi = false;
        dithered = false;
        maskOut = resolved ? resolvedWord&MASK : 0u;
    } else {
#ifndef FUSED
        ivec2 cmin = ivec2(vClipMin & 0xFFFFu, vClipMin >> 16);
        ivec2 cmax = ivec2(vClipMax & 0xFFFFu, vClipMax >> 16);
        if (any(lessThan(q, cmin)) || any(greaterThan(q, cmax))) {
#if defined(TILE_IMAGE) || defined(DIRECT)
            discard;
#else
            write = false;
#endif
        }
#endif
#if defined(DIRECT) && !defined(COARSE) && !defined(SMOOTH)
        // Earlier passes have already committed their coverage. In a
        // shared pass, the current faces win by rank.
        if (write && (mode & DRAW_FRINGE) != 0u && (imageLoad(DST, p).r & COVERED) != 0u)
            discard;
#endif
// Keep DRAW_TEXTURED and clear flat on plain/ordered paths so anisotropic
        // filtering derivatives stay uniform on Adreno 642L/619 Vulkan 1.1 (xg-1anmf).
#if defined(FUSED) || defined(INTERLOCK) || defined(TILE_IMAGE) || defined(DIRECT)
        if (write && (mode & DRAW_TEXTURED) != 0u) {
#else
        if ((mode & DRAW_TEXTURED) != 0u) {
#endif
            // The texel in hi-res texel units (texel * N + sub-texel).
            ivec2 h = ivec2(floor(uvAt * float(n)));
            ivec2 lo = ivec2(int(vUVMin << 16) >> 16, int(vUVMin) >> 16);
            ivec2 hi = ivec2(int(vUVMax << 16) >> 16, int(vUVMax) >> 16);
            h = clamp(h, lo * n, hi * n + (n - 1));
            ivec2 t = floorDiv(h, n);
            ivec2 sub = h - t * n;
            if ((mode & DRAW_NATIVE_TEXEL) != 0u && n > 1) {
                // Flat text whose texels are not 1:1 with the screen (the
                // memory card screen's save title: 15 BIOS glyph rows over 16)
                // would come out in uneven rows here. Each 1x pixel's block
                // takes the texel the native walk picks (gp0.c buildSpans:
                // the value at the PS1's sample point plus one half,
                // truncated): the 1x picture in whole N x N blocks. The nudge,
                // half the walk's 12-bit step, keeps exact halves (row 8 of
                // that title) on the walk's side of float error. A 1:1 map
                // picks the texel the lines above do.
                vec2 d = gl_FragCoord.xy - nativeAt;
                vec2 uvNative = vUV - d.x * uvDx - d.y * uvDy + 0.5 + 1.0 / 8192.0;
                ivec2 tn = clamp(ivec2(floor(uvNative)), lo, hi);
                sub = clamp(h - tn * n, ivec2(0), ivec2(n - 1));
                t = tn;
            }
            ivec2 uv = t & 0xFF;
            ivec2 twMask = ivec2(vTexWindow & 0x1Fu, (vTexWindow >> 5) & 0x1Fu) * 8;
            ivec2 twOffset = ivec2((vTexWindow >> 10) & 0x1Fu, (vTexWindow >> 15) & 0x1Fu) * 8;
            uv = (uv & ~twMask) | (twOffset & twMask);
            uint tpage = vTex & 0xFFFFu;
            uint clut = vTex >> 16;
            int tx = int(tpage & 0xFu) * 64;
            int ty = int((tpage >> 4) & 1u) * 256;
            int cx = int(clut & 0x3Fu) * 16;
            int cy = int((clut >> 6) & 0x1FFu);
            uint depth = (tpage >> 7) & 3u;
            uint word;
            bool clear;
            if ((sampleFlags & 0x80000u) != 0u) {
                // Owned frozen capture, or the ordered private framebuffer.
                ivec2 offset = ivec2(int(vSample.x << 16) >> 16, int(vSample.x) >> 16);
                ivec2 at = uv*n + sub + offset*n;
                if((sampleFlags&0x10000u)!=0u)word=imageLoad(replayCache,at).r;
                else word = all(greaterThanEqual(at,ivec2(0))) && all(lessThan(at,imageSize(DST))) ? (evolving && (sampleFlags&0x800000u)==0u ? imageLoad(DST,at).r : imageLoad(REPLAY_SOURCE,at).r) : 0u;
                clear = (word & (MASK | 0xF8F8F8u)) == 0u;
            } else if ((sampleFlags & 16u) != 0u && (sampleFlags & 255u) >= 17u) {
                // The display-copy sample stores filter + 1 in its low byte.
                word = anisotropicPixel(uvAt, uvDx, uvDy, lo, hi, (sampleFlags & 255u) - 1u, clear);
            } else if (sampleFlags != 0u) {
#ifdef XG_PRE_LOOK
                word = filteredPixel(uvAt, uvDx, uvDy, step, lo, hi, (mode >> DRAW_MOD_PIX_SHIFT) & 3u,
                                     (mode >> DRAW_MOD_BLUR_SHIFT) & 3u, clear);
#else
                word = filteredPixel(uvAt, uvDx, uvDy, step, lo, hi, clear);
#endif
            } else if ((tpage & ~0x60u) == 0x8180u) {
                uint c = promptTexel(clut,uint(uv.x),uint(uv.y));
                clear = c == 0u;
                word = word15(c);
            } else if (depth <= 1u) {
                uint w = fetch(tx + (uv.x >> (depth == 0u ? 2 : 1)), ty + uv.y);
                int index = depth == 0u ? int((w >> ((uv.x & 3) * 4)) & 0xFu) : int((w >> ((uv.x & 1) * 8)) & 0xFFu);
                uint c = fetch(cx + index, cy);
                if (c == 0u && (mode & DRAW_SPRITE_SEAM) != 0u) {
                    c = spriteSeamTexel(uvAt, uvDx, uvDy, step, lo, hi, n, ivec2(tx, ty), ivec2(cx, cy), depth, twMask,
                                        twOffset);
                }
                clear = c == 0u;
                word = word15(c);
            } else {
                ivec2 a = ivec2(((tx + uv.x) & 1023) * n + sub.x, ((ty + uv.y) & 511) * n + sub.y);
                // As draw.frag: inside the 4:3 draw area a texel past VRAM's
                // right edge wraps; beside it the wide copy goes on. The VRAM
                // copy of a command the wide pass drew reads the same wide
                // texels (gp0.c hiVertex), so both copies come out the same.
                bool beside = q.x < int(vWideEdge & 0xFFFFu) || q.x > int(vWideEdge >> 16);
                if (vWideTex != 0u && (tx + uv.x < 1024 || beside)) {
                    int dx = int(vWideTex << 16) >> 16;
                    int dy = int(vWideTex << 1) >> 17;
                    ivec2 w = ivec2(((tx + uv.x + dx) & 2047) * n + sub.x, ((ty + uv.y + dy) & 2047) * n + sub.y);
                    // A tall canvas is split on a capture slot boundary.
                    // Binding 4 always names the draw target. A negative
                    // height marks a draw into the second part.
                    word = 0u;
                    if (all(lessThan(w, abs(pc.wideSize)))) {
                        bool second = pc.wideSize.y < 0;
                        // The CPU knows the first image's height even when
                        // drawing into the second: no coherent image query.
                        int split = pc.wideSplit;
                        bool below = w.y >= split;
                        if (below) w.y -= split;
                        word = below == second ? imageLoad(hiWide, w).r : imageLoad(otherWide, w).r;
                    }
                } else {
                    word = imageLoad(hiVram, a).r;
                }
                // Transparent as the 1x texel would be: 0000h.
                clear = (word & (MASK | 0xF8F8F8u)) == 0u;
            }
            if (clear) {
#if defined(TILE_IMAGE) || defined(DIRECT)
                discard;
#else
                write = false;
#endif
            }
#if defined(INTERLOCK) || defined(TILE_IMAGE) || defined(DIRECT)
            else {
#endif
                if ((word & MASK) == 0u && (mode & DRAW_FADE) == 0u) {
                    semi = false;
                }
                maskOut |= word & MASK;
                ivec3 m = (mode & DRAW_RAW) != 0u ? ivec3(128) : c8;
                ivec3 t8 = rgb8(word);
                ivec3 t5 = t8 >> 3;
#ifdef XG_PRE_LOOK
                if ((mode & DRAW_MOD_MASK) != 0u) {
                    bool authPs1Dither = ((mode >> DRAW_MOD_PS1_SHIFT) & 3u) == 2u && dithered;
                    ivec3 t5r = quant5(t8);
#ifdef XG_ANDROID_HIRES
                    factor8 = authPs1Dither ? (t5r << 3) : t8;
                    shade8 = m;
#else
                    front8 = authPs1Dither ? ((t5r * m) >> 4) : (t8 * m) >> 7;
#endif
                    if (!dithered && !raw) {
                        front5 = (t5 * m) >> 7;
                    }
                } else
#endif
                if (dithered || raw) {
#ifdef XG_ANDROID_HIRES
                    factor8 = colorMode == 0 || raw ? t8 : t5 << 3;
                    shade8 = m;
#else
                    front8 = colorMode == 0 || raw ? (t8 * m) >> 7 : (t5 * m) >> 4;
#endif
                } else {
                    front5 = (t5 * m) >> 7;
                }
#if defined(INTERLOCK) || defined(TILE_IMAGE) || defined(DIRECT)
            }
#endif
        }
#ifdef XG_PRE_LOOK
        else if ((mode & DRAW_MOD_MASK) != 0u) {
#ifdef XG_ANDROID_HIRES
            factor8 = c8;
#else
            front8 = c8;
#endif
            if (!dithered && !raw) {
                front5 = c8 >> 3;
            }
        }
#endif
        else if (dithered || raw) {
#ifdef XG_ANDROID_HIRES
            factor8 = c8;
#else
            front8 = c8;
#endif
        } else {
            front5 = c8 >> 3;
        }
    }

    front5 = clamp(front5, 0, 31);
#ifdef XG_ANDROID_HIRES
    ivec3 front8 = clamp((factor8 * shade8) >> 7, 0, 255);
#else
    front8 = clamp(front8, 0, 255);
#endif
    uint emission = 0u;
    if ((mode & DRAW_HDR_EMISSION) != 0u && semi && (semiMode == 1u || semiMode == 3u)) {
        float peak = hdrPeak(vec3(front8)) / 255.0;
        emission = hdrEmission(smoothstep(0.35, 1.0, peak) * (semiMode == 3u ? 0.25 : 1.0));
    }
#ifdef ORDERED_LIST
    if(write) {
        uint flags=orderedFlags(resolved?mode|DRAW_FILL:mode,semi,semiMode,maskOut!=0u),front;
#ifdef ORDERED_MSAA
        flags |= (uint(gl_SampleMaskIn[0]) & 15u) << ORD_SAMPLE_SHIFT;
#endif
        flags |= (emission >> HDR_SHIFT) << ORD_HDR_SHIFT;
        if(textCover<1.0)flags|=uint(clamp(floor(textCover*255.0+0.5),1.0,254.0))<<ORD_COVER_SHIFT;
        // Collect the footprint on the display grid, where each pixel has
        // its own destination colour, mask, dither phase and depth.
#ifdef XG_PRE_LOOK
        uint modPix = (mode >> DRAW_MOD_PIX_SHIFT) & 3u;
        uint modBlur = (mode >> DRAW_MOD_BLUR_SHIFT) & 3u;
        uint modPs1 = (mode >> DRAW_MOD_PS1_SHIFT) & 3u;
        bool hasTexMod = (mode & DRAW_TEXTURED) != 0u && (modPix != 0u || modBlur != 0u);
#endif
        for (int by = 0; by < extent.y; by++) for (int bx = 0; bx < extent.x; bx++) {
            ivec2 pp = p + ivec2(bx, by);
            uint pixelFlags = flags;
            if(resolved || (mode&DRAW_FILL)!=0u)front=fill;
#ifdef XG_PRE_LOOK
            else if(modPs1==2u){
                ivec3 f5=applyPs1Color5(front8,pp,q,n,modPix,dithered);
                front=uint(f5.r)|uint(f5.g)<<5|uint(f5.b)<<10;pixelFlags|=ORD_QUANT5;
            }
            else if(modPs1==1u){
                ivec3 f5=applyPs1Color5(front8,pp,q,n,modPix,dithered);
                front=pack8((front8+expand5(f5)+1)>>1);
            }
            else if(hasTexMod && (raw || pc.color==0))front=pack8((!raw && dithered)?ditherAverage(front8):min(front8,ivec3(255)));
#endif
            else if(raw)front=pack8(front8);
            else if(pc.color==0&&dithered)front=pack8(ditherAverage(front8));
            else if(pc.color==0){front=pack8(expand5(front5));pixelFlags|=ORD_QUARTER5;}
            else {
                ivec3 f=front5;
                if(dithered) {
                    ivec2 dp=pc.color==1?q+pc.ditherOrigin:pp+pc.ditherOrigin*n;
                    f=clamp((front8+dither[(dp.y&3)*4+(dp.x&3)])>>3,0,31);
                }
                front=uint(f.r)|uint(f.g)<<5|uint(f.b)<<10;pixelFlags|=ORD_QUANT5;
            }
#ifdef DEPTH
            // Blended water marks the depth under it. Only the resolve knows
            // that depth, so carry the water's own for the bed test there.
            ivec2 zp = pp - pc.depthOrigin;
            uint z = 0u;
            if ((semi ? depthWets() && semiMode != 2u : vInvZ != 0.0 && textCover >= 1.0) &&
                all(greaterThanEqual(zp, ivec2(0))) && all(lessThan(zp, pc.depthSize))) {
                z = depthWord();
                pixelFlags |= ORD_DEPTH;
            }
            orderedAppend(pp,front,pixelFlags,z);
#else
            orderedAppend(pp,front,pixelFlags,0u);
#endif
        }
    }
#elif defined(TILE_IMAGE)
    // As draw.frag's: a fragment that writes nothing leaves the attachment
    // alone, and tile memory is read only by the fragments that are kept.
    if (write) {
        // Even an opaque HUD pixel or fade keeps the surface coverage
        // underneath it. A later fringe must still skip that pixel.
        bool keepCoverage = !resolved && (mode & (DRAW_SURFACE | DRAW_FILL)) == 0u;
        uint dst = checkDestination ? checkedPixel :
                   (semi || textCover < 1.0 || keepCoverage ? TILE_READ(tilePixel) : 0u);
        outPixel = hiPixel(dst, p, q, mode, resolved, fill, raw, semi, semiMode, dithered, front8, front5, maskOut, emission);
#ifdef DEPTH
        // Finish the fragment's depth before reading the tile. Branching
        // back into depthWord after the read makes the PowerVR DXT compiler
        // reject the pipeline. Use the shared wet-surface test on the result.
        uint own = vInvZ != 0.0 ? depthWord() : 0u;
        bool replaceZ = vInvZ != 0.0 && !semi && textCover >= 1.0;
        bool candidate = semi && depthWets();
        uint d = TILE_READ(tileDepth);
        outDepth = replaceZ ? own : wetDepth(d, semiMode, own, candidate);
#endif
    } else {
        discard;
    }
#elif defined(DIRECT)
    // Nothing here reads the pixel under the fragment: hiPixel's word for an
    // opaque face, a fill or a seam strip is the same over any (vk.c
    // hiDirectClass keeps every other kind on the lists).
    if (!write) discard;
#ifdef COARSE
    // Display-grid dither varies within the footprint. Carry the input
    // channels untouched so the copy back can quantize each output pixel.
#ifdef XG_PRE_LOOK
    if (dithered && pc.color == 2 && ((mode >> DRAW_MOD_PS1_SHIFT) & 3u) == 0u) {
#else
    if (dithered && pc.color == 2) {
#endif
        uint covered = (mode & (DRAW_SURFACE | DRAW_FRINGE)) != 0u ? COVERED : 0u;
        outPixel = pack8(front8) | maskOut | covered | 0x4000000u;
    } else
#endif
    outPixel = hiPixel(0u, p, q, mode, resolved, fill, raw, semi, semiMode, dithered, front8, front5, maskOut, emission);
#ifdef SMOOTH
    outPixel |= smoothing << 26;
#endif
#ifdef DEPTH
    // The depth the lists carry with this operation (above), or none (direct.comp NONE: no depth is that word).
#ifdef COARSE
    // A footprint can cross the depth image's border. The copy clips each pixel.
    outDepth = vInvZ != 0.0 ? depthWord() : 0xFFFFFFFFu;
#else
    ivec2 zp = p - pc.depthOrigin;
    outDepth = vInvZ != 0.0 && all(greaterThanEqual(zp, ivec2(0))) && all(lessThan(zp, pc.depthSize)) ? depthWord() : 0xFFFFFFFFu;
#endif
#endif
#elif defined(FUSED)
    bool opaque = !semi && textCover >= 1.0 &&
        (mode & (DRAW_FRINGE | DRAW_CHECK_MASK)) == 0u &&
        (resolved || (mode & (DRAW_SURFACE | DRAW_FILL)) != 0u);
#ifdef MSAA
    uint allSamples = (1u << sampleCount) - 1u;
    uint coverageMask = uint(gl_SampleMaskIn[0]) & allSamples;
    opaque = opaque && coverageMask == allSamples;
#endif
#ifdef XG_PRE_LOOK
    bool sameOpaque = (nativeTrueColor || pc.color == 0 || raw || !dithered || resolved || (mode & DRAW_FILL) != 0u) &&
                      (((mode >> DRAW_MOD_PS1_SHIFT) & 3u) == 0u || resolved || (mode & DRAW_FILL) != 0u);
#else
    bool sameOpaque = nativeTrueColor || pc.color == 0 || raw || !dithered || resolved || (mode & DRAW_FILL) != 0u;
#endif
    uint wideOpaqueWord = write && writeWide && opaque ?
        hiPixel(0u, wp, wq, mode, resolved, fill, raw, false, semiMode,
                dithered, front8, front5, maskOut, emission) : 0u;
    uint nativeOpaqueWord = write && writeNative && opaque ?
        (writeWide && sameOpaque ? wideOpaqueWord :
         hiPixel(0u, p, q, mode, resolved, fill, raw, false, semiMode,
                 dithered, front8, front5, maskOut, emission)) : 0u;
#ifdef DEPTH
    bool depthReplace = vInvZ != 0.0 && !semi && textCover >= 1.0;
    bool depthWet = semi && depthWets();
    uint ownDepth = write && (depthReplace || (depthWet && semiMode == 1u)) ? depthWord() : reflectionMark();
#endif
    BEGIN_ORDERED();
#ifdef MSAA
    ivec2 sp = wp - ivec2(pc.sampleX, pc.sampleY);
    uint widePoint = uint(sp.y * pc.sampleStride + sp.x);
    bool keepSamples = pc.sampleStride != 0;
    if (write && writeNative) {
        uint point = widePoint + pc.sampleHalf;
        bool ownsDepth;
        if (opaque) {
            if (keepSamples) sampleStamps[point] = 0u;
            imageStore(hiVram, p, uvec4(nativeOpaqueWord));
            ownsDepth = true;
        } else {
            uint dst = imageLoad(hiVram, p).r;
            bool split = keepSamples && sampleStamps[point] == pc.sampleEpoch;
            ownsDepth = hiKeeps(dst, mode);
            if (coverageMask == allSamples && !split) {
                if (ownsDepth)
                    imageStore(hiVram, p, uvec4(hiPixel(dst, p, q, mode, resolved, fill, raw, semi, semiMode,
                                                        dithered, front8, front5, maskOut, emission)));
            } else if (!split) {
                uint front = ownsDepth ? hiPixel(dst, p, q, mode, resolved, fill, raw, semi, semiMode,
                                                 dithered, front8, front5, maskOut, emission) : dst;
                uint covered = uint(bitCount(coverageMask));
                uint uncovered = sampleCount - covered;
                ivec3 sum = rgb8(front) * int(covered) + rgb8(dst) * int(uncovered);
                uint energy = (front >> HDR_SHIFT) * covered + (dst >> HDR_SHIFT) * uncovered;
                bool first = (coverageMask & 1u) != 0u;
                uint flags = (first ? front : dst) & (MASK | COVERED);
                ownsDepth = first && ownsDepth;
                if (keepSamples) {
                    uint at = point * sampleCount;
                    for (uint s = 0u; s < sampleCount; ++s)
                        sceneSamples[at + s] = (coverageMask & (1u << s)) != 0u ? front : dst;
                    sampleStamps[point] = pc.sampleEpoch;
                }
                uint hdr = ((energy + sampleCount / 2u) / sampleCount) << HDR_SHIFT;
                imageStore(hiVram, p, uvec4(pack8((sum + int(sampleCount / 2u)) / int(sampleCount)) | flags | hdr));
            } else {
                uint at = point * sampleCount;
                ivec3 sum = ivec3(0);
                uint energy = 0u, flags = 0u;
                for (uint s = 0u; s < sampleCount; ++s) {
                    uint word = sceneSamples[at + s];
                    bool replace = (coverageMask & (1u << s)) != 0u && hiKeeps(word, mode);
                    if (replace)
                        word = hiPixel(word, p, q, mode, resolved, fill, raw, semi, semiMode,
                                       dithered, front8, front5, maskOut, emission);
                    sceneSamples[at + s] = word;
                    sum += rgb8(word);
                    energy += word >> HDR_SHIFT;
                    if (s == 0u) {
                        flags = word & (MASK | COVERED);
                        ownsDepth = replace;
                    }
                }
                sampleStamps[point] = pc.sampleEpoch;
                uint hdr = ((energy + sampleCount / 2u) / sampleCount) << HDR_SHIFT;
                imageStore(hiVram, p, uvec4(pack8((sum + int(sampleCount / 2u)) / int(sampleCount)) | flags | hdr));
            }
        }
#ifdef DEPTH
        ivec2 dp = p - pc.depthOrigin;
        if (ownsDepth && depthReplace &&
            all(greaterThanEqual(dp, ivec2(0))) && all(lessThan(dp, pc.depthSize))) {
            imageStore(sceneDepth, dp, uvec4(ownDepth));
        } else if (ownsDepth && depthWet &&
                   all(greaterThanEqual(dp, ivec2(0))) && all(lessThan(dp, pc.depthSize))) {
            imageStore(sceneDepth, dp, uvec4(wetDepth(imageLoad(sceneDepth, dp).r, semiMode, ownDepth)));
        }
#endif
    }
    if (write && writeWide) {
        uint point = widePoint;
        bool ownsDepth;
        if (opaque) {
            if (keepSamples) sampleStamps[point] = 0u;
            imageStore(hiWide, wp, uvec4(wideOpaqueWord));
            ownsDepth = true;
        } else {
            uint dst = imageLoad(hiWide, wp).r;
            bool split = keepSamples && sampleStamps[point] == pc.sampleEpoch;
            ownsDepth = hiKeeps(dst, mode);
            if (coverageMask == allSamples && !split) {
                if (ownsDepth)
                    imageStore(hiWide, wp, uvec4(hiPixel(dst, wp, wq, mode, resolved, fill, raw, semi, semiMode,
                                                         dithered, front8, front5, maskOut, emission)));
            } else if (!split) {
                uint front = ownsDepth ? hiPixel(dst, wp, wq, mode, resolved, fill, raw, semi, semiMode,
                                                 dithered, front8, front5, maskOut, emission) : dst;
                uint covered = uint(bitCount(coverageMask));
                uint uncovered = sampleCount - covered;
                ivec3 sum = rgb8(front) * int(covered) + rgb8(dst) * int(uncovered);
                uint energy = (front >> HDR_SHIFT) * covered + (dst >> HDR_SHIFT) * uncovered;
                bool first = (coverageMask & 1u) != 0u;
                uint flags = (first ? front : dst) & (MASK | COVERED);
                ownsDepth = first && ownsDepth;
                if (keepSamples) {
                    uint at = point * sampleCount;
                    for (uint s = 0u; s < sampleCount; ++s)
                        sceneSamples[at + s] = (coverageMask & (1u << s)) != 0u ? front : dst;
                    sampleStamps[point] = pc.sampleEpoch;
                }
                uint hdr = ((energy + sampleCount / 2u) / sampleCount) << HDR_SHIFT;
                imageStore(hiWide, wp, uvec4(pack8((sum + int(sampleCount / 2u)) / int(sampleCount)) | flags | hdr));
            } else {
                uint at = point * sampleCount;
                ivec3 sum = ivec3(0);
                uint energy = 0u, flags = 0u;
                for (uint s = 0u; s < sampleCount; ++s) {
                    uint word = sceneSamples[at + s];
                    bool replace = (coverageMask & (1u << s)) != 0u && hiKeeps(word, mode);
                    if (replace)
                        word = hiPixel(word, wp, wq, mode, resolved, fill, raw, semi, semiMode,
                                       dithered, front8, front5, maskOut, emission);
                    sceneSamples[at + s] = word;
                    sum += rgb8(word);
                    energy += word >> HDR_SHIFT;
                    if (s == 0u) {
                        flags = word & (MASK | COVERED);
                        ownsDepth = replace;
                    }
                }
                sampleStamps[point] = pc.sampleEpoch;
                uint hdr = ((energy + sampleCount / 2u) / sampleCount) << HDR_SHIFT;
                imageStore(hiWide, wp, uvec4(pack8((sum + int(sampleCount / 2u)) / int(sampleCount)) | flags | hdr));
            }
        }
#ifdef DEPTH
        ivec2 dp = wp - pc.wideDepthOrigin;
        if (ownsDepth && depthReplace &&
            all(greaterThanEqual(dp, ivec2(0))) && all(lessThan(dp, pc.wideDepthSize))) {
            imageStore(wideSceneDepth, dp, uvec4(ownDepth));
        } else if (ownsDepth && depthWet &&
                   all(greaterThanEqual(dp, ivec2(0))) && all(lessThan(dp, pc.wideDepthSize))) {
            imageStore(wideSceneDepth, dp, uvec4(wetDepth(imageLoad(wideSceneDepth, dp).r, semiMode, ownDepth)));
        }
#endif
    }
#else
    if (write && writeNative) {
        bool ownsDepth;
        if (opaque) {
            imageStore(hiVram, p, uvec4(nativeOpaqueWord));
            ownsDepth = true;
        } else {
            uint dst = imageLoad(hiVram, p).r;
            ownsDepth = hiKeeps(dst, mode);
            if (ownsDepth) {
                imageStore(hiVram, p, uvec4(hiPixel(dst, p, q, mode, resolved, fill, raw, semi, semiMode,
                                                    dithered, front8, front5, maskOut, emission)));
            }
        }
#ifdef DEPTH
        if (ownsDepth) {
            ivec2 dp = p - pc.depthOrigin;
            if (all(greaterThanEqual(dp, ivec2(0))) && all(lessThan(dp, pc.depthSize))) {
                if (depthReplace)
                    imageStore(sceneDepth, dp, uvec4(ownDepth));
                else if (depthWet)
                    imageStore(sceneDepth, dp, uvec4(wetDepth(imageLoad(sceneDepth, dp).r, semiMode, ownDepth)));
            }
        }
#endif
    }
    if (write && writeWide) {
        bool ownsDepth;
        if (opaque) {
            imageStore(hiWide, wp, uvec4(wideOpaqueWord));
            ownsDepth = true;
        } else {
            uint dst = imageLoad(hiWide, wp).r;
            ownsDepth = hiKeeps(dst, mode);
            if (ownsDepth) {
                imageStore(hiWide, wp, uvec4(hiPixel(dst, wp, wq, mode, resolved, fill, raw, semi, semiMode,
                                                     dithered, front8, front5, maskOut, emission)));
            }
        }
#ifdef DEPTH
        if (ownsDepth) {
            ivec2 dp = wp - pc.wideDepthOrigin;
            if (all(greaterThanEqual(dp, ivec2(0))) && all(lessThan(dp, pc.wideDepthSize))) {
                if (depthReplace)
                    imageStore(wideSceneDepth, dp, uvec4(ownDepth));
                else if (depthWet)
                    imageStore(wideSceneDepth, dp, uvec4(wetDepth(imageLoad(wideSceneDepth, dp).r, semiMode, ownDepth)));
            }
        }
#endif
    }
#endif
    END_ORDERED();
#else
    // These opaque fragments replace the destination's colour and flags.
    // Shade them before taking the pixel interlock and skip the image load.
    bool opaque = !semi && textCover >= 1.0 &&
        (mode & (DRAW_FRINGE | DRAW_CHECK_MASK)) == 0u &&
        (resolved || (mode & (DRAW_SURFACE | DRAW_FILL)) != 0u);
#ifdef MSAA
    uint allSamples = (1u << sampleCount) - 1u;
    uint coverageMask = uint(gl_SampleMaskIn[0]) & allSamples;
    opaque = opaque && coverageMask == allSamples;
#endif
#ifndef COARSE
    uint opaqueWord = write && opaque ?
        hiPixel(0u, p, q, mode, resolved, fill, raw, false, semiMode,
                dithered, front8, front5, maskOut, emission) : 0u;
#endif
#ifdef DEPTH
    bool depthReplace = vInvZ != 0.0 && !semi && textCover >= 1.0;
    bool depthWet = semi && depthWets();
    uint ownDepth = write && (depthReplace || (depthWet && semiMode == 1u)) ? depthWord() : reflectionMark();
#endif
    BEGIN_ORDERED();
    if (write) for (int by = 0; by < extent.y; by++) for (int bx = 0; bx < extent.x; bx++) {
        ivec2 pp = p + ivec2(bx, by); // the block's pixel (p itself at full resolution)
        bool ownsDepth;
#ifdef COARSE
        uint opaqueWord = opaque ?
            hiPixel(0u, pp, q, mode, resolved, fill, raw, false, semiMode,
                    dithered, front8, front5, maskOut, emission) : 0u;
#endif
#ifdef MSAA
        ivec2 sp = pp + vRasterShift - ivec2(pc.sampleX, pc.sampleY);
        uint point = uint(sp.y * pc.sampleStride + sp.x);
        // A single triangle has no second fragment that can read this sample history.
        bool keepSamples = pc.sampleStride != 0;
        if (opaque) {
            if (keepSamples) sampleStamps[point] = 0u;
            imageStore(DST, pp, uvec4(opaqueWord));
            ownsDepth = true;
        } else {
            uint dst = imageLoad(DST, pp).r;
            bool split = keepSamples && sampleStamps[point] == pc.sampleEpoch;
            ownsDepth = hiKeeps(dst, mode);
            if (coverageMask == allSamples && !split) {
                if (ownsDepth)
                    imageStore(DST, pp, uvec4(hiPixel(dst, pp, q, mode, resolved, fill, raw, semi, semiMode,
                                                      dithered, front8, front5, maskOut, emission)));
            } else if (!split) {
                // Before this pixel has individual sample values, every
                // covered sample blends against the same destination.
                uint front = ownsDepth ? hiPixel(dst, pp, q, mode, resolved, fill, raw, semi, semiMode,
                                                dithered, front8, front5, maskOut, emission) : dst;
                uint covered = uint(bitCount(coverageMask));
                uint uncovered = sampleCount - covered;
                ivec3 sum = rgb8(front) * int(covered) + rgb8(dst) * int(uncovered);
                uint energy = (front >> HDR_SHIFT) * covered + (dst >> HDR_SHIFT) * uncovered;
                bool first = (coverageMask & 1u) != 0u;
                uint flags = (first ? front : dst) & (MASK | COVERED);
                ownsDepth = first && ownsDepth;
                if (keepSamples) {
                    uint at = point * sampleCount;
                    for (uint s = 0u; s < sampleCount; ++s)
                        sceneSamples[at + s] = (coverageMask & (1u << s)) != 0u ? front : dst;
                    sampleStamps[point] = pc.sampleEpoch;
                }
                uint hdr = ((energy + sampleCount / 2u) / sampleCount) << HDR_SHIFT;
                imageStore(DST, pp, uvec4(pack8((sum + int(sampleCount / 2u)) / int(sampleCount)) | flags | hdr));
            } else {
                uint at = point * sampleCount;
                ivec3 sum = ivec3(0);
                uint energy = 0u, flags = 0u;
                for (uint s = 0u; s < sampleCount; ++s) {
                    uint word = sceneSamples[at + s];
                    bool replace = (coverageMask & (1u << s)) != 0u && hiKeeps(word, mode);
                    if (replace)
                        word = hiPixel(word, pp, q, mode, resolved, fill, raw, semi, semiMode,
                                       dithered, front8, front5, maskOut, emission);
                    sceneSamples[at + s] = word;
                    sum += rgb8(word);
                    energy += word >> HDR_SHIFT;
                    // Mask, seam coverage and scene depth are categorical.
                    // Use the same reference sample for all three at resolve.
                    if (s == 0u) {
                        flags = word & (MASK | COVERED);
                        ownsDepth = replace;
                    }
                }
                sampleStamps[point] = pc.sampleEpoch;
                uint hdr = ((energy + sampleCount / 2u) / sampleCount) << HDR_SHIFT;
                imageStore(DST, pp, uvec4(pack8((sum + int(sampleCount / 2u)) / int(sampleCount)) | flags | hdr));
            }
        }
#else
        if (opaque) {
            imageStore(DST, pp, uvec4(opaqueWord));
            ownsDepth = true;
        } else {
            uint dst = imageLoad(DST, pp).r;
            ownsDepth = hiKeeps(dst, mode);
            if (ownsDepth) {
                imageStore(DST, pp, uvec4(hiPixel(dst, pp, q, mode, resolved, fill, raw, semi, semiMode, dithered,
                                                  front8, front5, maskOut, emission)));
            }
        }
#endif
#ifdef DEPTH
        // A fragment that replaces the pixel owns its depth; one that
        // blends (semi) or only smooths a text edge leaves it.
        ivec2 dp = pp - pc.depthOrigin;
        if (ownsDepth && depthReplace &&
            all(greaterThanEqual(dp, ivec2(0))) && all(lessThan(dp, pc.depthSize))) {
            imageStore(sceneDepth, dp, uvec4(ownDepth));
        } else if (ownsDepth && depthWet &&
                   all(greaterThanEqual(dp, ivec2(0))) && all(lessThan(dp, pc.depthSize))) {
            imageStore(sceneDepth, dp, uvec4(wetDepth(imageLoad(sceneDepth, dp).r, semiMode, ownDepth)));
        }
#endif
    }
    END_ORDERED();
#endif
}
