#version 450

// The hi-res copy's transfers (port/src/gpu/vk.c, hires.c): one pass over a
// rectangle of the copy (the scissor), each hi-res pixel p from its 1x pixel
// p / N or from another part of the copy.
//
//   REPLICATE  a 1x picture (VRAM, the wide target, or the scratch image
//              holding an upload) as N x N blocks
//   LOAD       an upload whose 1x colours (bits 0-14) equal a reference's
//              (VRAM's own pixel there, or a stashed StoreImage) keeps that
//              reference's hi-res pixels and takes only the mask bit from
//              the upload; other pixels are replicated (CPU round trips that
//              only set bit 15 stay hi-res)
//   MASK       the mask bit set on every pixel (a capture made semi-opaque)
//   BLIT       MoveImage with the mask bits: from another part of the copy
//              (or its scratch), checking and setting the mask per pixel
//   MOVE_UP    an overlapping vertical scroll, one invocation per row chain
//   FILL, SUBTRACT  large flat true-colour rectangles (vk.c hiFlatPrefix)
//   RESCALE    resample hi-res VRAM detail from an earlier scale (oldN in src0.x)
//              so static HD screens survive scale changes instead of snapping to 1x

const int OP_REPLICATE = 0;
const int OP_LOAD = 1;
const int OP_MASK = 2;
const int OP_BLIT = 3;
const int OP_BLUR = 4;
const int OP_FILL = 5;
const int OP_SUBTRACT = 6;
const int OP_MOVE_UP = 7;
const int OP_RESCALE = 8;

const uint MASK = 0x1000000u;

layout(set = 0, binding = 0, r16ui) uniform readonly uimage2D vram;
layout(set = 0, binding = 2, r16ui) uniform readonly uimage2D wideImg;
layout(set = 0, binding = 3, r32ui) uniform uimage2D hiVram;
layout(set = 0, binding = 4, r32ui) uniform uimage2D hiWide;
layout(set = 0, binding = 5, r16ui) uniform readonly uimage2D scratch;
layout(set = 0, binding = 6, r32ui) uniform readonly uimage2D hiScratch;
// The stash for a LOAD, the blur source, or the compact display strip.
layout(set = 1, binding = 0, r32ui) uniform uimage2D privatePicture;

layout(push_constant) uniform Util {
    int n;
    int op;
    int target;  // 0: hi-res VRAM, 1: hi-res wide target, 2: the wide display strip
    int srcKind; // REPLICATE: 0 VRAM, 1 wide target, 2 scratch; BLIT: 0 hi-res VRAM, 1 hi-res scratch
    ivec2 dst0;  // the rectangle's 1x origin in the target
    ivec2 src0;  // REPLICATE/LOAD: the source's 1x origin; BLIT: hi-res origin
    ivec2 ref0;  // LOAD: the reference's origin in the scratch image (refKind 1)
    int refKind; // LOAD: 0 VRAM's pixel at the destination, 1 the scratch image
    int hiKind;  // LOAD: 0 the copy's own pixel, 1 the stash
    ivec2 hi0;   // LOAD from the stash: its hi-res origin
    int flags;   // BLIT: 1 set the mask bit, 2 check it. FILL/SUBTRACT: packed RGB8
} pc;

uint word15(uint c) {
    ivec3 c5 = ivec3(int(c & 31u), int((c >> 5) & 31u), int((c >> 10) & 31u));
    ivec3 c8 = (c5 << 3) | (c5 >> 2);
    return uint(c8.r) | uint(c8.g) << 8 | uint(c8.b) << 16 | ((c & 0x8000u) != 0u ? MASK : 0u);
}

uint load1x(int kind, ivec2 a) {
    if (kind == 0) {
        return imageLoad(vram, ivec2(a.x & 1023, a.y & 511)).r;
    } else if (kind == 1) {
        return imageLoad(wideImg, ivec2(a.x & 2047, a.y & 2047)).r;
    }
    return imageLoad(scratch, ivec2(a.x & 1023, a.y & 511)).r;
}

uint loadTarget(ivec2 p) {
    return pc.target == 0 ? imageLoad(hiVram, p).r : imageLoad(hiWide, p).r;
}

void store(ivec2 p, uint v) {
    if (pc.target == 0) {
        imageStore(hiVram, p, uvec4(v));
    } else if (pc.target == 1) {
        imageStore(hiWide, p, uvec4(v));
    } else {
        imageStore(privatePicture, p, uvec4(v));
    }
}

// Same native-space 2x2 kernel for each subpixel phase. CPU pixels are
// traversed linearly: the right neighbour of a row's last pixel wraps to
// the next row. The narrow routine leaves its final candidate untouched;
// the existing wide routine also blurs that pixel (its padding is zero).
uint effectPixel(ivec2 p) {
    int w=pc.ref0.x*pc.n, h=pc.ref0.y*pc.n;
    if (p.x>=w) { p.x-=w; p.y+=pc.n; }
    if (p.y>=h) return 0u;
    return imageLoad(privatePicture,p+pc.src0).r;
}
uvec3 rgb5(uint p) { return uvec3(p,p>>8,p>>16) / 8u & 31u; }

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    if (pc.op == OP_MOVE_UP) {
        // The first band covers one row of each independent chain. Read
        // the next row before replacing it on the following iteration.
        int step = pc.src0.x; // displacement and exclusive bottom in hi-res pixels
        for (; p.y < pc.src0.y; p.y += step) store(p, loadTarget(p + ivec2(0, step)));
        return;
    }
    if (pc.op == OP_FILL) {
        store(p, uint(pc.flags));
        return;
    }
    if (pc.op == OP_SUBTRACT) {
        // Keep coverage and replace the mask and emission just as hiPixel does.
        uint dst = loadTarget(p);
        ivec3 back = ivec3(dst, dst >> 8, dst >> 16) & 255;
        ivec3 front = ivec3(pc.flags, pc.flags >> 8, pc.flags >> 16) & 255;
        ivec3 c = max(back - front, ivec3(0));
        store(p, (dst & 0x02000000u) | uint(c.r | (c.g << 8) | (c.b << 16)));
        return;
    }
    if (pc.op == OP_RESCALE) {
        int oldN = pc.src0.x;
        ivec2 maxS = pc.ref0 - 1;
        vec2 pos = (vec2(p) + 0.5) * (float(oldN) / float(pc.n)) - 0.5;
        vec2 clamped = clamp(pos, vec2(0.0), vec2(maxS));
        ivec2 s0 = ivec2(floor(clamped));
        ivec2 s1 = min(s0 + 1, maxS);
        vec2 f = clamped - vec2(s0);
        uint w00 = imageLoad(privatePicture, s0).r;
        uint w10 = imageLoad(privatePicture, ivec2(s1.x, s0.y)).r;
        uint w01 = imageLoad(privatePicture, ivec2(s0.x, s1.y)).r;
        uint w11 = imageLoad(privatePicture, s1).r;
        vec3 c00 = vec3(w00 & 255u, (w00 >> 8) & 255u, (w00 >> 16) & 255u);
        vec3 c10 = vec3(w10 & 255u, (w10 >> 8) & 255u, (w10 >> 16) & 255u);
        vec3 c01 = vec3(w01 & 255u, (w01 >> 8) & 255u, (w01 >> 16) & 255u);
        vec3 c11 = vec3(w11 & 255u, (w11 >> 8) & 255u, (w11 >> 16) & 255u);
        vec3 c = mix(mix(c00, c10, f.x), mix(c01, c11, f.x), f.y);
        uvec3 rgb = uvec3(clamp(round(c), vec3(0.0), vec3(255.0)));
        ivec2 sn = clamp(ivec2(floor((vec2(p) + 0.5) * (float(oldN) / float(pc.n)))), ivec2(0), maxS);
        uint upper = imageLoad(privatePicture, sn).r & 0xFF000000u;
        store(p, rgb.r | (rgb.g << 8) | (rgb.b << 16) | upper);
        return;
    }
    ivec2 q = p / pc.n;
    if (pc.op == OP_REPLICATE) {
        store(p, word15(load1x(pc.srcKind, q - pc.dst0 + pc.src0)));
    } else if (pc.op == OP_LOAD) {
        uint now = load1x(2, q - pc.dst0 + pc.src0);
        uint ref = pc.refKind == 0 ? load1x(0, q) : load1x(2, q - pc.dst0 + pc.ref0);
        uint v;
        if ((now & 0x7FFFu) == (ref & 0x7FFFu)) {
            uint hi = pc.hiKind == 0 ? loadTarget(p) : imageLoad(privatePicture, p - pc.dst0 * pc.n + pc.hi0).r;
            v = (hi & ~MASK) | ((now & 0x8000u) != 0u ? MASK : 0u);
        } else {
            v = word15(now);
        }
        store(p, v);
    } else if (pc.op == OP_BLUR) {
        ivec2 a=p-pc.dst0*pc.n;
        int pixel=(a.y/pc.n)*pc.ref0.x+a.x/pc.n;
        int end=pc.ref0.x*(pc.ref0.y-1)-(pc.target==0 ? 1 : 0);
        uint v=effectPixel(a);
        if (pc.target==1 && pc.flags!=0 && a.x>=pc.hi0.x && a.x<pc.hi0.x+320*pc.n) {
            // XG_WIDE_NOSHIFT retains the independently blurred 4:3 centre.
            v=imageLoad(privatePicture,ivec2(a.x-pc.hi0.x,a.y)).r;
        } else if (pixel<end) {
            uvec3 c=(rgb5(v)+rgb5(effectPixel(a+ivec2(pc.n,0)))+
                     rgb5(effectPixel(a+ivec2(0,pc.n)))+rgb5(effectPixel(a+ivec2(pc.n))))/4u;
            c=(c<<3)|(c>>2);
            v=c.r|(c.g<<8)|(c.b<<16); // ORGB clears the mask
        }
        store(p,v);
    } else if (pc.op == OP_MASK) {
        store(p, loadTarget(p) | MASK);
    } else {
        ivec2 s = p - pc.dst0 * pc.n + pc.src0;
        uint v = pc.srcKind == 0 ? imageLoad(hiVram, s).r : imageLoad(hiScratch, s).r;
        uint d = imageLoad(hiVram, p).r;
        if ((pc.flags & 2) == 0 || (d & MASK) == 0u) {
            imageStore(hiVram, p, uvec4(v | ((pc.flags & 1) != 0 ? MASK : 0u)));
        }
    }
}
