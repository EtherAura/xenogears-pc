#include "gpu/interpolation_core.h"
#include "pc_interpolation.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int checks, failures;
#include "test/check.h"

static InterpFrame a, b;
static HiVertex triangle[3], output[12];
static void frame(InterpFrame* f, int dx) {
    interpFrameClear(f); f->scene = 1; f->w = 320; f->h = 224; f->cleared = 1;
    f->wide = f->originX = f->originY = f->aspect = f->aspectW = f->aspectH = f->expanded = 0;
    f->viewX = f->viewY = 0; f->viewW = 320; f->viewH = 224;
    for (int i = 0; i < 3; i++) {
        triangle[i] = (HiVertex){0}; triangle[i].x = 40 + dx + (i == 1 ? 20 : 0);
        triangle[i].y = 40 + (i == 2 ? 20 : 0); triangle[i].w = 1;
        triangle[i].clipMax = 319u | 223u << 16;
        triangle[i].r = 248;
    }
    interpFrameDraw(f, triangle, 3, 123, 17, 42);
}
static void toggleMode(InterpFrame* f, uint32_t bits) {
    for (int i = 0; i < 3; i++) f->vertices[i].mode ^= bits;
}
static int heldByAttributes(void) {
    const char* reason = interpDrawMismatch(&a, &b, 0);
    return reason && !strcmp(reason, "draw-attributes");
}
/* DRAW_WALK_TEXELS is a note for the replay, not a way to draw: a face that has it in one frame only
 * still moves. Every other mode bit holds the face, whether the mark differs too or not. Takes
 * diagnostics()'s frames, one face 10 pixels apart, and leaves them as they were. */
static int walkMark(void) {
    static const char* const names[] = {"earlier", "later"};
    InterpFrame* const frames[] = {&a, &b};
    for (int m = 0; m < 2; m++) {
        toggleMode(frames[m], DRAW_WALK_TEXELS);
        const char* reason = interpDrawMismatch(&a, &b, 0);
        EXPECTF(!reason, "mark in the %s frame: %s", names[m], reason ? reason : "");
        EXPECTF(interpFramesMove(&a, &b), "mark in the %s frame", names[m]);
        EXPECTF(interpFrameVertices(&a, &b, 0.5, output, 12) == 3, "mark in the %s frame", names[m]);
        for (int i = 0; i < 3; i++) {
            EXPECTF(output[i].x == a.vertices[i].x + 5 && output[i].y == a.vertices[i].y,
                    "mark in the %s frame: vertex %d at %g", names[m], i, (double)output[i].x);
            /* the replay draws the earlier frame's face, its mark (or none) with it */
            EXPECTF(output[i].mode == a.vertices[i].mode, "mark in the %s frame: vertex %d", names[m], i);
        }
        toggleMode(frames[m], DRAW_WALK_TEXELS);
    }
    for (int bit = 0; bit < 32; bit++) {
        if (1u << bit == DRAW_WALK_TEXELS) continue;
        toggleMode(&b, 1u << bit);
        EXPECTF(heldByAttributes(), "mode bit %d", bit);
        for (int m = 0; m < 2; m++) {
            toggleMode(frames[m], DRAW_WALK_TEXELS);
            EXPECTF(heldByAttributes(), "mode bit %d, mark in the %s frame", bit, names[m]);
            toggleMode(frames[m], DRAW_WALK_TEXELS);
        }
        toggleMode(&b, 1u << bit);
    }
    return failures;
}
/* The scene's depth goes half way, with the mark both frames carry. Where one has another mark, or none, the depth stays
 * the earlier frame's. walkMark's frames, left as they were. */
static int depthMarks(void) {
    static const float marks[] = {1, SCENE_Z_LIT, SCENE_Z_WET};
    for (int i = 0; i < 9; i++) {
        float from = marks[i / 3], to = marks[i % 3];
        for (int k = 0; k < 3; k++) { a.vertices[k].z = 1000 * from; b.vertices[k].z = 3000 * to; }
        CHECK(interpFrameVertices(&a, &b, 0.5, output, 12) == 3);
        for (int k = 0; k < 3; k++)
            EXPECTF(output[k].z == (from == to ? 2000 : 1000) * from, "marks %d: vertex %d at %g", i, k, (double)output[k].z);
    }
    for (int k = 0; k < 3; k++) a.vertices[k].z = b.vertices[k].z = 0;
    return failures;
}
static int diagnostics(void) {
    uint8_t rgba[1003*4];
    uint8_t everyWord[65537*4];
    for(unsigned i=0;i<65536;i++) {
        for(int k=0;k<3;k++){unsigned c=i>>(5*k)&31;everyWord[i*4+k]=(uint8_t)(c<<3|c>>2);}
        everyWord[i*4+3]=i?(i&32768?128:255):0;
    }
    memset(everyWord+65536*4,0,3);everyWord[65536*4+3]=255;
    interpFrameClear(&a);uint32_t everyOffset,everyFormat;
    CHECK(interpFrameSample(&a,everyWord,65537,&everyOffset,&everyFormat));
    CHECK((everyFormat&INTERP_SAMPLE_OPAQUE_BLACK)&&a.pixelCount==34818);
    CHECK(interpSampleEqual(&a,everyOffset,everyFormat,everyWord,65537));
    /* More than 256 native colours, odd count, transparency and STP retain
     * every RGBA byte in half the storage. Non-native RGBA stays exact. */
    for(int i=0;i<1003;i++) {
        unsigned c=i%10?i+1:0;if(i%2&&c)c|=32768;
        for(int k=0;k<3;k++){unsigned v=c>>(k*5)&31;rgba[i*4+k]=(uint8_t)(v<<3|v>>2);}
        rgba[i*4+3]=c?(c&32768?128:255):0;
    }
    interpFrameClear(&a);uint32_t nativeOffset,nativeFormat;
    CHECK(interpFrameSample(&a,rgba,1003,&nativeOffset,&nativeFormat));
    CHECK((nativeFormat&INTERP_SAMPLE_NATIVE_WORD)&&a.pixelCount==502);
    CHECK(interpSampleEqual(&a,nativeOffset,nativeFormat,rgba,1003));
    rgba[3]=255; /* distinguish opaque black from PS1's transparent zero */
    interpFrameClear(&a);CHECK(interpFrameSample(&a,rgba,1003,&nativeOffset,&nativeFormat));
    CHECK((nativeFormat&INTERP_SAMPLE_OPAQUE_BLACK)&&a.pixelCount==534&&interpSampleEqual(&a,nativeOffset,nativeFormat,rgba,1003));
    rgba[0]=1; /* non-native channel values remain full RGBA */
    interpFrameClear(&a);CHECK(interpFrameSample(&a,rgba,1003,&nativeOffset,&nativeFormat));
    CHECK(!nativeFormat&&a.pixelCount==1003&&interpSampleEqual(&a,nativeOffset,nativeFormat,rgba,1003));
    frame(&a, 0); frame(&b, 10);
    CHECK(interpFramesMismatch(&a, &b) == NULL);
    CHECK(!strcmp(interpFramesMismatch(NULL, &b), "missing-endpoint"));
    b.scene++; CHECK(!strcmp(interpFramesMismatch(&a, &b), "scene-change")); b.scene--;
    b.w++; CHECK(!strcmp(interpFramesMismatch(&a, &b), "viewport-change")); b.w--;
    b.viewW++; CHECK(!strcmp(interpFramesMismatch(&a, &b), "viewport-change")); b.viewW--;
    b.viewH++; CHECK(!strcmp(interpFramesMismatch(&a, &b), "viewport-change")); b.viewH--;
    b.originY++; CHECK(!strcmp(interpFramesMismatch(&a, &b), "viewport-change")); b.originY--;
    b.wide++; CHECK(!strcmp(interpFramesMismatch(&a, &b), "viewport-change")); b.wide--;
    b.aspectW++; CHECK(!strcmp(interpFramesMismatch(&a, &b), "viewport-change")); b.aspectW--;
    b.expanded++; CHECK(!strcmp(interpFramesMismatch(&a, &b), "viewport-change")); b.expanded--;
    b.viewY = 258; CHECK(interpFramesCompatible(&a, &b)); b.viewY = 0; /* another framebuffer slot */
    b.background++; CHECK(!strcmp(interpFramesMismatch(&a, &b), "background-change")); b.background--;
    b.draws[0].material++; CHECK(!strcmp(interpDrawMismatch(&a, &b, 0), "texture-change")); b.draws[0].material--;
    b.draws[0].count = 6; CHECK(!strcmp(interpDrawMismatch(&a, &b, 0), "topology-change")); b.draws[0].count = 3;
    b.vertices[0].x = 100; CHECK(!strcmp(interpFramesMismatch(&a, &b), "motion-bound")); b.vertices[0].x = 50;
    b.vertices[0].w = 0; CHECK(!strcmp(interpFramesMismatch(&a, &b), "invalid-projection")); b.vertices[0].w = 1;
    b.vertices[0].u++; CHECK(!strcmp(interpDrawMismatch(&a, &b, 0), "draw-attributes")); b.vertices[0].u--;
    CHECK(!walkMark());
    CHECK(!depthMarks());
    /* Depth-cued terrain: a palette step (material, the texture word's top
     * half) keeps the face moving; its texture page or UVs still hold it. */
    a.draws[0].kind = b.draws[0].kind = PC_INTERP_TERRAIN;
    b.draws[0].material++; CHECK(interpDrawMismatch(&a, &b, 0) == NULL); b.draws[0].material--;
    for (int i = 0; i < 3; i++) b.vertices[i].tex += 0x10000u;
    CHECK(interpDrawMismatch(&a, &b, 0) == NULL);
    for (int i = 0; i < 3; i++) b.vertices[i].tex -= 0x10000u;
    b.vertices[0].tex ^= 1u; CHECK(!strcmp(interpDrawMismatch(&a, &b, 0), "draw-attributes")); b.vertices[0].tex ^= 1u;
    b.vertices[0].u++; CHECK(!strcmp(interpDrawMismatch(&a, &b, 0), "draw-attributes")); b.vertices[0].u--;
    a.draws[0].kind = b.draws[0].kind = PC_INTERP_MODEL;
    frame(&a, -39); frame(&b, -41);
    CHECK(interpFramesCompatible(&a, &b));
    frame(&a, 0); frame(&b, 0);
    for (int i = 0; i < 3; i++) {
        b.vertices[i].x = 100 - a.vertices[i].x;
        b.vertices[i].y = 100 - a.vertices[i].y;
    }
    CHECK(!strcmp(interpDrawMismatch(&a, &b, 0), "winding-change"));
    CHECK(interpFrameVertices(&a, &b, 0.5, output, 6) == 3 && output[0].x == a.vertices[0].x);
    interpFrameReject(&a, "texture-feedback"); interpFrameReject(&a, "later-failure");
    CHECK(!a.valid && !strcmp(a.rejection, "texture-feedback"));
    interpFrameClear(&a); CHECK(a.valid && !a.rejection);
    /* A face with no partner, or an index past the draws, is missing; a
     * collapsed wave edge on one side only holds the face. */
    frame(&a, 0); frame(&b, 0);
    CHECK(!strcmp(interpDrawMismatch(&a, &b, a.drawCount), "missing-face"));
    CHECK(!strcmp(interpDrawMismatch(NULL, &b, 0), "missing-face"));
    a.draws[0].collapse = 1; b.draws[0].collapse = 0;
    CHECK(!strcmp(interpDrawMismatch(&a, &b, 0), "wave-edge-change"));
    a.draws[0].collapse = 0;
    interpFrameClear(&b); b.scene = 1; b.w = 320; b.h = 224; b.cleared = 1;
    CHECK(interpFrameDraw(&b, triangle, 3, 124, 17, 42));
    CHECK(!strcmp(interpDrawMismatch(&a, &b, 0), "missing-face"));
    /* Draws outside whole triangles are refused as a capacity failure. */
    frame(&b, 0);
    CHECK(!interpFrameDraw(&b, triangle, 0, 456, 1, 42) && !b.valid && !strcmp(b.rejection, "snapshot-capacity"));
    frame(&b, 0);
    CHECK(!interpFrameDraw(&b, output, 4, 456, 1, 42) && !b.valid && !strcmp(b.rejection, "snapshot-capacity"));
    CHECK(b.drawCount == 1 && b.vertexCount == 3);
    frame(&a, 0); frame(&b, 0);
    a.frozen = b.frozen = 1;
    a.frozenRect = b.frozenRect = INTERP_TRANSITION_SOURCE;
    a.draws[0].kind = b.draws[0].kind = PC_INTERP_TRANSITION;
    for (int i = 0; i < 3; i++) { a.vertices[i].r = 100; b.vertices[i].r = 112; }
    CHECK(interpFramesMotionKinds(&a, &b) == (1u << PC_INTERP_TRANSITION));
    CHECK(interpFrameVertices(&a, &b, .5, output, 12) == 3 && output[0].r == 106);
    b.frozenRect.x1++; CHECK(!strcmp(interpFramesMismatch(&a,&b), "capture-size")); b.frozenRect.x1--;
    b.frozen = 0; CHECK(!strcmp(interpFramesMismatch(&a,&b), "capture-change")); b.frozen = 1;
    a.draws[0].kind = b.draws[0].kind = PC_INTERP_MODEL;
    CHECK(!interpFramesMotionKinds(&a, &b));
    CHECK(interpFrameVertices(&a, &b, .5, output, 12) == 3 && output[0].r == 100);
    /* Copy operations pair in order; a missing one or a changed size is a
     * capture order change. A source row on the display (data bit 0) is
     * compared relative to each frame's framebuffer slot (viewY). */
    frame(&a, 0); frame(&b, 10);
    CHECK(interpFrameOp(&a, (InterpOp){.kind = INTERP_OP_COPY, .w = 16, .h = 16}));
    CHECK(!strcmp(interpFramesMismatch(&a, &b), "capture-order-change"));
    frame(&a, 0); frame(&b, 10);
    CHECK(interpFrameOp(&a, (InterpOp){.kind = INTERP_OP_COPY, .w = 16, .h = 16}));
    CHECK(interpFrameOp(&b, (InterpOp){.kind = INTERP_OP_COPY, .w = 17, .h = 16}));
    CHECK(!strcmp(interpFramesMismatch(&a, &b), "capture-order-change"));
    frame(&a, 0); frame(&b, 10);
    a.viewY = 0; b.viewY = 258;
    CHECK(interpFrameOp(&a, (InterpOp){.kind = INTERP_OP_COPY, .data = 1, .sy = 10, .w = 16, .h = 16}));
    CHECK(interpFrameOp(&b, (InterpOp){.kind = INTERP_OP_COPY, .data = 1, .sy = 268, .w = 16, .h = 16}));
    CHECK(interpFramesMismatch(&a, &b) == NULL);
    b.ops[0].sy++; CHECK(!strcmp(interpFramesMismatch(&a, &b), "capture-order-change")); b.ops[0].sy--;
    /* Each frozen rectangle keeps its size (the count itself is a capture change). */
    frame(&a, 0); frame(&b, 10);
    a.frozenCount = b.frozenCount = 1;
    a.frozenRects[0] = (VRect){0, 0, 63, 31};
    b.frozenRects[0] = (VRect){0, 0, 64, 31};
    CHECK(!strcmp(interpFramesMismatch(&a, &b), "capture-size"));
    b.frozenRects[0] = (VRect){10, 20, 73, 51};
    CHECK(interpFramesMismatch(&a, &b) == NULL);
    frame(&a, 0); frame(&b, 10);
    b.valid = 0; CHECK(!strcmp(interpFramesMismatch(&a, &b), "invalid-snapshot")); b.valid = 1;
    b.cleared = 0; CHECK(!strcmp(interpFramesMismatch(&a, &b), "missing-clear")); b.cleared = 1;
    /* Cleared frames with nothing drawn, or only authored layers (object 0),
     * carry no geometry to follow. */
    interpFrameClear(&a); a.cleared = 1;
    interpFrameClear(&b); b.cleared = 1;
    CHECK(!strcmp(interpFramesMismatch(&a, &b), "empty-snapshot"));
    CHECK(interpFrameDraw(&a, triangle, 3, 0, 0, 0));
    CHECK(interpFrameDraw(&b, triangle, 3, 0, 0, 0));
    CHECK(!strcmp(interpFramesMismatch(&a, &b), "no-identified-geometry"));
    return 0;
}
static int feedback(void) {
    HiVertex v[3]={{0}};int32_t rows[8+8*48]={176,48,69904,0,0,0,0,176};uint32_t steps[15*48];
    const float x[3]={9,24,9},y[3]={176,176,224},u[3]={0,16,0},vv[3]={176,176,192};
    for(int k=0;k<3;k++) {
        v[k].x=x[k];v[k].y=y[k];v[k].u=u[k];v[k].v=vv[k];v[k].sample[0]=12;
        v[k].uvMin=176u<<16;v[k].uvMax=15u|192u<<16;
    }
    for(int i=0;i<48;i++) {
        int32_t* r=rows+8+i*8;r[0]=9;r[1]=(24*48-15*i+47)/48-1;
        r[2]=32768;r[3]=176*65536+32768+21840*i;
    }
    int overlap=0;VRect box={9,176,23,223};
    CHECK(interpCaptureSteps(v,rows,box,steps,1,&overlap)==8&&overlap);
    CHECK(steps[11*15+10]==0&&steps[4*15+13]==0);
    /* At 2x, native block (19,187) also samples block (22,180).
     * The old 1x-only graph put both in step0, although the latter must
     * finish first. This is the real 32:9 wave regression. */
    CHECK(interpCaptureSteps(v,rows,box,steps,2,&overlap)>=8&&overlap);
    CHECK(steps[11*15+10]>steps[4*15+13]);
    CHECK(interpCaptureSteps(v,rows,box,steps,4,&overlap)>=8&&overlap);
    CHECK(steps[11*15+10]>steps[4*15+13]);
    HiVertex sample={.uvMax=31u|31u<<16,.sample={16u|32u<<16,0,0,0},.texWindow=1u|3u<<5|1u<<10|2u<<15};
    VRect rect;CHECK(interpCaptureRect(&sample,&rect));CHECK(rect.x0==24&&rect.x1==47&&rect.y0==48&&rect.y1==55);
    sample.sample[0]=sample.texWindow=0;sample.uvMin=254;sample.uvMax=258;
    CHECK(interpCaptureRect(&sample,&rect));CHECK(rect.x0==0&&rect.x1==255);
    frame(&a,0);frame(&b,0);
    a.draws[0].kind=b.draws[0].kind=PC_INTERP_WAVE;a.draws[0].collapse=b.draws[0].collapse=1;
    for(int k=0;k<3;k++) {a.vertices[k].u=b.vertices[k].u=k==1?16:0;a.vertices[k].v=b.vertices[k].v=k==2?16:0;}
    b.vertices[0].x=b.vertices[2].x=60;b.vertices[1].x=50;
    CHECK(!interpDrawMismatch(&a,&b,0));
    CHECK(interpFrameVertices(&a,&b,.5,output,12)==3&&output[0].x==50&&output[1].x==55);
    CHECK(interpFrameVertices(&a,&b,.75,output,12)==3&&output[0].x==55&&output[1].x==55&&output[2].x==55);
    b.vertices[0].y=b.vertices[1].y=60;b.vertices[2].y=40;
    CHECK(!strcmp(interpDrawMismatch(&a,&b,0),"winding-change"));
    return 0;
}

/* A perspective depth change separates mesh projection from a lerp of
 * screen positions, even when the endpoints have the same topology. */
static int testGearMatrix(const void* before, const void* after, double alpha, InterpGearMatrix* out) {
    int a = *(const int*)before, b = *(const int*)after;
    if (b == 0) return 0;
    out[1] = (InterpGearMatrix){.m = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}},
                                .t = {80, 0, (float)(a + (b - a) * alpha)}};
    return 1;
}
static int gearProjection(void) {
    frame(&a, 0);
    frame(&b, -20);
    int* near = malloc(sizeof(*near));
    int* far = malloc(sizeof(*far));
    CHECK(near && far);
    *near = 128;
    *far = 256;
    a.gears[0] = (InterpGearRig){.identity=1, .pose=near, .size=sizeof(*near), .evaluate=testGearMatrix};
    b.gears[0] = (InterpGearRig){.identity=1, .pose=far, .size=sizeof(*far), .evaluate=testGearMatrix};
    a.gearCount = b.gearCount = 1;
    InterpGearVertex local[3] = {
        {.local={0, 0, 0}, .screen=64, .center={0, 40}, .perspective=1},
        {.local={40, 0, 0}, .screen=64, .center={0, 40}, .perspective=1},
        {.local={0, 40, 0}, .screen=64, .center={0, 40}, .perspective=1}
    };
    interpFrameGearDraw(&a, 1, 1, local);
    CHECK(interpFrameVertices(&a, &b, 0.0, output, 12) == 3 && output[0].x == 40);
    CHECK(interpFrameVertices(&a, &b, 0.5, output, 12) == 3);
    CHECK(fabsf(output[0].x - (80 * 64.0f / 192)) < 0.004f && output[0].w == 192.0f / 4096);
    *far = 0;
    CHECK(interpFrameVertices(&a, &b, 0.5, output, 12) == 3 && output[0].x == 40);
    interpFrameFree(&a);
    interpFrameFree(&b);
    return 0;
}

/* A gear draw with no usable rig, bone or vertices is held: it keeps the
 * earlier endpoint's pose (no lerp toward the later one) and is not motion.
 * Every case but the first has a valid, moving rig, so only the named
 * argument holds the draw. */
static int gearHold(void) {
    InterpGearVertex local[3] = {
        {.local={0, 0, 0}, .screen=64, .center={0, 40}, .perspective=1},
        {.local={40, 0, 0}, .screen=64, .center={0, 40}, .perspective=1},
        {.local={0, 40, 0}, .screen=64, .center={0, 40}, .perspective=1}
    };
    const struct { unsigned rigs, gear, bone; const InterpGearVertex* vertices; } cases[] = {
        {0, 1, 1, local},                 /* gear above gearCount (no rig) */
        {1, 2, 1, local},                 /* gear above gearCount (one rig) */
        {1, 0, 1, local},                 /* gear 0 */
        {1, 1, 0, local},                 /* bone 0 */
        {1, 1, INTERP_GEAR_BONES, local}, /* bone past the skeleton */
        {1, 1, 1, NULL},                  /* no vertices */
    };
    int* near = malloc(sizeof(*near));
    int* far = malloc(sizeof(*far));
    CHECK(near && far);
    *near = 128;
    *far = 256;
    for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        frame(&a, 0);
        frame(&b, 10);
        a.gears[0] = (InterpGearRig){.identity=1, .pose=near, .size=sizeof(*near), .evaluate=testGearMatrix};
        b.gears[0] = (InterpGearRig){.identity=1, .pose=far, .size=sizeof(*far), .evaluate=testGearMatrix};
        a.gearCount = b.gearCount = cases[c].rigs;
        interpFrameGearDraw(&a, cases[c].gear, cases[c].bone, cases[c].vertices);
        CHECK(a.draws[0].gear == INTERP_GEAR_HOLD && a.gearVertexCount == 0);
        CHECK(interpFrameVertices(&a, &b, .5, output, 12) == 3 && output[0].x == 40);
        CHECK(interpFramesMotionKinds(&a, &b) == 0);
    }
    /* The same rig and draw with a valid bone does move (control). */
    frame(&a, 0);
    frame(&b, 10);
    a.gearCount = b.gearCount = 1;
    interpFrameGearDraw(&a, 1, 1, local);
    CHECK(a.draws[0].gear == 1 && a.gearVertexCount == 3);
    CHECK(interpFrameVertices(&a, &b, .5, output, 12) == 3 && output[0].x != 40);
    CHECK(interpFramesMotionKinds(&a, &b) == (1u << PC_INTERP_MECHA));
    interpFrameFree(&a);
    interpFrameFree(&b);
    return 0;
}

/* The mip arena (mipWords) is separate from the frame's base pixels: mips
 * neither grow pixelCount nor reject the frame when the arena is full. */
static int mipArena(void) {
    static uint8_t rgba[1003*4], wide[257*4];
    for (int i = 0; i < 1003; i++) {
        int k = i % 16;
        rgba[i*4] = (uint8_t)(k * 16 + 1); rgba[i*4+1] = 7; rgba[i*4+2] = 31; rgba[i*4+3] = 255;
    }
    interpFrameClear(&a);
    uint32_t baseOffset, baseFormat, offset, format, offset2, format2;
    CHECK(interpFrameSample(&a, rgba, 1003, &baseOffset, &baseFormat) && a.pixelCount == 267);
    uint32_t pixelCount = a.pixelCount;
    CHECK(interpFrameMipSample(&a, rgba, 1003, &offset, &format) && offset == 0);
    CHECK(a.mipCount == 16 + 251 && a.pixelCount == pixelCount && a.valid == 1);
    CHECK(format == (INTERP_SAMPLE_PALETTE | (15u << 24) | (1u << 17)));
    InterpFrame view = {.pixels = a.mipWords};
    CHECK(interpSampleEqual(&view, offset, format, rgba, 1003));
    CHECK(interpFrameMipSample(&a, rgba, 1003, &offset2, &format2) && offset2 == 267);
    CHECK(format2 == format && a.mipCount == 2 * 267 && a.pixelCount == pixelCount);
    /* A full arena refuses the words and leaves the frame as it was. */
    uint32_t mipCount = a.mipCount, words[1] = {0}, wordsOffset = 12345;
    CHECK(!interpFrameMipWords(&a, words, INTERP_MAX_MIP_WORDS - mipCount + 1, &wordsOffset));
    CHECK(a.mipCount == mipCount && a.valid == 1 && a.pixelCount == pixelCount && wordsOffset == 12345);
    CHECK(interpFrameMipWords(&a, words, 1, &wordsOffset) && wordsOffset == mipCount && a.mipCount == mipCount + 1);
    /* 257 opaque native colours: the base path packs them as native words,
     * the mip path keeps raw RGBA words (format 0). */
    for (int i = 0; i < 257; i++) {
        unsigned c = (unsigned)i + 1;
        for (int k = 0; k < 3; k++) { unsigned v = c >> (5*k) & 31; wide[i*4+k] = (uint8_t)(v << 3 | v >> 2); }
        wide[i*4+3] = 255;
    }
    interpFrameClear(&b);
    CHECK(interpFrameSample(&b, wide, 257, &offset, &format) && (format & INTERP_SAMPLE_NATIVE_WORD) && b.pixelCount == 129);
    mipCount = a.mipCount;
    CHECK(interpFrameMipSample(&a, wide, 257, &offset, &format) && offset == mipCount);
    CHECK(format == 0 && !(format & (INTERP_SAMPLE_NATIVE_WORD | INTERP_SAMPLE_PALETTE)));
    CHECK(a.mipCount == mipCount + 257 && a.pixelCount == pixelCount && a.valid == 1);
    CHECK(a.mipWords[offset] == ((uint32_t)wide[0] | (uint32_t)wide[1] << 8 | (uint32_t)wide[2] << 16 | 255u << 24));
    view.pixels = a.mipWords;
    CHECK(interpSampleEqual(&view, offset, format, wide, 257));
    interpFrameFree(&a);
    interpFrameFree(&b);
    return 0;
}

/* An operation records the vertex count it follows, whatever the caller
 * put there; a rejected frame takes no more and keeps its first reason.
 * Word blocks append after the frame's earlier words; an empty or
 * oversized block is a texture capacity failure that stores nothing. */
static int opsAndWords(void) {
    frame(&a, 0);
    CHECK(a.valid && a.vertexCount == 3 && a.opCount == 0);
    CHECK(interpFrameOp(&a, (InterpOp){.vertex = 99, .kind = INTERP_OP_COPY, .sy = 7, .w = 16, .h = 8}));
    CHECK(a.opCount == 1 && a.ops[0].vertex == 3 && a.ops[0].kind == INTERP_OP_COPY);
    CHECK(a.ops[0].sy == 7 && a.ops[0].w == 16 && a.ops[0].h == 8 && a.valid);
    interpFrameReject(&a, "texture-feedback");
    CHECK(!interpFrameOp(&a, (InterpOp){.kind = INTERP_OP_COPY, .w = 16, .h = 16}));
    CHECK(a.opCount == 1 && !a.valid && !strcmp(a.rejection, "texture-feedback"));
    const uint32_t first[2] = {0x11223344u, 0x55667788u};
    const uint32_t words[3] = {0x99aabbccu, 0xddeeff00u, 0x01020304u};
    uint32_t offset = 12345;
    frame(&a, 0);
    CHECK(interpFrameWords(&a, first, 2, &offset) && offset == 0 && a.pixelCount == 2);
    CHECK(interpFrameWords(&a, words, 3, &offset) && offset == 2 && a.pixelCount == 5 && a.valid);
    CHECK(!memcmp(a.pixels, first, sizeof(first)) && !memcmp(a.pixels + offset, words, sizeof(words)));
    frame(&a, 0); offset = 12345;
    CHECK(!interpFrameWords(&a, words, 0, &offset) && !a.valid && !strcmp(a.rejection, "texture-capacity"));
    CHECK(a.pixelCount == 0 && offset == 12345);
    /* A failing call's reason also outlasts a later operation's refusal. */
    CHECK(!interpFrameOp(&a, (InterpOp){.kind = INTERP_OP_COPY, .w = 16, .h = 16}));
    CHECK(a.opCount == 0 && !strcmp(a.rejection, "texture-capacity"));
    /* The count alone refuses the block, before the three words are read. */
    frame(&a, 0);
    CHECK(!interpFrameWords(&a, words, INTERP_MAX_PIXELS + 1u, &offset) && !a.valid);
    CHECK(!strcmp(a.rejection, "texture-capacity") && a.pixelCount == 0 && offset == 12345);
    interpFrameFree(&a);
    return 0;
}

/* An anisotropic footprint's inclusive texels become a half-open patch
 * [left,right) x [top,bottom) inside the sample; halves decode signed. */
static int footprintPatch(void) {
#define UV(u, v) ((uint32_t)(uint16_t)(u) | (uint32_t)(uint16_t)(v) << 16)
    int p[4];
    /* Inside the 16,32 64x32 sample: the inclusive bounds, right/bottom +1. */
    CHECK(interpFootprintPatch(UV(20, 40), UV(30, 50), 16, 32, 64, 32, p));
    CHECK(p[0] == 20 && p[1] == 40 && p[2] == 31 && p[3] == 51);
    /* One texel is a 1x1 patch; the sample's last texel is still inside. */
    CHECK(interpFootprintPatch(UV(79, 63), UV(79, 63), 16, 32, 64, 32, p));
    CHECK(p[0] == 79 && p[1] == 63 && p[2] == 80 && p[3] == 64);
    /* Negative u and v (0xFFFF) clamp to the sample's u and v, signed:
     * read unsigned, 65535 would leave nothing at a zero origin. */
    CHECK(interpFootprintPatch(UV(0xFFFF, 40), UV(30, 50), 16, 32, 64, 32, p));
    CHECK(p[0] == 16 && p[1] == 40 && p[2] == 31 && p[3] == 51);
    CHECK(interpFootprintPatch(UV(0xFFFF, 0xFFFF), UV(5, 6), 0, 0, 64, 32, p));
    CHECK(p[0] == 0 && p[1] == 0 && p[2] == 6 && p[3] == 7);
    CHECK(interpFootprintPatch(UV(20, 0xFFFF), UV(30, 50), 16, 32, 64, 32, p));
    CHECK(p[0] == 20 && p[1] == 32 && p[2] == 31 && p[3] == 51);
    /* Bounds past u+w and v+h clamp to them. */
    CHECK(interpFootprintPatch(UV(20, 40), UV(200, 100), 16, 32, 64, 32, p));
    CHECK(p[0] == 20 && p[1] == 40 && p[2] == 80 && p[3] == 64);
    CHECK(interpFootprintPatch(UV(0xFFF0, 0xFFF0), UV(300, 300), 16, 32, 64, 32, p));
    CHECK(p[0] == 16 && p[1] == 32 && p[2] == 80 && p[3] == 64);
    /* Wholly outside on any side, or a negative upper bound, leaves nothing
     * and the patch untouched. */
    const int outside[][4] = {{100, 40, 120, 50}, {80, 40, 90, 50}, {0, 40, 15, 50},
                              {20, 64, 30, 70}, {20, 0, 30, 31}, {0xFFF0, 40, 0xFFFE, 50}};
    for (int i = 0; i < 6; i++) {
        p[0] = p[1] = p[2] = p[3] = -7;
        CHECK(!interpFootprintPatch(UV(outside[i][0], outside[i][1]), UV(outside[i][2], outside[i][3]),
                                    i == 5 ? 0 : 16, 32, 64, 32, p));
        CHECK(p[0] == -7 && p[1] == -7 && p[2] == -7 && p[3] == -7);
    }
#undef UV
    return 0;
}

/* interpolationCopy's INTERP_OP_COPY flags: bit 1 when the source lies
 * wholly inside the view, bit 2 when the destination does. The left and top
 * edges are inclusive; a rectangle flush with the right or bottom is inside. */
static int copyFlags(void) {
    static InterpFrame f; /* only the view is read */
    f.viewX = 0; f.viewY = 16; f.viewW = 320; f.viewH = 224;
    /* Source and destination inside. */
    CHECK(interpCopyFlags(&f, 10, 20, 100, 50, 64, 16) == 3u);
    /* A source flush with the right edge (sx+w == viewX+viewW) is inside;
     * one pixel further out drops bit 1 only. */
    CHECK(interpCopyFlags(&f, 256, 20, 100, 50, 64, 16) == 3u);
    CHECK(interpCopyFlags(&f, 257, 20, 100, 50, 64, 16) == 2u);
    /* A destination above viewY leaves only bit 1; at viewY it is inside. */
    CHECK(interpCopyFlags(&f, 10, 20, 100, 15, 64, 16) == 1u);
    CHECK(interpCopyFlags(&f, 10, 20, 100, 16, 64, 16) == 3u);
    /* Flush with the bottom (sy+h == viewY+viewH) is inside, one past is not. */
    CHECK(interpCopyFlags(&f, 10, 224, 100, 50, 64, 16) == 3u);
    CHECK(interpCopyFlags(&f, 10, 225, 100, 50, 64, 16) == 2u);
    /* Left of viewX drops the destination's bit; both outside give 0. */
    CHECK(interpCopyFlags(&f, 0, 20, -1, 50, 64, 16) == 1u);
    CHECK(interpCopyFlags(&f, -1, 20, 300, 50, 64, 16) == 0u);
    return 0;
}

/* The transition's source rectangle: bounds are inclusive on both sides, so
 * a rectangle one pixel short of an edge misses it and one on it touches. */
static int transitionSource(void) {
    const VRect source = INTERP_TRANSITION_SOURCE;
    CHECK(source.x0 == 704 && source.y0 == 256 && source.x1 == 1023 && source.y1 == 511);
    /* Left: the rows overlap, only x1 decides. */
    CHECK(interpTransitionSourceTouched((VRect){640, 300, 703, 400}) == 0);
    CHECK(interpTransitionSourceTouched((VRect){640, 300, 704, 400}) == 1);
    /* Below: the columns overlap, only y0 decides. */
    CHECK(interpTransitionSourceTouched((VRect){800, 512, 900, 600}) == 0);
    CHECK(interpTransitionSourceTouched((VRect){800, 511, 900, 600}) == 1);
    /* Right and above. */
    CHECK(interpTransitionSourceTouched((VRect){1024, 300, 1100, 400}) == 0);
    CHECK(interpTransitionSourceTouched((VRect){800, 100, 900, 255}) == 0);
    CHECK(interpTransitionSourceTouched((VRect){800, 100, 900, 256}) == 1);
    /* Only the corner pixel 1023,511 is shared. */
    CHECK(interpTransitionSourceTouched((VRect){1023, 511, 1100, 600}) == 1);
    return 0;
}

/* A texture page's first texel, and the wide target's offset from it. */
static int tpageOrigin(void) {
    const uint32_t page = 0x11Bu; /* 15-bit texels at 704,256 */
    int x = -7, y = -7;
    interpTpageOrigin(page, 0, 0, &x, &y);
    CHECK(x == 704 && y == 256);
    /* The other page bits and the clut (the top half) are not the origin. */
    interpTpageOrigin(0xFFFFFFE0u, 0, 0, &x, &y);
    CHECK(x == 0 && y == 0);
    interpTpageOrigin(0x0Fu, 0, 1, &x, &y);
    CHECK(x == 960 && y == 0);
    /* Offset -8,-2: x in the low half, y in bits 16-30. Bit 31 (WIDE_TEX
     * sets it) changes nothing, and without wide there is no offset. */
    const uint32_t offset = 0x7FFEFFF8u;
    interpTpageOrigin(page, offset, 1, &x, &y);
    CHECK(x == 696 && y == 254);
    interpTpageOrigin(page, offset | 0x80000000u, 1, &x, &y);
    CHECK(x == 696 && y == 254);
    interpTpageOrigin(page, offset, 0, &x, &y);
    CHECK(x == 704 && y == 256);
    /* A positive y offset stays positive with bit 31 set. */
    interpTpageOrigin(page, WIDE_TEX(8, 1024), 1, &x, &y);
    CHECK(x == 712 && y == 1280);
    return 0;
}

/* A square of ground, its top edge at y (interpFrameEdgeDraw's faces, xg-afx5). */
static void groundAt(HiVertex v[6], float y) {
    static const int corner[6][2] = {{0, 0}, {20, 0}, {0, 20}, {20, 0}, {0, 20}, {20, 20}};
    for (int i = 0; i < 6; i++) {
        v[i] = (HiVertex){0};
        v[i].x = (float)(100 + corner[i][0]); v[i].y = y + (float)corner[i][1];
        v[i].w = 1; v[i].clipMax = 319u | 223u << 16;
    }
}
static int edgeFaces(void) {
    HiVertex v[6], out[64];
    /* Walking down: the ground rises 10 pixels, and a piece that was below the
     * view comes in. The picture between has it on its way, as its neighbour. */
    frame(&a, 0); frame(&b, 0);
    groundAt(v, 204); CHECK(interpFrameDraw(&a, v, 6, 500, 1, 7));
    groundAt(v, 194); CHECK(interpFrameDraw(&b, v, 6, 500, 1, 7));
    groundAt(v, 224); CHECK(interpFrameEdgeDraw(&a, v, 6, 500, 2, 7));
    groundAt(v, 214); CHECK(interpFrameDraw(&b, v, 6, 500, 2, 7));
    CHECK(interpFramesCompatible(&a, &b) && interpFramesMove(&a, &b));
    CHECK(interpFrameVertices(&a, &b, 0.5, out, 64) == 15);
    CHECK(out[3].y == 199 && out[5].y == 219);  /* the neighbour's top and bottom edge */
    CHECK(out[9].y == 219 && out[11].y == 239); /* the piece that comes in joins it: no gap */
    /* Leaving: a piece now below the view moves out beside its neighbour. */
    CHECK(interpFrameVertices(&b, &a, 0.5, out, 64) == 15 && out[9].y == 219 && out[3].y == 199);

    /* What lies outside in both frames is no motion: nothing of it shows. */
    frame(&a, 0); frame(&b, 0);
    groundAt(v, 240); CHECK(interpFrameEdgeDraw(&a, v, 6, 500, 2, 7));
    groundAt(v, 230); CHECK(interpFrameEdgeDraw(&b, v, 6, 500, 2, 7));
    CHECK(interpFramesCompatible(&a, &b) && !interpFramesMove(&a, &b));
    /* Nor does it say whether two frames belong together: jumps out there cut
     * nothing, and alone it joins none. */
    for (uint64_t face = 3; face < 8; face++) {
        groundAt(v, 224); CHECK(interpFrameEdgeDraw(&a, v, 6, 500, face, 7));
        groundAt(v, 124); CHECK(interpFrameDraw(&b, v, 6, 500, face, 7));
        groundAt(v, 124); CHECK(interpFrameDraw(&a, v, 6, 600, face, 7));
        groundAt(v, 224); CHECK(interpFrameEdgeDraw(&b, v, 6, 600, face, 7));
    }
    CHECK(interpFramesCompatible(&a, &b));
    CHECK(!strcmp(interpDrawMismatch(&a, &b, 2), "motion-bound")); /* and such a face is held */
    frame(&a, 0); frame(&b, 0); a.draws[0].outside = 1;
    CHECK(!strcmp(interpFramesMismatch(&a, &b), "no-identified-geometry"));
    frame(&a, 0); b.draws[0].outside = 1;
    CHECK(!strcmp(interpFramesMismatch(&a, &b), "no-identified-geometry"));

    /* One face has an identity: the view's own takes it, whichever comes first,
     * and neither order costs the frame. */
    frame(&a, 0); frame(&b, 0);
    groundAt(v, 224); CHECK(interpFrameEdgeDraw(&a, v, 6, 500, 2, 7));
    groundAt(v, 100); CHECK(interpFrameDraw(&a, v, 6, 500, 2, 7) && a.valid);
    groundAt(v, 224); CHECK(!interpFrameEdgeDraw(&a, v, 6, 500, 2, 7) && a.valid && a.drawCount == 3);
    groundAt(v, 110); CHECK(interpFrameDraw(&b, v, 6, 500, 2, 7));
    CHECK(interpFrameVertices(&a, &b, 0.5, out, 64) == 15 && out[3].y == 224 && out[9].y == 105);
    CHECK(!interpFrameDraw(&a, v, 6, 500, 2, 7) && !strcmp(a.rejection, "duplicate-face"));
    frame(&a, 0); CHECK(!interpFrameEdgeDraw(&a, v, 6, 0, 0, 7) && a.valid && a.drawCount == 1); /* no identity: left out */

    /* An actor's anchor is the view's part's, too. */
    frame(&a, 0); frame(&b, 0);
    groundAt(v, 224); CHECK(interpFrameEdgeDraw(&b, v, 6, 700, 1, 7)); interpFramePlacement(&b, 100, 300, 100);
    groundAt(v, 210); CHECK(interpFrameDraw(&b, v, 6, 700, 2, 7)); interpFramePlacement(&b, 100, 220, 100);
    groundAt(v, 200); CHECK(interpFrameDraw(&a, v, 6, 700, 2, 7)); interpFramePlacement(&a, 100, 210, 100);
    CHECK(interpFramesCompatible(&a, &b));
    CHECK(interpFrameVertices(&a, &b, 0.5, out, 64) == 9 && out[3].y == 205);

    /* A quarter of each store is the view's own. */
    frame(&a, 0);
    uint32_t pixels = a.pixelCount, vertices = a.vertexCount, draws = a.drawCount;
    CHECK(interpFrameEdgeRoom(&a));
    a.pixelCount = INTERP_MAX_PIXELS / 4 * 3; CHECK(!interpFrameEdgeRoom(&a)); a.pixelCount = pixels;
    a.vertexCount = INTERP_MAX_VERTICES / 4 * 3; CHECK(!interpFrameEdgeRoom(&a));
    CHECK(!interpFrameEdgeDraw(&a, v, 6, 500, 2, 7) && a.valid); a.vertexCount = vertices;
    a.drawCount = INTERP_MAX_DRAWS / 4 * 3; CHECK(!interpFrameEdgeRoom(&a)); a.drawCount = draws;
    CHECK(interpFrameEdgeDraw(&a, v, 6, 500, 2, 7));
    return 0;
}
static void snapshot(InterpFrame* f, uint64_t serial, int x, int y, int w, int h) {
    f->serial = serial; f->x = x; f->y = y; f->w = w; f->h = h;
}
/* The slot the next snapshot is built in. Each check has the search meet the
 * slot under test first, so a lost rule returns that slot instead. */
static int buildSlot(void) {
    static InterpFrame f[INTERP_FRAMES]; /* only serial and x,y,w,h are read */
    InterpTimeline t;
    /* Nothing presented or completed: next itself. */
    interpTimelineReset(&t);
    for (int next = 0; next < INTERP_FRAMES; next++) CHECK(interpFrameBuildSlot(f, next, &t) == next);
    /* Each endpoint alone, in every slot. Its serial is not newer than the
     * timeline's, so it is not pending and only the endpoint rule keeps it. */
    t.serial = 10;
    for (int s = 0; s < INTERP_FRAMES; s++) {
        snapshot(&f[s], 10, 0, 0, 320, 224);
        t.current = s; t.previous = -1;
        CHECK(interpFrameBuildSlot(f, s, &t) == (s + 1) % INTERP_FRAMES);
        snapshot(&f[s], 9, 0, 0, 320, 224);
        t.current = -1; t.previous = s;
        CHECK(interpFrameBuildSlot(f, s, &t) == (s + 1) % INTERP_FRAMES);
        snapshot(&f[s], 0, 0, 0, 0, 0);
    }
    /* Past both endpoints, the last two slots, the search wraps to 0. */
    snapshot(&f[3], 9, 0, 0, 320, 224); snapshot(&f[4], 10, 0, 0, 320, 224);
    t.previous = 3; t.current = 4;
    CHECK(interpFrameBuildSlot(f, 3, &t) == 0);
    /* Slot 1 is no endpoint: the timeline's own serial and an older one are
     * not pending, a newer one is. */
    snapshot(&f[1], 10, 0, 0, 320, 224); CHECK(interpFrameBuildSlot(f, 1, &t) == 1);
    snapshot(&f[1], 9, 0, 0, 320, 224); CHECK(interpFrameBuildSlot(f, 1, &t) == 1);
    snapshot(&f[1], 11, 0, 0, 320, 224); CHECK(interpFrameBuildSlot(f, 1, &t) == 2);
    /* A newer snapshot of the same rectangle frees the older one and is kept
     * itself, whichever slot comes first. */
    snapshot(&f[2], 12, 0, 0, 320, 224);
    CHECK(interpFrameBuildSlot(f, 1, &t) == 1);
    CHECK(interpFrameBuildSlot(f, 2, &t) == 0);
    f[1].serial = 12; f[2].serial = 11;
    CHECK(interpFrameBuildSlot(f, 1, &t) == 2);
    CHECK(interpFrameBuildSlot(f, 2, &t) == 2);
    /* A newer snapshot differing in x, y, w or h alone frees nothing: slots 1
     * to 4 are all kept. */
    const int other[][4] = {{1, 0, 320, 224}, {0, 224, 320, 224}, {0, 0, 256, 224}, {0, 0, 320, 240}};
    snapshot(&f[1], 11, 0, 0, 320, 224);
    for (int i = 0; i < 4; i++) {
        snapshot(&f[2], 12, other[i][0], other[i][1], other[i][2], other[i][3]);
        CHECK(interpFrameBuildSlot(f, 1, &t) == 0);
    }
    /* Two endpoints and three pending rectangles keep every slot. */
    snapshot(&f[0], 11, 0, 0, 320, 224); snapshot(&f[1], 9, 0, 0, 320, 224);
    snapshot(&f[2], 12, 0, 224, 320, 224); snapshot(&f[3], 10, 0, 224, 320, 224);
    snapshot(&f[4], 13, 320, 0, 320, 224);
    t.previous = 1; t.current = 3;
    for (int next = 0; next < INTERP_FRAMES; next++) CHECK(interpFrameBuildSlot(f, next, &t) == -1);
    /* With slot 2 replaced by slot 4's newer snapshot, every start finds it,
     * from 3 only as the fifth and last slot tried. */
    snapshot(&f[4], 13, 0, 224, 320, 224);
    for (int next = 0; next < INTERP_FRAMES; next++) CHECK(interpFrameBuildSlot(f, next, &t) == 2);
    return 0;
}

int main(void) {
    CHECK(!footprintPatch());
    CHECK(!copyFlags());
    CHECK(!transitionSource());
    CHECK(!tpageOrigin());
    CHECK(!buildSlot());
    CHECK(!diagnostics());
    CHECK(!opsAndWords());
    CHECK(!mipArena());
    CHECK(!feedback());
    CHECK(!gearProjection());
    CHECK(!gearHold());
    CHECK(!edgeFaces());
    /* The PS1 15-bit colour rule the pack palette and the indexed decode
     * share: 0 is transparent, bit 15 is alpha 128, else 255; c<<3|c>>2. */
    CHECK(interpColor15(0) == 0);
    CHECK(interpColor15(0x8000) == 0x80000000u);
    CHECK(interpColor15(0x7FFF) == 0xFFFFFFFFu);
    CHECK(interpColor15(0x001F) == 0xFF0000FFu);
    CHECK(interpColor15(0x8421) == 0x80080808u);
    /* Odd-length packed samples, all palette sizes and the 257-colour
     * RGBA fallback preserve transparent/STP/opaque bytes exactly. */
    uint8_t rgba[1003 * 4];
    const int colorCounts[] = {1, 2, 16, 256, 257};
    for (int c = 0; c < 5; c++) {
        int colors = colorCounts[c];
        for (int i = 0; i < 1003; i++) {
            int k = i % colors;
            rgba[i * 4] = (uint8_t)k; rgba[i * 4 + 1] = (uint8_t)(k >> 8);
            rgba[i * 4 + 2] = 31; rgba[i * 4 + 3] = k % 3 == 0 ? 0 : k % 3 == 1 ? 128 : 255;
        }
        interpFrameClear(&a);
        uint32_t offset, format;
        CHECK(interpFrameSample(&a, rgba, 1003, &offset, &format) && offset == 0);
        CHECK(interpSampleEqual(&a, offset, format, rgba, 1003));
        CHECK(a.pixelCount == (colors <= 256 ? (1003 + 3) / 4 + colors : 1003));
        CHECK(!!(format & INTERP_SAMPLE_PALETTE) == (colors <= 256));
        if (colors <= 256) CHECK(((a.pixels[colors + 2] >> 16) & 255) == (unsigned)(10 % colors));
        rgba[1002 * 4] ^= 1;
        CHECK(!interpSampleEqual(&a, offset, format, rgba, 1003));
    }
    frame(&a, 0); frame(&b, 10);
    CHECK(interpFramesCompatible(&a, &b));
    CHECK(interpFramesMove(&a, &b));
    CHECK(interpFramesMotionKinds(&a, &b) == 1);
    a.draws[0].kind = 1; CHECK(interpFramesMotionKinds(&a, &b) == 2); a.draws[0].kind = 0;
    frame(&b, 0); CHECK(!interpFramesMove(&a, &b)); frame(&b, 10);
    CHECK(interpFrameVertices(&a, &b, 0, output, 6) == 3 && output[0].x == 40);
    CHECK(interpFrameVertices(&a, &b, 0.5, output, 6) == 3 && output[0].x == 45);
    CHECK(interpFrameVertices(&a, &b, 1, output, 6) == 3 && output[0].x == 50);
    CHECK(a.vertices[0].x == 40 && b.vertices[0].x == 50);
    b.vertices[0].r = 0;
    CHECK(interpFrameVertices(&a, &b, 0.5, output, 6) == 3 && output[0].r == 248);
    b.vertices[0].r = 248;
    CHECK(!interpFrameVertices(NULL, &b, 0.5, output, 6));
    CHECK(!interpFrameVertices(&a, &b, 0.5, output, 2));
    CHECK(!interpFrameVertices(&a, &b, NAN, output, 6));
    CHECK(!interpFrameVertices(&a, &b, -0.1, output, 6));
    CHECK(!interpFrameVertices(&a, &b, 1.1, output, 6));
    b.scene++; CHECK(!interpFramesCompatible(&a, &b)); b.scene--;
    b.draws[0].object++; CHECK(!interpFramesCompatible(&a, &b)); b.draws[0].object--;
    b.draws[0].face++; CHECK(!interpFramesCompatible(&a, &b)); b.draws[0].face--;
    b.draws[0].material++; CHECK(interpFramesCompatible(&a, &b) && interpDrawMismatch(&a, &b, 0)); b.draws[0].material--;
    b.vertices[0].u++; CHECK(interpFramesCompatible(&a, &b) && interpDrawMismatch(&a, &b, 0)); b.vertices[0].u--;
    b.vertices[0].clipMin++; CHECK(interpFramesCompatible(&a, &b) && interpDrawMismatch(&a, &b, 0)); b.vertices[0].clipMin--;
    b.vertices[0].x = 100; CHECK(!interpFramesCompatible(&a, &b)); b.vertices[0].x = 50;
    b.vertices[0].x = NAN; CHECK(!interpFramesCompatible(&a, &b)); b.vertices[0].x = 50;
    b.vertices[0].x = -1; CHECK(!interpFramesCompatible(&a, &b)); b.vertices[0].x = 50; /* motion bound */
    b.vertices[0].w = 0; CHECK(!interpFramesCompatible(&a, &b)); b.vertices[0].w = 1;
    b.valid = 0; CHECK(!interpFramesCompatible(&a, &b)); b.valid = 1;
    b.cleared = 0; CHECK(!interpFramesCompatible(&a, &b)); b.cleared = 1;
    b.w++; CHECK(!interpFramesCompatible(&a, &b)); b.w--;
    b.background++; CHECK(!interpFramesCompatible(&a, &b)); b.background--;
    /* An isolated projected jump holds that face. A majority jumping still
     * identifies a scene-wide discontinuity and falls back immediately. */
    frame(&a, 0); frame(&b, 10);
    for (int i = 0; i < 2; i++) {
        CHECK(interpFrameDraw(&a, a.vertices, 3, 124 + i, 17, 42));
        CHECK(interpFrameDraw(&b, b.vertices, 3, 124 + i, 17, 42));
    }
    b.vertices[0].x = 140;
    CHECK(interpFramesCompatible(&a, &b));
    CHECK(!strcmp(interpDrawMismatch(&a, &b, 0), "motion-bound"));
    CHECK(interpFrameVertices(&a, &b, 0.5, output, 12) == 9);
    CHECK(output[0].x == 40 && output[3].x == 45 && output[6].x == 45);
    b.vertices[3].x = 140;
    CHECK(!strcmp(interpFramesMismatch(&a, &b), "motion-bound"));
    b.vertices[0].x = b.vertices[3].x = 50;
    interpFramePlacement(&a, 40, 40, 100); interpFramePlacement(&b, 50, 40, 100);
    b.draws[2].anchor[2] = 0;
    CHECK(interpFramesCompatible(&a, &b));
    CHECK(!strcmp(interpDrawMismatch(&a, &b, 2), "invalid-projection"));
    CHECK(interpFrameVertices(&a, &b, 0.5, output, 12) == 9);
    CHECK(output[0].x == 45 && output[3].x == 45 && output[6].x == 40);
    /* Matching endpoint winding alone is insufficient: these triangles
     * rotate 180 degrees and collapse halfway through the interval. */
    frame(&a, 0); frame(&b, 0);
    for (int i = 0; i < 3; i++) {
        b.vertices[i].x = 100 - a.vertices[i].x;
        b.vertices[i].y = 100 - a.vertices[i].y;
    }
    CHECK(interpFramesCompatible(&a, &b) && interpDrawMismatch(&a, &b, 0));
    frame(&b, 10);
    CHECK(!interpFrameDraw(&b, triangle, 3, 123, 17, 42) && !b.valid);
    CHECK(!strcmp(b.rejection, "duplicate-face") && b.drawCount == 1);
    frame(&b, 10);
    /* PS1 OT sorting can reorder stable faces between native frames.
     * Match identities while retaining the earlier authored draw order. */
    CHECK(interpFrameDraw(&a, triangle, 3, 456, 23, 91));
    CHECK(interpFrameDraw(&b, triangle, 3, 456, 23, 91));
    frame(&b, 10); interpFrameClear(&b); b.scene = 1; b.w = 320; b.h = 224; b.cleared = 1;
    CHECK(interpFrameDraw(&b, triangle, 3, 456, 23, 91));
    CHECK(interpFrameDraw(&b, triangle, 3, 123, 17, 42));
    CHECK(interpFramesCompatible(&a, &b));
    frame(&a, 0); frame(&b, 10);
    /* Authored discrete layers do not move with the geometry. */
    CHECK(interpFrameDraw(&a, triangle, 3, 0, 0, 0));
    CHECK(interpFramesCompatible(&a, &b));
    CHECK(interpFrameVertices(&a, &b, 0.5, output, 6) == 6 && output[3].x == triangle[0].x);
    uint8_t pixels[8] = {1, 2, 3, 255, 4, 5, 6, 128}; uint32_t offset;
    CHECK(interpFramePixels(&a, pixels, 2, &offset) && offset == 0);
    memset(pixels, 0, sizeof(pixels));
    CHECK(a.pixels[0] == 0xff030201u && a.pixels[1] == 0x80060504u);
    CHECK(!interpFramePixels(&a, pixels, INTERP_MAX_PIXELS + 1u, &offset) && !a.valid);

    /* A changed animation layout keeps its old image/pose but follows the
     * independent actor anchor, even if this particular part disappears. */
    frame(&a, 0); interpFramePlacement(&a, 40, 60, 100);
    frame(&b, 10); interpFrameClear(&b); b.scene = 1; b.w = 320; b.h = 224; b.cleared = 1;
    CHECK(interpFrameDraw(&b, triangle, 3, 123, 99, 999)); interpFramePlacement(&b, 50, 60, 100);
    CHECK(interpFramesCompatible(&a, &b));
    CHECK(interpFrameVertices(&a, &b, 0.5, output, 6) == 3 && output[0].x == 45 && output[1].x == 65);
    CHECK(output[0].u == a.vertices[0].u && output[0].r == a.vertices[0].r);
    interpFramePlacement(&b, 50, 60, 200);
    CHECK(interpFrameVertices(&a, &b, 0.5, output, 6) == 3 && fabsf(output[1].x - (45 + 20.0f / 1.5f)) < 1e-5);
    b.draws[0].anchor[0] = 100; CHECK(!interpFramesCompatible(&a, &b)); b.draws[0].anchor[0] = 50;
    b.draws[0].anchor[2] = 0; CHECK(!interpFramesCompatible(&a, &b));

    InterpTimeline t;
    interpTimelineReset(&t);
    interpTimelineActivate(&t, 1, 0, 100);
    CHECK(t.previous == -1 && interpTimelineAlpha(&t, 100) == 1);
    interpTimelineActivate(&t, 2, 1, 102);
    CHECK(t.previous == 0 && t.current == 1);
    CHECK(interpTimelineAlpha(&t, 102) == 0 && interpTimelineAlpha(&t, 103) == 0.5);
    CHECK(interpTimelineAlpha(&t, 105) == 1 && interpTimelineAlpha(&t, 101) == 0);
    interpTimelineActivate(&t, 2, 1, 103);
    CHECK(t.activated == 102); /* repeated display is not another endpoint */
    interpTimelineActivate(&t, 3, 2, 105);
    CHECK(t.interval == 3 && fabs(interpTimelineAlpha(&t, 106) - 1.0 / 3) < 1e-12);
    interpTimelineActivate(&t, 4, 3, 109);
    CHECK(t.interval == 4 && interpTimelineAlpha(&t, 111) == 0.5);
    interpTimelineActivate(&t, 5, 0, 120);
    CHECK(t.previous == -1); /* stall/cut: no extrapolation */

    for (int hz = 60; hz <= 240; hz += 12) {
        InterpPacer p; interpPacerReset(&p, 1000, hz);
        uint64_t last = 1000;
        for (int i = 1; i <= hz * 10; i++) {
            uint64_t next = interpPacerDeadline(&p);
            CHECK(next > last);
            CHECK(next == 1000 + (uint64_t)i * UINT64_C(1000000000) / (uint64_t)hz);
            last = next; interpPacerAdvance(&p, next);
        }
        CHECK(last == UINT64_C(10000001000));
        interpPacerAdvance(&p, UINT64_C(20000001000));
        CHECK(interpPacerDeadline(&p) > UINT64_C(20000001000));
        interpPacerAdvance(&p, 500); CHECK(p.anchor == 500 && p.tick == 1);
    }
    InterpPacer off; interpPacerReset(&off, 0, 0); CHECK(interpPacerDeadline(&off) == UINT64_MAX);
    /* Rates outside 30-240 Hz turn the pacer off; 30 Hz is the lowest kept.
     * An off pacer ignores advances (240 Hz is the loop's last rate). */
    const int offRates[] = {29, 241};
    for (unsigned i = 0; i < sizeof(offRates)/sizeof(offRates[0]); i++) {
        interpPacerReset(&off, 1000, offRates[i]);
        CHECK(off.hz == 0 && interpPacerDeadline(&off) == UINT64_MAX);
        interpPacerAdvance(&off, 5000);
        CHECK(off.anchor == 1000 && off.tick == 1 && interpPacerDeadline(&off) == UINT64_MAX);
    }
    interpPacerReset(&off, 1000, 30);
    CHECK(off.hz == 30 && off.tick == 1 && interpPacerDeadline(&off) == UINT64_C(1000) + UINT64_C(33333333));
    int adaptive = 0, prepare = 60;
    for (int second = 0; second < 20; second++) {
        prepare = interpPrepareRate(60,prepare,60.0,&adaptive);
        CHECK(prepare == 60 && !adaptive); /* a healthy target stays fixed */
    }
    /* A device losing idle preparation opportunities must converge to its
     * output goal, without chasing an impossible rate or changing the goal. */
    for (int second = 0; second < 20; second++) {
        double delivered = fmin(64.5,prepare*.94);
        int wasAdaptive = adaptive;
        int next = interpPrepareRate(60,prepare,delivered,&adaptive);
        CHECK(next >= 60 && next <= 120);
        CHECK(wasAdaptive ? abs(next-prepare) <= 15 : next == 120);
        prepare = next;
        if (second > 5) CHECK(fmin(64.5,prepare*.94) >= 63.5);
    }
    CHECK(adaptive);
    int steady = prepare;
    for (int second = 0; second < 20; second++) {
        prepare = interpPrepareRate(60,prepare,64.5+(second%3-1)*.25,&adaptive);
        CHECK(prepare == steady); /* no oscillation around a device ceiling */
    }
    for (int second = 0; second < 30; second++) prepare = interpPrepareRate(60,prepare,20,&adaptive);
    CHECK(prepare == 120); /* bounded even when hardware cannot meet it */
    for (int second = 0; second < 20; second++) {
        prepare = interpPrepareRate(60,prepare,prepare*.99,&adaptive);
        CHECK(prepare >= 60 && prepare <= 120);
    }
    CHECK(prepare <= 75); /* release excess work when capacity returns */
    CHECK(interpPrepareRate(60,60,0,&adaptive) == 120);
    CHECK(interpPrepareRate(60,60,1e-300,&adaptive) == 120);
    CHECK(interpPrepareRate(60,75,NAN,&adaptive) == 75);
    CHECK(interpPrepareRate(60,75,INFINITY,&adaptive) == 75);
    int unchangedRates[] = {0,120,144,240};
    for (unsigned i = 0; i < sizeof(unchangedRates)/sizeof(unchangedRates[0]); i++) {
        adaptive = 1;
        CHECK(interpPrepareRate(unchangedRates[i],75,1,&adaptive) == unchangedRates[i] && !adaptive);
    }
    /* Slice 3: stationary cel sprite stepping pose phase triggers Smooth Motion. */
    {
        InterpFrame pa = {0}, pb = {0};
        HiVertex tri[3] = {{.x = 10, .y = 10, .w = 1}, {.x = 20, .y = 10, .w = 1}, {.x = 10, .y = 20, .w = 1}};
        pa.valid = pb.valid = pa.cleared = pb.cleared = 1;
        pa.scene = pb.scene = 1; pa.w = pb.w = 320; pa.h = pb.h = 224;
        pa.viewW = pb.viewW = 320; pa.viewH = pb.viewH = 224;
        CHECK(interpFrameDraw(&pa, tri, 3, 42, 0xFFFu, 100));
        interpFramePlacement(&pa, 50.0f, 60.0f, 200.0f);
        pa.draws[0].kind = PC_INTERP_SPRITE;
        pa.draws[0].pose = (InterpPoseMeta){.from = 1, .to = 2, .tween = 99, .step = 1, .ticks = 4, .active = 1};
        CHECK(interpFrameDraw(&pb, tri, 3, 42, 0xFFFu, 101));
        interpFramePlacement(&pb, 50.0f, 60.0f, 200.0f);
        pb.draws[0].kind = PC_INTERP_SPRITE;
        pb.draws[0].pose = (InterpPoseMeta){.from = 1, .to = 2, .tween = 99, .step = 2, .ticks = 4, .active = 1};
        CHECK((interpFramesMotionKinds(&pa, &pb) & (1u << PC_INTERP_SPRITE)) != 0u);
        CHECK(interpDrawPartner(&pb, &pa.draws[0]) == &pb.draws[0]);
        pb.draws[0].pose.step = 1;
        CHECK(interpFramesMotionKinds(&pa, &pb) == 0u);
        interpFrameFree(&pa); interpFrameFree(&pb);
    }
    interpFrameFree(&a); interpFrameFree(&b);
    printf("Interpolation snapshots and pacing: %d checks passed\n", checks);
    return 0;
}
