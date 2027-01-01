/* Replay immutable field snapshots into private GPU images. Verify endpoints,
 * a real midpoint, native/hi-res isolation, texture ownership and resets. */
#include <SDL3/SDL.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "common.h"
#include "psyq.h"
#include "pc_interpolation.h"
#include "pc_geometry.h"
#include "pc_glyph.h"
#include "pc_scene.h"
#include "gte_pc.h"
#include "gpu/field_places.h"
#include "gpu/gpu.h"
#include "gpu/gpu_internal.h"
#include "gpu/vk_internal.h" /* vk.interpolatedPictures: the replays so far */
#include "gpu/interpolation.h"
#include "gpu/shaderchain.h"
#include "gpu/split.h"
#include "pack_fixture.h"
#include "glyph_fixture.h"
#include "test/env.h"
#include "system/savestate.h"
#include "system/settings.h"

static int checks;
#include "test/check.h"
static POLY_F4 quad;
static char directory[1024];
static uint8_t* picture;
static int pictureW = 320, pictureH = 224;
static int owner;
static unsigned base;
static int flip;
static GpuDisplay display = {0, 0, 320, 224, 0, 1, 0, 0, 0, 0, 0};

static void draw(int x) {
    if (flip) {
        display.y = 256 - display.y;
        DRAWENV env; SetDefDrawEnv(&env, 0, display.y, 320, 224); PutDrawEnv(&env);
    }
    pcInterpolationFrameBegin(8, 0, display.y, 320, 224);
    RECT r = {0, display.y, 320, 224}; ClearImage(&r, 0, 0, 0);
    SetPolyF4(&quad); setRGB0(&quad, 248, 0, 0);
    quad.x0 = quad.x2 = x; quad.x1 = quad.x3 = x + 20;
    quad.y0 = quad.y1 = 40; quad.y2 = quad.y3 = 60;
    pcInterpolationObject(&owner, &quad); pcInterpolationModel(&quad); pcInterpolationPrim(&quad);
    DrawPrim(&quad); pcInterpolationObject(NULL, NULL);
    pcInterpolationFrameEnd(); interpolationPacketsDone();
}
static int shot(unsigned vblank) {
    vblank += base;
    gvkPresent(&display, vblank);
    char path[1200]; snprintf(path, sizeof(path), "%s/present_%06u.png", directory, vblank);
    SDL_Surface* p = SDL_LoadPNG(path);
    if (!p) return picture != NULL; /* dumps retain an unchanged picture */
    SDL_Surface* rgb = SDL_ConvertSurface(p, SDL_PIXELFORMAT_RGB24); SDL_DestroySurface(p);
    if (!rgb || rgb->w != pictureW || rgb->h != pictureH) { SDL_DestroySurface(rgb); return 0; }
    uint8_t* next = realloc(picture, (size_t)pictureW * pictureH * 3);
    if (!next) { SDL_DestroySurface(rgb); return 0; }
    picture = next;
    for (int y = 0; y < pictureH; y++) memcpy(picture + y * pictureW * 3, (uint8_t*)rgb->pixels + y * rgb->pitch, pictureW * 3);
    SDL_DestroySurface(rgb); return 1;
}
static int red(int x) { return picture[(50 * 320 + x) * 3] > 240; }
static int run(void) {
    base += 1000;
    CHECK(!interpolationEnabled()); interpolationSetEnabled(1);
    CHECK(gtePrecisionEnabled() && !pcGeometryActive());
    DRAWENV env; SetDefDrawEnv(&env, 0, display.y, 320, 224); PutDrawEnv(&env);
    draw(40); draw(40); CHECK(shot(100)); CHECK(red(40) && !red(39) && !red(60));
    draw(50); CHECK(shot(102)); /* exact earlier endpoint */
    CHECK(red(40) && !red(39) && !red(60));
    static uint16_t native[320 * 224], again[320 * 224];
    gvkReadback((VRect){0, display.y, 319, display.y + 223}, native, 320);
    CHECK(native[50 * 320 + 40] == 0 && native[50 * 320 + 50] == 31);
    CHECK(shot(103)); CHECK(red(45) && !red(44) && !red(65));
    gvkReadback((VRect){0, display.y, 319, display.y + 223}, again, 320);
    CHECK(!memcmp(native, again, sizeof(native)));
    CHECK(shot(104)); CHECK(red(50) && !red(49) && !red(70));
    int before, after; double alpha;
    CHECK(interpolationPicture(&display, base + 104, &before, &after, &alpha));
    pcInterpolationHeapFree(&owner, sizeof(owner));
    CHECK(!interpolationPicture(&display, base + 105, &before, &after, &alpha));
    draw(40); CHECK(shot(106)); draw(50); CHECK(shot(108));
    CHECK(interpolationPicture(&display, base + 108, &before, &after, &alpha));
    /* Readbacks preserve owned history; edits to the framebuffer reset it. */
    RECT rect = {0, display.y, 320, 224}; StoreImage(&rect, (u32*)again);
    CHECK(interpolationPicture(&display, base + 109, &before, &after, &alpha));
    MoveImage(&rect, 512, 0);
    CHECK(interpolationPicture(&display, base + 109, &before, &after, &alpha));
    LoadImage(&rect, (u32*)again);
    CHECK(!interpolationPicture(&display, base + 109, &before, &after, &alpha));
    draw(40); CHECK(shot(110)); draw(50); CHECK(shot(112));
    pcInterpolationScene();
    CHECK(!interpolationPicture(&display, base + 113, &before, &after, &alpha));
    draw(40); CHECK(shot(114)); draw(50); CHECK(shot(116));
    gpuStateLoaded(); CHECK(!interpolationPicture(&display, base + 117, &before, &after, &alpha));
    draw(40); CHECK(shot(118)); draw(50); CHECK(shot(120));
    draw(40); CHECK(shot(130)); draw(50); CHECK(shot(133));
    CHECK(shot(134)); CHECK(red(44) && !red(42) && !red(65));
    CHECK(shot(135)); CHECK(red(48) && !red(45) && !red(68));
    draw(40); CHECK(shot(140)); draw(50); CHECK(shot(144));
    CHECK(shot(145)); CHECK(red(44) && !red(41) && !red(64));
    CHECK(shot(146)); CHECK(red(45) && !red(44) && !red(65));
    CHECK(shot(147)); CHECK(red(49) && !red(46) && !red(69));
    interpolationSetEnabled(0); CHECK(shot(150)); CHECK(red(50) && !red(49));
    return 0;
}
/* Switch at a midpoint. With the comparison up, even a fresh pair of
 * compatible frames shows the latest draw. Closing it resumes smoothing. */
static int splitReplay(void) {
    base += 1000;
    interpolationSetEnabled(1);
    DRAWENV env; SetDefDrawEnv(&env, 0, display.y, 320, 224); PutDrawEnv(&env);
    const SplitView views[] = {SPLIT_LINE, SPLIT_OLD};
    for (int i = 0; i < 2; ++i) {
        unsigned t = 100 + i * 20;
        draw(40); draw(40); CHECK(shot(t));
        draw(50); CHECK(shot(t + 2)); CHECK(red(40) && !red(60));
        uint64_t replayed = vk.interpolatedPictures;
        splitSetView(views[i]);
        CHECK(interpolationSetting() && !interpolationEnabled());
        CHECK(shot(t + 3)); CHECK(red(50) && !red(49));
        draw(40); CHECK(shot(t + 4));
        draw(50); CHECK(shot(t + 6)); CHECK(shot(t + 7));
        CHECK(red(50) && !red(49) && vk.interpolatedPictures == replayed);
        splitSetView(SPLIT_OFF);
        CHECK(interpolationSetting() && interpolationEnabled());
        draw(40); draw(40); CHECK(shot(t + 8));
        draw(50); CHECK(shot(t + 10)); CHECK(shot(t + 11));
        CHECK(red(45) && !red(44) && !red(65) && vk.interpolatedPictures > replayed);
    }
    interpolationSetEnabled(0);
    return 0;
}

/* A hidden game can resume between two endpoints. F1 has already discarded
 * that history, so it can also drop the images, including frozen versions. */
static int pauseReplay(void) {
    base += 1000;
    interpolationSetEnabled(1);
    DRAWENV env; SetDefDrawEnv(&env, 0, display.y, 320, 224); PutDrawEnv(&env);
    const int last = INTERP_FRAMES * INTERP_FREEZES - 1;
    for (int pass = 0; pass < 2; pass++) {
        if (pass) {
            gpuPresentMenu(NULL);
            gpuPauseMemory(1, 1);
            for (int i = 0; i <= INTERP_FRAMES; i++)
                CHECK(!vk.interpolationImage[i] && !vk.interpolationMemory[i] && !vk.interpolationView[i]);
            CHECK(!vk.interpolationSource && !vk.interpolationCache && !vk.interpolationN);
            CHECK(!vk.interpolationFrozen[last] && !vk.interpolationFrozenN[last]);
            gpuPauseMemory(0, 1);
        }
        /* Recreate at the same dimensions, exercising both size caches. */
        unsigned t = 100 + pass * 10;
        draw(40); draw(40); CHECK(shot(t));
        draw(50); CHECK(shot(t + 2)); CHECK(red(40) && !red(39) && !red(60));
        CHECK(gvkInterpolationFreeze(INTERP_FRAMES - 1, INTERP_FREEZES - 1, (VRect){0, 0, 15, 15}, 0));
        CHECK(vk.interpolationFrozen[last] && vk.interpolationSource && vk.interpolationCache);
        CHECK(vk.interpolationImage[0] && vk.interpolationImage[INTERP_FRAMES]);
        if (!pass) {
            gpuPauseMemory(1, 0);
            CHECK(vk.interpolationFrozen[last] && vk.interpolationImage[INTERP_FRAMES]);
            gpuPauseMemory(0, 0);
        }
        CHECK(shot(t + 3)); CHECK(red(45) && !red(44) && !red(65));
    }
    interpolationSetEnabled(0);
    return 0;
}

/* Ground that moves up as the player walks down (xg-afx5): a red strip above
 * the view, the green ground, and a red strip below it, a face each. The
 * picture between has the strip that comes in where it already shows; it was
 * black there. */
static POLY_F4 ground[3];
static void groundDraw(int y) {
    static const int edge[] = {-20, 0, 224, 250};
    pcInterpolationFrameBegin(8, 0, display.y, 320, 224);
    RECT r = {0, display.y, 320, 224}; ClearImage(&r, 0, 0, 0);
    for (int i = 0; i < 3; i++) {
        POLY_F4* p = &ground[i];
        SetPolyF4(p); setRGB0(p, i == 1 ? 0 : 248, i == 1 ? 248 : 0, 0);
        p->x0 = p->x2 = 0; p->x1 = p->x3 = 320;
        p->y0 = p->y1 = (s16)(edge[i] + y); p->y2 = p->y3 = (s16)(edge[i + 1] + y);
        pcInterpolationKeyType(ground, ground, (unsigned)i, p, PC_INTERP_TERRAIN);
        DrawPrim(p);
    }
    pcInterpolationFrameEnd(); interpolationPacketsDone();
}
static int groundRow(int y, int red) {
    const uint8_t* p = picture + (y * 320 + 160) * 3;
    return red ? p[0] > 240 && p[1] < 8 : p[1] > 240 && p[0] < 8;
}
static int enteringGround(void) {
    base += 1000; interpolationSetEnabled(1);
    DRAWENV env; SetDefDrawEnv(&env, 0, display.y, 320, 224); PutDrawEnv(&env);
    for (int down = 0; down < 2; down++) {
        unsigned t = 100 + (unsigned)down * 10;
        int step = down ? 8 : -8;
        groundDraw(0); CHECK(shot(t));
        groundDraw(0); CHECK(shot(t + 2)); CHECK(groundRow(0, 0) && groundRow(223, 0));
        groundDraw(step); CHECK(shot(t + 4)); CHECK(groundRow(0, 0) && groundRow(223, 0)); /* the earlier frame */
        CHECK(shot(t + 5));                                                               /* the picture between */
        for (int y = 0; y < 224; y++) CHECK(groundRow(y, down ? y < 4 : y >= 220));
        groundDraw(step); CHECK(shot(t + 6));
        for (int y = 0; y < 224; y++) CHECK(groundRow(y, down ? y < 8 : y >= 216));
        /* and back: the strip leaves with its neighbour */
        groundDraw(0); CHECK(shot(t + 8)); CHECK(shot(t + 9));
        for (int y = 0; y < 224; y++) CHECK(groundRow(y, down ? y < 4 : y >= 220));
    }
    interpolationSetEnabled(0);
    return 0;
}
static POLY_FT4 textured;
static int texturePage = -1, textureClut;
static int keepTexturePage;
static RECT textureWindow;
static void texturedDraw(int x) {
    DRAWENV env; SetDefDrawEnv(&env, 0, 0, 320, 224); env.tw = textureWindow;
    if (keepTexturePage) env.tpage=texturePage<0?GetTPage(2,0,640,0):texturePage;
    PutDrawEnv(&env);
    pcInterpolationFrameBegin(8, 0, 0, 320, 224);
    RECT r = {0, 0, 320, 224}; ClearImage(&r, 0, 0, 0);
    SetPolyFT4(&textured); SetShadeTex(&textured, 1);
    textured.x0 = textured.x2 = x; textured.x1 = textured.x3 = x + 20;
    textured.y0 = textured.y1 = 40; textured.y2 = textured.y3 = 60;
    textured.u0 = textured.u2 = textured.v0 = textured.v1 = 0;
    textured.u1 = textured.u3 = textured.v2 = textured.v3 = 15;
    textured.tpage = texturePage < 0 ? GetTPage(2, 0, 640, 0) : texturePage; textured.clut = textureClut;
    pcInterpolationObject(&owner, &textured); pcInterpolationModel(&textured); pcInterpolationPrim(&textured);
    DrawPrim(&textured); pcInterpolationObject(NULL, NULL);
    pcInterpolationFrameEnd(); interpolationPacketsDone();
}
static int resources(void) {
    base += 1000; flip = 0; display.y = 0; interpolationSetEnabled(1);
    static uint16_t pixels[16 * 16]; RECT rect = {640, 0, 16, 16};
    for (int i = 0; i < 256; i++) pixels[i] = 31;
    LoadImage(&rect, (u32*)pixels);
    texturedDraw(40); CHECK(shot(100)); texturedDraw(50); CHECK(shot(102));
    for (int i = 0; i < 256; i++) pixels[i] = 31 << 10;
    LoadImage(&rect, (u32*)pixels); /* mutate the original after both captures */
    CHECK(shot(103)); CHECK(red(48)); /* owned snapshot still has red texels */
    uint32_t hiBefore, hiAfter;
    CHECK(gvkHiRead(0, &hiBefore, 110, 100, 1, 1));
    CHECK(shot(104)); CHECK(red(55));
    CHECK(gvkHiRead(0, &hiAfter, 110, 100, 1, 1) && hiBefore == hiAfter);
    texturedDraw(60); CHECK(shot(106)); CHECK(red(65)); /* changed face retains its authored old resource */
    int before, after; double alpha;
    CHECK(interpolationPicture(&display, base + 106, &before, &after, &alpha));
    texturedDraw(70); CHECK(shot(108)); texturedDraw(80);
    textureSetFilter(PC_TEX_3D, TEXTURE_FILTER_LINEAR);
    CHECK(shot(110));
    CHECK(interpolationPicture(&display, base + 110, &before, &after, &alpha));
    textureSetFilter(PC_TEX_3D, TEXTURE_FILTER_NEAREST);
    pcInterpolationScene();
    hiresSetUpscale(1); CHECK(gvkHiConfigure(0, HIRES_COLOR_DITHER_1X) == 0);
    uint16_t indices[4 * 16], palette[16];
    for (int i = 0; i < 64; i++) indices[i] = 0x1111;
    for (int i = 0; i < 16; i++) palette[i] = 31;
    RECT indexed = {704, 0, 4, 16}, pal = {960, 480, 16, 1};
    LoadImage(&indexed, (u32*)indices); LoadImage(&pal, (u32*)palette);
    texturePage = GetTPage(0, 0, 704, 0); textureClut = GetClut(960, 480);
    texturedDraw(40); texturedDraw(40); CHECK(shot(120)); texturedDraw(50); CHECK(shot(122)); CHECK(shot(123)); CHECK(red(48));
    for (int i = 0; i < 16; i++) palette[i] = 31 << 10;
    /* GP0 upload without LIBGPU LoadImage's explicit cache clear. */
    gpuLoad(pal.x, pal.y, pal.w, pal.h, palette); /* cached CLUT remains red */
    texturedDraw(60); CHECK(shot(124)); CHECK(red(65));
    CHECK(!interpolationPicture(&display, base + 124, &before, &after, &alpha));
    /* A state load restarts decode revisions. The same request and revision
     * in the new scene can name different pixels. */
    texturePage = -1;
    textureClut = 0;
    for (int pass = 0; pass < 2; pass++) {
        gpuStateLoaded();
        for (int i = 0; i < 256; i++) pixels[i] = pass ? 31 << 10 : 31;
        LoadImage(&rect, (u32*)pixels);
        unsigned vb = 130 + pass * 10;
        texturedDraw(40); CHECK(shot(vb));
        texturedDraw(50); CHECK(shot(vb + 2));
        CHECK(interpolationPicture(&display, base + vb + 3, &before, &after, &alpha));
        CHECK(shot(vb + 3));
        CHECK(pass ? picture[(50 * 320 + 48) * 3 + 2] > 240 && !red(48) : red(48));
    }
    interpolationSetEnabled(0);
    return 0;
}
static int dirtyCacheFootprint(void) {
    base+=1000;display.y=0;flip=0;wideReset();presentSetExpandedVertical(0);
    hiresSetUpscale(1);CHECK(gvkHiConfigure(0,HIRES_COLOR_DITHER_1X)==0);
    texturePage=-1;textureClut=0;textureWindow=(RECT){0};keepTexturePage=1;
    uint16_t pixels[16*16];for(int i=0;i<256;i++)pixels[i]=31;
    RECT rect={640,0,16,16};LoadImage(&rect,(u32*)pixels);
    interpolationSetEnabled(0);texturedDraw(40);
    gpuFill(800,0,16,16,0xf80000); /* dirty the same page, outside the sampled patch */
    CHECK(!gp0InterpolationCaptureSafe());
    TextureRequest request={GetTPage(2,0,640,0),0,0,0,0,16,16,0,0};
    const DecodedTexture* d=textureCacheGet(request);CHECK(d);
    DecodedTexture checked=*d;
    uint32_t before[1280],after[1280];gp0InterpolationCache(before);
    CHECK(gp0InterpolationTextureReason(d)==NULL);
    gp0InterpolationCache(after);CHECK(!memcmp(before,after,sizeof(before)));
    interpolationSetEnabled(1);texturedDraw(40);texturedDraw(40);CHECK(shot(100));
    texturedDraw(50);CHECK(shot(102));CHECK(shot(103));CHECK(red(48));
    int a,b;double alpha;CHECK(interpolationPicture(&display,base+103,&a,&b,&alpha));
    CHECK(!gp0InterpolationCaptureSafe()); /* the unrelated dirt was not cleared */
    /* Rendered-source decoding has its own guard; directly verify that
     * this guard also rejects a stale word inside the same UV footprint. */
    gpuFill(640,0,1,1,0xf80000);
    gp0InterpolationCache(before);
    const char* reason=gp0InterpolationTextureReason(&checked);CHECK(reason&&!strcmp(reason,"dirty-texture-cache"));
    gp0InterpolationCache(after);CHECK(!memcmp(before,after,sizeof(before)));
    keepTexturePage=0;interpolationSetEnabled(0);return 0;
}
static int nativeWordSamples(void) {
    texturePage=-1;textureClut=0;textureWindow=(RECT){0};
    uint16_t texels[256*32];uint8_t rgba[256*32*4];
    for(int i=0;i<256*32;i++) {
        unsigned c=texels[i]=(i==5*256+5||i==5*256+6||i==6*256+5)?32768:i%10?(uint16_t)((i+1)|(i%2?32768:0)):0;
        for(int k=0;k<3;k++){unsigned v=c>>(5*k)&31;rgba[i*4+k]=(uint8_t)(v<<3|v>>2);}
        rgba[i*4+3]=c?(c&32768?128:255):0;
    }
    for(int n=1;n<=2;n++) {
        base+=1000;display.y=0;flip=0;wideReset();presentSetExpandedVertical(0);hiresSetUpscale(n);
        CHECK(gvkHiConfigure(n==1?0:n,HIRES_COLOR_DITHER_1X)==(n==1?0:n));
        textureSetFilter(PC_TEX_3D,n==1?TEXTURE_FILTER_NEAREST:TEXTURE_FILTER_EDGE);
        RECT rect={640,0,256,32};LoadImage(&rect,(u32*)texels);
        interpolationSetEnabled(1);texturedDraw(40);texturedDraw(40);CHECK(shot(100));
        texturedDraw(50);CHECK(shot(102));
        int a,b;double alpha;const InterpFrame* f=interpolationPicture(&display,base+103,&a,&b,&alpha);
        CHECK(f&&f->pixelCount==256*32/2&&(f->vertices[0].sample[3]&INTERP_SAMPLE_NATIVE_WORD));
        size_t count=(size_t)320*224*n*n;uint32_t* packed=malloc(count*4),*reference=malloc(count*4);
        CHECK(packed&&reference);
        if(n==1) {
            /* A coverage bit preserves opaque black introduced by filtering.
             * Compare its GPU decode against the same owned, uncompressed
             * RGBA source, with identical geometry and sampling. */
            uint8_t source[sizeof(rgba)];memcpy(source,rgba,sizeof(source));
            memset(source+(5*256+5)*4,0,3);source[(5*256+5)*4+3]=255;
            for(int which=0;which<2;which++) {
                InterpFrame* frame=(InterpFrame*)interpolationFrame(which?b:a);frame->pixelCount=0;
                uint32_t offset,format;CHECK(interpFrameSample(frame,source,256*32,&offset,&format));
                CHECK(format&INTERP_SAMPLE_OPAQUE_BLACK);
                for(uint32_t i=0;i<frame->vertexCount;i++)frame->vertices[i].sample[3]=(frame->vertices[i].sample[3]&65535)|format;
            }
            CHECK(shot(103));CHECK(gvkInterpolationRead(packed,0,0,320,224));
            static uint16_t before[VRAM_W*VRAM_H],after[VRAM_W*VRAM_H];gpuReadVram(before);
            for(int which=0;which<2;which++) {
                InterpFrame* frame=(InterpFrame*)interpolationFrame(which?b:a);frame->pixelCount=0;
                uint32_t offset;CHECK(interpFramePixels(frame,source,256*32,&offset));
                for(uint32_t i=0;i<frame->vertexCount;i++)frame->vertices[i].sample[3]&=65535;
            }
            CHECK(shot(103));CHECK(gvkInterpolationRead(reference,0,0,320,224));
            gpuReadVram(after);CHECK(!memcmp(before,after,sizeof(before)));
        } else {
            /* Compare the same moving geometry against the original
             * per-face CPU Scale2x snapshots, at every enhanced pixel. */
            CHECK(shot(103));CHECK(gvkInterpolationRead(packed,0,0,640,448));
            for(int which=0;which<2;which++) {
                InterpFrame* frame=(InterpFrame*)interpolationFrame(which?b:a);frame->pixelCount=0;
                DecodedTexture original={0};original.request=(TextureRequest){GetTPage(2,0,640,0),0,0,0,0,256,32,0,0};
                original.rgba=rgba;original.revision=UINT64_MAX-(unsigned)which;
                for(uint32_t d=0;d<frame->drawCount;d++) {
                    const InterpDraw* draw=&frame->draws[d];HiVertex* v=&frame->vertices[draw->first];
                    TextureRequest patch=original.request;patch.u=(int16_t)v->uvMin;patch.v=(int16_t)(v->uvMin>>16);
                    patch.w=(int16_t)v->uvMax-patch.u+1;patch.h=(int16_t)(v->uvMax>>16)-patch.v+1;
                    TextureSample sample;CHECK(textureSampleGet(&original,patch,TEXTURE_FILTER_EDGE,&sample));
                    uint32_t offset;CHECK(interpFramePixels(frame,sample.rgba,(size_t)sample.w*sample.h*sample.scale*sample.scale,&offset));
                    for(uint32_t i=0;i<draw->count;i++) {
                        v[i].sample[0]=offset;v[i].sample[1]=(uint32_t)(uint16_t)sample.u|(uint32_t)(uint16_t)sample.v<<16;
                        v[i].sample[2]=(uint32_t)sample.w|(uint32_t)sample.h<<16;
                        v[i].sample[3]=(TEXTURE_FILTER_EDGE+1)|(uint32_t)sample.scale<<8;
                    }
                }
            }
            CHECK(shot(103));CHECK(gvkInterpolationRead(reference,0,0,640,448));
        }
        unsigned different=0;
        for(size_t i=0;i<count;i++)if((packed[i]&0x1ffffff)!=(reference[i]&0x1ffffff)) {
            if(different++<12)fprintf(stderr,"owned native-word mismatch n%d %zu,%zu: %08x/%08x\n",n,i%(320*n),i/(320*n),packed[i],reference[i]);
        }
        CHECK(!different);free(packed);free(reference);interpolationSetEnabled(0);
    }
    textureSetFilter(PC_TEX_3D,TEXTURE_FILTER_NEAREST);hiresSetUpscale(1);
    CHECK(gvkHiConfigure(0,HIRES_COLOR_DITHER_1X)==0);return 0;
}
static int windows(void) {
    base += 1000; flip = 0; display.y = 0;
    texturePage = -1; textureClut = 0;
    textureWindow = (RECT){8, 0, 8, 16};
    interpolationSetEnabled(1);
    static uint16_t pixels[16 * 16], native[320 * 224];
    for (int y = 0; y < 16; y++) for (int x = 0; x < 16; x++) pixels[y * 16 + x] = x < 8 ? 31 << 10 : 31;
    RECT rect = {640, 0, 16, 16}; LoadImage(&rect, (u32*)pixels);
    /* A preceding fixture may have changed resolution. Prime its new
     * private target before measuring the pair's first displayed endpoint. */
    texturedDraw(40); texturedDraw(40); CHECK(shot(100)); texturedDraw(50); CHECK(shot(102));
    CHECK(shot(103)); CHECK(red(45) && !red(44) && !red(65));
    gvkReadback((VRect){0, 0, 319, 223}, native, 320);
    CHECK(native[50 * 320 + 50] == 31 && native[50 * 320 + 40] == 0);
    int before, after; double alpha;
    CHECK(interpolationPicture(&display, base + 103, &before, &after, &alpha) && alpha == 0.5);
    textureWindow = (RECT){0}; interpolationSetEnabled(0);
    return 0;
}
static int partOwners[2], partModels[3];
static POLY_F4 parts[2][2];
static unsigned partBuffer;
static void partDraw(int delta, int swap) {
    pcInterpolationFrameBegin(172, 0, 0, 320, 224);
    RECT r = {0, 0, 320, 224}; ClearImage(&r, 0, 0, 0);
    for (int i = 0; i < 2; i++) {
        POLY_F4* q = &parts[partBuffer & 1][i];
        int x = i ? 100 - delta : 40 + delta;
        SetPolyF4(q); setRGB0(q, i ? 0 : 248, i ? 248 : 0, 0);
        q->x0 = q->x2 = x; q->x1 = q->x3 = x + 20;
        q->y0 = q->y1 = 40; q->y2 = q->y3 = 60;
        pcInterpolationKey(&partOwners[i], &partModels[i + (!i && swap ? 2 : 0)], 7, q);
        DrawPrim(q);
    }
    partBuffer++; pcInterpolationFrameEnd(); interpolationPacketsDone();
}
static int identities(void) {
    base += 1000; flip = 0; display.y = 0;
    hiresSetUpscale(1); CHECK(gvkHiConfigure(0, HIRES_COLOR_DITHER_1X) == 0);
    DRAWENV env; SetDefDrawEnv(&env, 0, 0, 320, 224); PutDrawEnv(&env);
    interpolationSetEnabled(1);
    partDraw(0, 0); CHECK(shot(100)); partDraw(10, 0); CHECK(shot(102)); CHECK(shot(103));
    CHECK(red(45) && !red(44));
    CHECK(picture[(50 * 320 + 95) * 3 + 1] > 240 && picture[(50 * 320 + 94) * 3 + 1] == 0);
    int before, after; double alpha;
    CHECK(interpolationPicture(&display, base + 103, &before, &after, &alpha));
    pcInterpolationLifetime(&partOwners[0]); partDraw(20, 0); CHECK(shot(104));
    CHECK(interpolationPicture(&display, base + 104, &before, &after, &alpha));
    CHECK(shot(105)); CHECK(red(50) && !red(49));
    CHECK(picture[(50 * 320 + 85) * 3 + 1] > 240 && picture[(50 * 320 + 84) * 3 + 1] == 0);
    partDraw(25, 0); CHECK(shot(106)); CHECK(shot(107));
    CHECK(interpolationPicture(&display, base + 107, &before, &after, &alpha));
    partDraw(30, 1); CHECK(shot(108));
    CHECK(interpolationPicture(&display, base + 108, &before, &after, &alpha));
    CHECK(shot(109)); CHECK(red(65) && !red(64));
    pcInterpolationHeapFree(partOwners, sizeof(partOwners));
    CHECK(!interpolationPicture(&display, base + 109, &before, &after, &alpha));
    interpolationSetEnabled(0); return 0;
}
static void placementDraw(int root, int pose) {
    pcInterpolationFrameBegin(8, 0, 0, 320, 224);
    RECT r = {0, 0, 320, 224}; ClearImage(&r, 0, 0, 0);
    for (int i = 0; i < (pose ? 1 : 2); i++) {
        POLY_F4* q = &parts[0][i];
        int x = root + (pose ? 8 : 24 * i);
        SetPolyF4(q); setRGB0(q, pose ? 0 : 248, pose ? 248 : 0, 0);
        q->x0 = q->x2 = x; q->x1 = q->x3 = x + (pose ? 30 : 20);
        q->y0 = q->y1 = 40; q->y2 = q->y3 = 60;
        pcInterpolationPlacement(&owner, &parts, pose ? 99 : 7 + i, q, root, 60, 100);
        DrawPrim(q);
    }
    pcInterpolationFrameEnd(); interpolationPacketsDone();
}
static int placements(void) {
    base += 1000; flip = 0; display.y = 0;
    hiresSetUpscale(1); CHECK(gvkHiConfigure(0, HIRES_COLOR_DITHER_1X) == 0);
    DRAWENV env; SetDefDrawEnv(&env, 0, 0, 320, 224); PutDrawEnv(&env);
    interpolationSetEnabled(1);
    placementDraw(40, 0); CHECK(shot(100)); placementDraw(50, 1); CHECK(shot(102)); CHECK(shot(103));
    /* Both old parts move together even though neither exists in the new
     * animation layout. The new colour/shape appears on its native step. */
    CHECK(red(45) && !red(44) && red(69) && !red(89));
    CHECK(picture[(50 * 320 + 50) * 3 + 1] == 0);
    uint16_t native[320 * 224]; gvkReadback((VRect){0, 0, 319, 223}, native, 320);
    CHECK(native[50 * 320 + 58] == (31 << 5) && native[50 * 320 + 45] == 0);
    CHECK(shot(104)); CHECK(!red(58) && picture[(50 * 320 + 58) * 3 + 1] > 240);
    interpolationSetEnabled(0); return 0;
}
static int filters(void) {
    base += 1000; display.y = 0; flip = 0; texturePage = -1; textureClut = 0;
    static uint16_t pixels[16 * 16]; RECT rect = {640, 0, 16, 16};
    for (int i = 0; i < 256; i++) pixels[i] = 31;
    LoadImage(&rect, (u32*)pixels);
    for (int n = 2; n <= 4; n += 2) for (int filter = 1; filter <= TEXTURE_FILTER_EDGE; filter++) {
        int diamond = n == 4 && filter == TEXTURE_FILTER_EDGE;
        if (diamond) {
            /* Exercise all four xBR corners in a moving snapshot. A solid
             * patch takes the five-tap early return throughout (xg-xuz6w). */
            for (int y = 0; y < 16; ++y) for (int x = 0; x < 16; ++x)
                pixels[16 * y + x] = abs(2 * x - 15) + abs(2 * y - 15) <= 12 ? 31 : 31 << 5;
            LoadImage(&rect, (u32*)pixels);
        }
        hiresSetUpscale(n); CHECK(gvkHiConfigure(n, HIRES_COLOR_DITHER_1X) == n);
        textureSetFilter(PC_TEX_3D, filter); interpolationSetEnabled(1);
        texturedDraw(40); texturedDraw(40); CHECK(shot(100)); texturedDraw(50); CHECK(shot(102)); CHECK(shot(103));
        CHECK(red(50) && !red(35));
        int before, after; double alpha;
        CHECK(interpolationPicture(&display, base + 103, &before, &after, &alpha) && alpha == 0.5);
        if (diamond) {
            /* The 20x20 quad is halfway from x=40 to x=50. Each diagonal
             * must mix the red centre with the green outside the diamond. */
            enum { side = 20 * 4 };
            uint32_t replay[side * side];
            CHECK(gvkInterpolationRead(replay, 45 * n, 40 * n, side, side));
            CHECK((replay[0] & 0xffffff) == 0xff00);
            CHECK((replay[side / 2 * side + side / 2] & 0xffffff) == 0xff);
            int mixed[4] = {0};
            for (int y = 0; y < side; ++y) for (int x = 0; x < side; ++x) {
                uint32_t c = replay[y * side + x];
                if ((c & 255) && (c & 0xff00)) ++mixed[(y >= side / 2) * 2 + (x >= side / 2)];
            }
            for (int i = 0; i < 4; ++i) CHECK(mixed[i] > 0);
        }
        interpolationSetEnabled(0); base += 100;
    }
    textureSetFilter(PC_TEX_3D, TEXTURE_FILTER_NEAREST);
    return 0;
}
static int replacements(void) {
    base += 1000; display.y = 0; flip = 0;
    hiresSetUpscale(2); hiresSetColor(HIRES_COLOR_DITHER_1X); CHECK(gvkHiConfigure(2, HIRES_COLOR_DITHER_1X) == 2);
    uint16_t indices[4 * 16], palette[16] = {0, 31, 31 << 5};
    for (int i = 0; i < 64; i++) indices[i] = 0x1111;
    RECT image = {704, 0, 4, 16}, clut = {960, 480, 16, 1};
    LoadImage(&image, (u32*)indices); LoadImage(&clut, (u32*)palette);
    texturePage = GetTPage(0, 0, 704, 0); textureClut = GetClut(960, 480);
    TextureRequest req = {texturePage, textureClut, 0, 0, 0, 16, 16, 0, 0};
    const DecodedTexture* original = textureCacheGet(req); CHECK(original);
    DecodedTexture key = *original;
    char root[1200]; snprintf(root, sizeof(root), "%s/pack", directory); CHECK(packDir(root));
    uint8_t replacement[32 * 32 * 4];
    for (int i = 0; i < 32 * 32; i++) { memset(replacement + i * 4, 2, 3); replacement[i * 4 + 3] = 255; }
    CHECK(packPng(root, &key, 1, 32, 32, replacement)); texturePackSetRoot(root);
    interpolationSetEnabled(1); texturedDraw(40); texturedDraw(40); CHECK(shot(100));
    texturedDraw(50); CHECK(shot(102));
    palette[2] = 31 << 10; LoadImage(&clut, (u32*)palette);
    CHECK(shot(103)); CHECK(picture[(50 * 320 + 50) * 3 + 1] > 240); /* owned old palette */
    uint16_t native[320 * 224]; gvkReadback((VRect){0, 0, 319, 223}, native, 320);
    CHECK(native[50 * 320 + 50] == 31);
    key = *textureCacheGet(req);
    for (int i = 0; i < 32 * 32; i++) { replacement[i * 4] = replacement[i * 4 + 1] = 0; replacement[i * 4 + 2] = 255; }
    CHECK(packPng(root, &key, 0, 32, 32, replacement)); texturePackReload();
    pcInterpolationScene(); texturedDraw(40); CHECK(shot(110)); texturedDraw(50); CHECK(shot(112)); CHECK(shot(113));
    CHECK(picture[(50 * 320 + 50) * 3 + 2] > 240);
    int before, after; double alpha;
    CHECK(interpolationPicture(&display, base + 113, &before, &after, &alpha) && alpha == 0.5);
    texturePackSetRoot("none"); interpolationSetEnabled(0); return 0;
}
static int preWriteText(const char* path, const char* text) {
    FILE* f = fopen(path, "wb");
    if (!f) return 0;
    size_t n = strlen(text);
    return fwrite(text, 1, n, f) == n && fclose(f) == 0;
}
static int preMoverOwner;
static void preDrawQuad(int moveX, int texClass, int tp, int clut, int u0, int v0) {
    DRAWENV env; SetDefDrawEnv(&env, 0, 0, 320, 224); PutDrawEnv(&env);
    pcInterpolationFrameBegin(8, 0, 0, 320, 224);
    RECT r = {0, 0, 320, 224}; ClearImage(&r, 0, 0, 0);
    /* Second tiny moving face ensures interpFramesMove() is true so replay renders into INTERP_FRAMES. */
    SetPolyF4(&quad); setRGB0(&quad, 200, 0, 0);
    quad.x0 = quad.x2 = (int16_t)moveX; quad.x1 = quad.x3 = (int16_t)(moveX + 8);
    quad.y0 = quad.y1 = 10; quad.y2 = quad.y3 = 18;
    pcInterpolationObject(&preMoverOwner, &quad); pcInterpolationModel(&quad); pcInterpolationPrim(&quad);
    DrawPrim(&quad); pcInterpolationObject(NULL, NULL);
    SetPolyFT4(&textured); SetShadeTex(&textured, 1);
    textured.x0 = textured.x2 = 40; textured.x1 = textured.x3 = 60;
    textured.y0 = textured.y1 = 40; textured.y2 = textured.y3 = 60;
    textured.u0 = textured.u2 = (uint8_t)u0; textured.u1 = textured.u3 = (uint8_t)(u0 + 15);
    textured.v0 = textured.v1 = (uint8_t)v0; textured.v2 = textured.v3 = (uint8_t)(v0 + 15);
    textured.tpage = (uint16_t)tp; textured.clut = (uint16_t)clut;
    pcTextureClass(&textured, texClass);
    pcInterpolationObject(&owner, &textured); pcInterpolationModel(&textured); pcInterpolationPrim(&textured);
    DrawPrim(&textured); pcInterpolationObject(NULL, NULL);
    pcInterpolationFrameEnd(); interpolationPacketsDone();
}
/* Pre-shader Pixelate/Blur live-vs-replay parity:
 *   1. <=256-colour 4x RGBA pack (packed into INTERP_SAMPLE_PALETTE in replay)
 *      must NOT be mistaken for an indexed sprite -> exact live == replay.
 *   2. Owned-palette 4x cel sprite pack (sample.indices != NULL) carries
 *      DRAW_MOD_SOURCE_INDEXED in both live and replay -> exact live == replay.
 *   3. Native 15-bit texture under Pixelate + Blur -> exact live == replay.
 *   4. Edge appearance at 2x with Pixelate or Blur skips CPU Scale2x in both
 *      live and replay (native diamond + 1x pack), while PS1 colour alone keeps Edge. */
static int preShaderReplay(void) {
    base += 1000; display.y = 0; flip = 0; texturePage = -1; textureClut = 0; textureWindow = (RECT){0};
    hiresSetUpscale(4); hiresSetColor(HIRES_COLOR_RAW); CHECK(gvkHiConfigure(4, HIRES_COLOR_RAW) == 4);
    interpolationSetEnabled(1);

    /* 1. 4x RGBA pack with 2 colours (12 white + 4 black texels per 1x cell). */
    uint16_t idx4[4 * 16], pal16[16] = {0, 31, 31 << 5, 31 << 10, 0x7fff};
    for (int i = 0; i < 64; ++i) idx4[i] = 0x1111;
    RECT imgRect = {704, 0, 4, 16}, clutRect = {960, 480, 16, 1};
    LoadImage(&imgRect, (u32*)idx4); LoadImage(&clutRect, (u32*)pal16);
    int tp4 = GetTPage(0, 0, 704, 0), clut4 = GetClut(960, 480);
    TextureRequest req4 = {tp4, clut4, 0, 0, 0, 16, 16, 0, 0};
    const DecodedTexture* orig4 = textureCacheGet(req4); CHECK(orig4);
    DecodedTexture key4 = *orig4;
    char rgbaRoot[1200]; snprintf(rgbaRoot, sizeof(rgbaRoot), "%s/pre-rgba", directory);
    CHECK(packDir(rgbaRoot));
    static uint8_t rgba64[64 * 64 * 4];
    for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x) {
        uint8_t v = (y & 3) == 0 ? 0 : 255;
        uint8_t* p = rgba64 + (y * 64 + x) * 4;
        p[0] = p[1] = p[2] = v; p[3] = 255;
    }
    CHECK(packPng(rgbaRoot, &key4, 0, 64, 64, rgba64));
    texturePackSetRoot(rgbaRoot);
    CHECK(textureSetAppearance(PC_TEX_3D, 5));

    static uint32_t live4[80 * 80], replay4[80 * 80];
    unsigned vb = 100;
    const int pixModes[3] = {PRE_PIXELATE_1X, PRE_PIXELATE_2X, PRE_PIXELATE_4X};
    const int blurModes[3] = {PRE_BLUR_NEAREST, PRE_BLUR_BILINEAR, PRE_BLUR_SOFT};
    for (int pi = 0; pi < 3; ++pi) for (int bi = 0; bi < 3; ++bi) {
        textureSetAllPrePixelate(PRE_PIXELATE_OFF); textureSetAllPreBlur(PRE_BLUR_NEAREST);
        textureSetAllPrePs1Color(PRE_PS1_COLOR_OFF);
        textureSetPrePixelate(PC_TEX_3D, pixModes[pi]);
        textureSetPreBlur(PC_TEX_3D, blurModes[bi]);
        pcInterpolationScene();
        preDrawQuad(140, PC_TEX_3D, tp4, clut4, 0, 0);
        preDrawQuad(140, PC_TEX_3D, tp4, clut4, 0, 0);
        CHECK(shot(vb));
        preDrawQuad(150, PC_TEX_3D, tp4, clut4, 0, 0);
        CHECK(shot(vb + 2));
        CHECK(gvkHiRead(0, live4, 40 * 4, 40 * 4, 80, 80));
        int before, after; double alpha;
        const InterpFrame* f = interpolationPicture(&display, base + vb + 3, &before, &after, &alpha);
        CHECK(f && alpha == 0.5 && f->drawCount >= 2);
        const HiVertex* v = &f->vertices[f->draws[1].first];
        CHECK((v->sample[3] & INTERP_SAMPLE_PALETTE) != 0u);
        CHECK((v->mode & DRAW_MOD_SOURCE_INDEXED) == 0u);
        uint64_t prevReplays = vk.interpolatedPictures;
        CHECK(shot(vb + 3));
        CHECK(vk.interpolatedPictures == prevReplays + 1);
        CHECK(gvkInterpolationRead(replay4, 40 * 4, 40 * 4, 80, 80));
        for (int i = 0; i < 80 * 80; ++i) {
            if ((live4[i] & 0xffffffu) != (replay4[i] & 0xffffffu)) {
                fprintf(stderr, "pre-rgba mismatch pi=%d bi=%d at %d,%d: live=%06x replay=%06x\n",
                        pi, bi, i % 80, i / 80, live4[i] & 0xffffffu, replay4[i] & 0xffffffu);
                CHECK(0);
            }
        }
        if (pixModes[pi] == PRE_PIXELATE_1X && blurModes[bi] == PRE_BLUR_NEAREST) {
            uint32_t center = live4[40 * 80 + 40] & 0xffffffu;
            if (center != 0xdddddd) { fprintf(stderr, "rgba center=%06x\n", center); CHECK(0); } /* linear-light sqrt(12/16)*255 = 221, not sprite 235 */
        }
        vb += 6;
    }

    /* 2. Owned-palette 4x cel sprite pack (12 white + 4 black indices per 1x cell). */
    for (int i = 0; i < 64; ++i) idx4[i] = 0x2211;
    RECT sprRect = {704, 16, 4, 16};
    LoadImage(&sprRect, (u32*)idx4);
    TextureRequest sreq = {tp4, clut4, 0, 0, 16, 16, 16, 0, 0};
    const DecodedTexture* sorig = textureCacheGet(sreq); CHECK(sorig);
    DecodedTexture skey = *sorig;
    char sprRoot[1200]; snprintf(sprRoot, sizeof(sprRoot), "%s/pre-spr", directory);
    CHECK(packDir(sprRoot));
    char partsPath[1400], palPath[1400];
    snprintf(partsPath, sizeof(partsPath), "%s/parts.tsv", sprRoot);
    snprintf(palPath, sizeof(palPath), "%s/palettes.tsv", sprRoot);
    char partsBuf[256]; snprintf(partsBuf, sizeof(partsBuf), "hero %016" PRIx64 " 16 16 4\n", skey.texelKey);
    CHECK(preWriteText(partsPath, partsBuf));
    char palBuf[2600]; int ppos = snprintf(palBuf, sizeof(palBuf), "hero ffffff 000000");
    for (int i = 3; i <= 255; ++i) ppos += snprintf(palBuf + ppos, sizeof(palBuf) - (size_t)ppos, " 102030");
    ppos += snprintf(palBuf + ppos, sizeof(palBuf) - (size_t)ppos, "\n");
    CHECK(preWriteText(palPath, palBuf));
    for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x) {
        uint8_t idx = (y & 3) == 0 ? 2 : 1;
        uint8_t* p = rgba64 + (y * 64 + x) * 4;
        p[0] = p[1] = p[2] = idx; p[3] = 255;
    }
    CHECK(packPng(sprRoot, &skey, 1, 64, 64, rgba64));
    settingsSet("sprite_packs", sprRoot);
    texturePackReload();
    CHECK(textureSetAppearance(PC_TEX_SPRITE, 9)); /* Cel 8x */
    for (int pi = 0; pi < 3; ++pi) for (int bi = 0; bi < 3; ++bi) {
        textureSetAllPrePixelate(PRE_PIXELATE_OFF); textureSetAllPreBlur(PRE_BLUR_NEAREST);
        textureSetAllPrePs1Color(PRE_PS1_COLOR_OFF);
        textureSetPrePixelate(PC_TEX_SPRITE, pixModes[pi]);
        textureSetPreBlur(PC_TEX_SPRITE, blurModes[bi]);
        pcInterpolationScene();
        preDrawQuad(140, PC_TEX_SPRITE, tp4, clut4, 0, 16);
        preDrawQuad(140, PC_TEX_SPRITE, tp4, clut4, 0, 16);
        CHECK(shot(vb));
        preDrawQuad(150, PC_TEX_SPRITE, tp4, clut4, 0, 16);
        CHECK(shot(vb + 2));
        CHECK(gvkHiRead(0, live4, 40 * 4, 40 * 4, 80, 80));
        int before, after; double alpha;
        const InterpFrame* f = interpolationPicture(&display, base + vb + 3, &before, &after, &alpha);
        CHECK(f && alpha == 0.5 && f->drawCount >= 2);
        const HiVertex* v = &f->vertices[f->draws[1].first];
        CHECK((v->mode & DRAW_MOD_SOURCE_INDEXED) != 0u);
        uint64_t prevReplays = vk.interpolatedPictures;
        CHECK(shot(vb + 3));
        CHECK(vk.interpolatedPictures == prevReplays + 1);
        CHECK(gvkInterpolationRead(replay4, 40 * 4, 40 * 4, 80, 80));
        for (int i = 0; i < 80 * 80; ++i) {
            if ((live4[i] & 0xffffffu) != (replay4[i] & 0xffffffu)) {
                fprintf(stderr, "pre-rgba mismatch pi=%d bi=%d at %d,%d: live=%06x replay=%06x\n",
                        pi, bi, i % 80, i / 80, live4[i] & 0xffffffu, replay4[i] & 0xffffffu);
                CHECK(0);
            }
        }
        if (pixModes[pi] == PRE_PIXELATE_1X && blurModes[bi] == PRE_BLUR_NEAREST) {
            uint32_t center = live4[40 * 80 + 40] & 0xffffffu;
            if (center != 0xebebeb) { fprintf(stderr, "spr center=%06x\n", center); CHECK(0); } /* sprite cluster blend = 235 */
        }
        vb += 6;
    }

    /* 3. Native 15-bit texture under Pixelate + Blur at 4x. */
    uint16_t nat15[16 * 16];
    for (int y = 0; y < 16; ++y) for (int x = 0; x < 16; ++x)
        nat15[y * 16 + x] = ((x + y) & 1) ? 31 : (31 << 5);
    RECT natRect = {640, 0, 16, 16};
    LoadImage(&natRect, (u32*)nat15);
    int tp15 = GetTPage(2, 0, 640, 0);
    texturePackSetRoot("none");
    CHECK(textureSetAppearance(PC_TEX_3D, 0));
    for (int pi = 0; pi < 3; ++pi) for (int bi = 0; bi < 3; ++bi) {
        textureSetAllPrePixelate(PRE_PIXELATE_OFF); textureSetAllPreBlur(PRE_BLUR_NEAREST);
        textureSetAllPrePs1Color(PRE_PS1_COLOR_OFF);
        textureSetPrePixelate(PC_TEX_3D, pixModes[pi]);
        textureSetPreBlur(PC_TEX_3D, blurModes[bi]);
        pcInterpolationScene();
        preDrawQuad(140, PC_TEX_3D, tp15, 0, 0, 0);
        preDrawQuad(140, PC_TEX_3D, tp15, 0, 0, 0);
        CHECK(shot(vb));
        preDrawQuad(150, PC_TEX_3D, tp15, 0, 0, 0);
        CHECK(shot(vb + 2));
        CHECK(gvkHiRead(0, live4, 40 * 4, 40 * 4, 80, 80));
        uint64_t prevReplays = vk.interpolatedPictures;
        CHECK(shot(vb + 3));
        CHECK(vk.interpolatedPictures == prevReplays + 1);
        CHECK(gvkInterpolationRead(replay4, 40 * 4, 40 * 4, 80, 80));
        for (int i = 0; i < 80 * 80; ++i) {
            if ((live4[i] & 0xffffffu) != (replay4[i] & 0xffffffu)) {
                fprintf(stderr, "pre-rgba mismatch pi=%d bi=%d at %d,%d: live=%06x replay=%06x\n",
                        pi, bi, i % 80, i / 80, live4[i] & 0xffffffu, replay4[i] & 0xffffffu);
                CHECK(0);
            }
        }
        vb += 6;
    }

    /* 4. Edge appearance at 2x with Pixelate or Blur: no CPU Scale2x in either path.
     *    PS1 colour alone keeps Edge intact. */
    hiresSetUpscale(2); hiresSetColor(HIRES_COLOR_DITHER_1X); CHECK(gvkHiConfigure(2, HIRES_COLOR_DITHER_1X) == 2);
    for (int y = 0; y < 16; ++y) for (int x = 0; x < 16; ++x)
        nat15[16 * y + x] = abs(2 * x - 15) + abs(2 * y - 15) <= 12 ? 31 : 31 << 5;
    LoadImage(&natRect, (u32*)nat15);
    textureSetFilter(PC_TEX_3D, TEXTURE_FILTER_EDGE);
    const int edgeCases[5][3] = {
        {PRE_PIXELATE_1X, PRE_BLUR_NEAREST, PRE_PS1_COLOR_OFF},
        {PRE_PIXELATE_2X, PRE_BLUR_NEAREST, PRE_PS1_COLOR_OFF},
        {PRE_PIXELATE_OFF, PRE_BLUR_BILINEAR, PRE_PS1_COLOR_OFF},
        {PRE_PIXELATE_OFF, PRE_BLUR_SOFT, PRE_PS1_COLOR_OFF},
        {PRE_PIXELATE_OFF, PRE_BLUR_NEAREST, PRE_PS1_COLOR_AUTHENTIC},
    };
    uint32_t live2[40 * 40], replay2[40 * 40], plain2[40 * 40];
    textureSetAllPrePixelate(PRE_PIXELATE_OFF); textureSetAllPreBlur(PRE_BLUR_NEAREST);
    textureSetAllPrePs1Color(PRE_PS1_COLOR_OFF);
    textureSetFilter(PC_TEX_3D, TEXTURE_FILTER_NEAREST);
    preDrawQuad(40, PC_TEX_3D, tp15, 0, 0, 0);
    CHECK(gvkHiRead(0, plain2, 40 * 2, 40 * 2, 40, 40));
    textureSetFilter(PC_TEX_3D, TEXTURE_FILTER_EDGE);
    for (int c = 0; c < 5; ++c) {
        textureSetPrePixelate(PC_TEX_3D, edgeCases[c][0]);
        textureSetPreBlur(PC_TEX_3D, edgeCases[c][1]);
        textureSetPrePs1Color(PC_TEX_3D, edgeCases[c][2]);
        pcInterpolationScene();
        preDrawQuad(140, PC_TEX_3D, tp15, 0, 0, 0);
        preDrawQuad(140, PC_TEX_3D, tp15, 0, 0, 0);
        CHECK(shot(vb));
        preDrawQuad(150, PC_TEX_3D, tp15, 0, 0, 0);
        CHECK(shot(vb + 2));
        CHECK(gvkHiRead(0, live2, 40 * 2, 40 * 2, 40, 40));
        uint64_t prevReplays = vk.interpolatedPictures;
        CHECK(shot(vb + 3));
        CHECK(vk.interpolatedPictures == prevReplays + 1);
        CHECK(gvkInterpolationRead(replay2, 40 * 2, 40 * 2, 40, 40));
        for (int i = 0; i < 40 * 40; ++i) CHECK((live2[i] & 0xffffffu) == (replay2[i] & 0xffffffu));
        if (c == 4) {
            /* PS1 colour alone retains Edge smoothing (differs from plain Nearest). */
            int edgeDiff = 0;
            for (int i = 0; i < 40 * 40; ++i) if ((live2[i] & 0xffffffu) != (plain2[i] & 0xffffffu)) ++edgeDiff;
            CHECK(edgeDiff > 0);
        }
        vb += 6;
    }
    /* Also verify 1x pack with Edge + Pixelate / Blur skips CPU Scale2x in both paths. */
    char pack1Root[1200]; snprintf(pack1Root, sizeof(pack1Root), "%s/pre-pack1", directory);
    CHECK(packDir(pack1Root));
    uint8_t pack1Rgba[16 * 16 * 4];
    for (int y = 0; y < 16; ++y) for (int x = 0; x < 16; ++x) {
        int in = abs(2 * x - 15) + abs(2 * y - 15) <= 12;
        uint8_t* p = pack1Rgba + (y * 16 + x) * 4;
        p[0] = in ? 255 : 0; p[1] = in ? 0 : 255; p[2] = 0; p[3] = 255;
    }
    TextureRequest p1req = {tp15, 0, 0, 0, 0, 16, 16, 0, 0};
    const DecodedTexture* p1orig = textureCacheGet(p1req); CHECK(p1orig);
    DecodedTexture p1key = *p1orig;
    CHECK(packPng(pack1Root, &p1key, 0, 16, 16, pack1Rgba));
    texturePackSetRoot(pack1Root);
    settingsSet("texture_style_3d", "pack+edge");
    textureAppearanceReload();
    CHECK(textureUsePack(PC_TEX_3D) && textureFilter(PC_TEX_3D) == TEXTURE_FILTER_EDGE);
    for (int c = 0; c < 2; ++c) {
        textureSetPrePixelate(PC_TEX_3D, c == 0 ? PRE_PIXELATE_1X : PRE_PIXELATE_OFF);
        textureSetPreBlur(PC_TEX_3D, c == 0 ? PRE_BLUR_NEAREST : PRE_BLUR_BILINEAR);
        textureSetPrePs1Color(PC_TEX_3D, PRE_PS1_COLOR_OFF);
        pcInterpolationScene();
        preDrawQuad(140, PC_TEX_3D, tp15, 0, 0, 0);
        preDrawQuad(140, PC_TEX_3D, tp15, 0, 0, 0);
        CHECK(shot(vb));
        preDrawQuad(150, PC_TEX_3D, tp15, 0, 0, 0);
        CHECK(shot(vb + 2));
        CHECK(gvkHiRead(0, live2, 40 * 2, 40 * 2, 40, 40));
        uint64_t prevReplays = vk.interpolatedPictures;
        CHECK(shot(vb + 3));
        CHECK(vk.interpolatedPictures == prevReplays + 1);
        CHECK(gvkInterpolationRead(replay2, 40 * 2, 40 * 2, 40, 40));
        for (int i = 0; i < 40 * 40; ++i) CHECK((live2[i] & 0xffffffu) == (replay2[i] & 0xffffffu));
        vb += 6;
    }

    textureSetAllPrePixelate(PRE_PIXELATE_OFF);
    textureSetAllPreBlur(PRE_BLUR_NEAREST);
    textureSetAllPrePs1Color(PRE_PS1_COLOR_OFF);
    textureSetPreEdgeSnap3d(0);
    texturePackSetRoot("none");
    settingsSet("sprite_packs", "none");
    settingsSet("texture_style_3d", "");
    settingsSet("texture_style_sprite", "");
    settingsSet("texture_style_text", "");
    textureAppearanceReload();
    texturePackReload();
    textureSetFilter(PC_TEX_3D, TEXTURE_FILTER_NEAREST);
    interpolationSetEnabled(0);
    return 0;
}
static int presets(void) {
    if (!shaderChainAvailable()) return 0;
    base += 1000; display.y = 0; flip = 0;
    hiresSetUpscale(1); CHECK(gvkHiConfigure(0, HIRES_COLOR_DITHER_1X) == 0);
    shaderChainEdit(0); CHECK(shaderChainSetPath(XG_ROOT "/port/src/gpu/test/slang/twopass.slangp"));
    interpolationSetEnabled(1);
    draw(40); draw(40); CHECK(shot(100)); draw(50); CHECK(shot(102)); CHECK(shot(103));
    int before, after; double alpha;
    CHECK(interpolationPicture(&display, base + 103, &before, &after, &alpha) && alpha == 0.5);
    CHECK(picture[(50 * 320 + 50) * 3] > 0 && picture[(50 * 320 + 35) * 3] == 0);
    shaderChainSetPath(""); CHECK(shaderChainPasses() == 0); interpolationSetEnabled(0); return 0;
}
static SPRT caption;
static int captionTpage=18;
static void captionDraw(int x, int clut) {
    DRAWENV env; SetDefDrawEnv(&env, 0, 0, 320, 224); env.tpage = captionTpage; PutDrawEnv(&env);
    pcInterpolationFrameBegin(8, 0, 0, 320, 224);
    RECT r = {0, 0, 320, 224}; ClearImage(&r, 0, 0, 0);
    SetPolyF4(&quad); setRGB0(&quad, 248, 0, 0);
    quad.x0 = quad.x2 = x; quad.x1 = quad.x3 = x + 20;
    quad.y0 = quad.y1 = 40; quad.y2 = quad.y3 = 60;
    pcInterpolationObject(&owner, &quad); pcInterpolationModel(&quad); pcInterpolationPrim(&quad);
    DrawPrim(&quad); pcInterpolationObject(NULL, NULL);
    SetSprt(&caption); SetShadeTex(&caption, 1);
    caption.x0 = 100; caption.y0 = 40; caption.u0 = caption.v0 = 0;
    caption.w = 8; caption.h = 13; caption.clut = clut;
    pcTextureClass(&caption, PC_TEX_TEXT); DrawPrim(&caption);
    pcInterpolationFrameEnd(); interpolationPacketsDone();
}
static int captions(void) {
    base += 1000; display.y = 0; flip = 0;
    hiresSetUpscale(4); CHECK(gvkHiConfigure(4, HIRES_COLOR_RAW) == 4);
    uint16_t image[6 * 13], palette[16]; uint8_t even[8 * 13], odd[8 * 13];
    glyphImage(image, 6, even, odd);
    for (int i = 0; i < 16; i++) palette[i] = 31;
    palette[14] = 31 << 5;
    pcGlyphDialog(image, 6, 8, 0); pcGlyphDialog(image, 6, 8, 1);
    RECT rect = {128, 256, 6, 13}, pal = {976, 480, 16, 1};
    LoadImage(&rect, image); LoadImage(&pal, palette);
    char root[1200]; snprintf(root, sizeof(root), "%s/glyph-pack", directory);
    uint8_t authored[24 * 39]; memset(authored, 2, sizeof(authored));
    CHECK(glyphPng(root, textureGlyphKey(even, 8, 13, 4), 8, 13, authored, 3));
    texturePackSetRoot(root); textureSetGlyphs(1); textureSetGlyphSmooth(0); interpolationSetEnabled(1);
    captionDraw(40, GetClut(976, 480)); captionDraw(40, GetClut(976, 480)); CHECK(shot(100));
    captionDraw(50, GetClut(976, 480)); CHECK(shot(102));
    palette[14] = 31 << 10; LoadImage(&pal, palette);
    CHECK(shot(103)); CHECK(red(45) && !red(44));
    CHECK(picture[(50 * 320 + 107) * 3 + 1] > 240); /* owned enhanced glyph/old palette */
    uint16_t native[320 * 224]; gvkReadback((VRect){0, 0, 319, 223}, native, 320);
    CHECK(native[50 * 320 + 107] == 31); /* native packed text remains red here */
    int before, after; double alpha;
    CHECK(interpolationPicture(&display, base + 103, &before, &after, &alpha) && alpha == 0.5);
    /* Missing authored glyphs must replay as exact nearest native blocks,
     * even with an old Linear/Edge text setting. Check the full 4x image. */
    texturePackSetRoot("");palette[14]=31<<5;LoadImage(&pal,palette);
    uint32_t blocks[8*13*16];
    for(int filter=TEXTURE_FILTER_LINEAR;filter<=TEXTURE_FILTER_EDGE;filter++) {
        textureSetFilter(PC_TEX_TEXT,filter);
        CHECK(textureFilter(PC_TEX_TEXT)==TEXTURE_FILTER_NEAREST);
        unsigned vb=106+(unsigned)(filter-TEXTURE_FILTER_LINEAR)*6;
        captionDraw(40,GetClut(976,480));captionDraw(40,GetClut(976,480));CHECK(shot(vb));
        captionDraw(50,GetClut(976,480));CHECK(shot(vb+2));CHECK(shot(vb+3));
        CHECK(interpolationPicture(&display,base+vb+3,&before,&after,&alpha) && alpha==0.5);
        CHECK(gvkInterpolationRead(blocks,400,160,32,52));
        CHECK(glyphNearestPixels(blocks,4,even,odd,palette));
    }
    textureSetFilter(PC_TEX_TEXT,TEXTURE_FILTER_NEAREST);
    /* A glyph in a full font atlas must retain its actual authored detail.
     * Composing the whole 256-square upload drops an 8x glyph to 4x. */
    textureGlyphReset();uint16_t* atlas=calloc(64*256,2);CHECK(atlas);
    glyphImage(atlas,64,even,odd);pcGlyphDialog(atlas,64,8,0);pcGlyphDialog(atlas,64,8,1);
    gp0SetMaskBits(0);
    captionTpage=GetTPage(0,0,640,256);
    RECT atlasRect={640,256,64,256};LoadImage(&atlasRect,atlas);free(atlas);
    uint8_t fine[64*104];for(int y=0;y<104;y++)for(int x=0;x<64;x++)fine[y*64+x]=((x+y)&1)?1:2;
    CHECK(glyphPng(root,textureGlyphKey(even,8,13,4),8,13,fine,8));texturePackSetRoot(root);
    TextureRequest glyphRequest={(uint16_t)captionTpage,(uint16_t)GetClut(976,480),0,0,0,8,13,0,0};
    DrawSync(0);
    TextureRequest fullAtlas=textureRequestSnap(glyphRequest);
    CHECK(fullAtlas.w==256 && fullAtlas.h==256);
    hiresSetUpscale(8);CHECK(gvkHiConfigure(8,HIRES_COLOR_RAW)==8);
    captionDraw(40,GetClut(976,480));captionDraw(40,GetClut(976,480));CHECK(shot(120));
    captionDraw(50,GetClut(976,480));CHECK(shot(122));
    uint32_t direct[64*104],replayed[64*104];CHECK(gvkHiRead(0,direct,800,320,64,104));
    CHECK(shot(123));CHECK(gvkInterpolationRead(replayed,800,320,64,104));
    int detail=1;for(int i=0;i<64*104;i++)if((direct[i]&0x1ffffff)!=(fine[i]==1?0xffu:0xff00u) || (replayed[i]&0x1ffffff)!=(direct[i]&0x1ffffff))detail=0;
    CHECK(detail);
    captionTpage=18;
    interpolationSetEnabled(0); textureSetGlyphs(0); texturePackSetRoot("none"); textureGlyphReset();
    return 0;
}
static POLY_F4 expandedParts[10];
static int expandedOwners[7];
static POLY_G4 backdrop;
static POLY_G4 ditherPanel;
static void expandedDraw(int delta, int height) {
    DRAWENV env; SetDefDrawEnv(&env, 0, display.y, 320, height); env.dtd = 1; PutDrawEnv(&env);
    pcInterpolationFrameBegin(8, 0, display.y, 320, height);
    RECT r = {0, display.y, 320, height}; ClearImage(&r, 0, 0, 0);
    SetPolyG4(&backdrop);
    backdrop.x0 = backdrop.x2 = 0; backdrop.x1 = backdrop.x3 = 320;
    backdrop.y0 = backdrop.y1 = 0; backdrop.y2 = backdrop.y3 = height;
    setRGB0(&backdrop, 0, 0, 64); setRGB1(&backdrop, 0, 0, 64);
    setRGB2(&backdrop, 0, 64, 0); setRGB3(&backdrop, 0, 64, 0);
    DrawPrim(&backdrop);
    SetPolyG4(&ditherPanel);
    ditherPanel.x0 = ditherPanel.x2 = 150; ditherPanel.x1 = ditherPanel.x3 = 170;
    ditherPanel.y0 = ditherPanel.y1 = 15; ditherPanel.y2 = ditherPanel.y3 = 200;
    setRGB0(&ditherPanel, 64, 64, 64); setRGB1(&ditherPanel, 64, 64, 64);
    setRGB2(&ditherPanel, 64, 64, 64); setRGB3(&ditherPanel, 64, 64, 64);
    DrawPrim(&ditherPanel);
    const int xs[] = {40, -30, 330, 70, 70, 100, 124, 300, 180, 220};
    const int ys[] = {40, 40, 40, -8, height + 2, 70, 70, 30, 40, 40};
    for (int i = 0; i < 10; i++) {
        POLY_F4* q = &expandedParts[i];
        int x = xs[i] + (i < 7 ? delta : 0);
        SetPolyF4(q); setRGB0(q, i < 7 || i == 9 ? 248 : 0, i == 8 ? 248 : 0, i == 7 || i == 9 ? 248 : 0);
        q->x0 = q->x2 = x; q->x1 = q->x3 = x + 20;
        q->y0 = q->y1 = ys[i]; q->y2 = q->y3 = ys[i] + (i == 3 || i == 4 ? 6 : 20);
        if (i < 5) pcInterpolationKeyType(&expandedOwners[i], q, 0, q, PC_INTERP_MODEL);
        else if (i < 7) pcInterpolationPlacement(&expandedOwners[5], &expandedParts, i, q, 100 + delta, 90, 100);
        else if (i == 7) pcWideAnchorRight(q);
        else pcWidePrim(q, 0, i == 8 ? PC_WIDE_ONLY : PC_WIDE_NATIVE_ONLY);
        DrawPrim(q);
    }
    pcInterpolationFrameEnd(); interpolationPacketsDone(); widePacketsDone();
}
/* Sample a native-coordinate location through the actual presentation layout,
 * retaining square geometry, TV borders and the chosen expanded framing. */
static int expandedColourFrom(const uint8_t* pixels, int x, int y, int channel) {
    PresentConstants pc; presentConstants(&display, pictureW, pictureH, &pc, NULL, 0);
    const WideView* view = wideCurrentView();
    if (view->wide) { x += view->m; y += view->top; }
    int px = pc.dest[0] + (int)((x + 0.5) * pc.dest[2] / pc.disp[2]);
    int py = pc.dest[1] + (int)((y + 0.5) * pc.dest[3] / pc.disp[3]);
    if (px < 0 || py < 0 || px >= pictureW || py >= pictureH) return -1;
    return pixels[((size_t)py * pictureW + px) * 3 + channel];
}
static int expandedColour(int x, int y, int channel) { return expandedColourFrom(picture, x, y, channel); }
static POLY_FT4 aliases[40];
static int aliasOwner;
static void aliasDraw(int delta) {
    DRAWENV env; SetDefDrawEnv(&env, 0, 0, 320, 224); PutDrawEnv(&env);
    pcInterpolationFrameBegin(8, 0, 0, 320, 224);
    RECT r = {0, 0, 320, 224}; ClearImage(&r, 0, 0, 0);
    for (int i = 0; i < 40; i++) {
        POLY_FT4* q = &aliases[i]; SetPolyFT4(q); SetShadeTex(q, 1);
        setXYWH(q, 10 + i % 8 * 25 + delta, 40 + i / 8 * 25, 20, 20);
        q->u0 = q->u2 = q->v0 = q->v1 = 0;
        q->u1 = q->u3 = q->v2 = q->v3 = 255;
        q->tpage = GetTPage(0, 0, 640, 0); q->clut = GetClut(i * 16, 480);
        pcInterpolationKeyType(&aliasOwner, aliases, i, q, PC_INTERP_MODEL);
        DrawPrim(q);
    }
    pcInterpolationFrameEnd(); interpolationPacketsDone();
}
static int textureAliases(void) {
    base += 1000; display = (GpuDisplay){0, 0, 320, 224, 0, 1};
    wideReset(); presentSetAspectText("1:1"); presentSetExpandedVertical(0);
    hiresSetUpscale(1); CHECK(gvkHiConfigure(0, HIRES_COLOR_DITHER_1X) == 0);
    static uint16_t indices[64 * 256], palettes[40 * 16];
    for (int i = 0; i < 64 * 256; i++) indices[i] = 0x1111;
    for (int i = 0; i < 40 * 16; i++) palettes[i] = 31;
    RECT page = {640, 0, 64, 256}, cluts = {0, 480, 640, 1};
    LoadImage(&page, (u32*)indices); LoadImage(&cluts, (u32*)palettes);
    interpolationSetEnabled(1); aliasDraw(0); aliasDraw(0); CHECK(shot(100));
    aliasDraw(4); CHECK(shot(102));
    int before, after; double alpha;
    const InterpFrame* f = interpolationPicture(&display, base + 102, &before, &after, &alpha);
    CHECK(f && f->pixelCount == 1 + 256 * 256 / 4); /* one owned colour + packed indices */
    CHECK(interpolationFrame(after)->pixelCount == f->pixelCount);
    for (int i = 39 * 16; i < 40 * 16; i++) palettes[i] = 31 << 10;
    LoadImage(&cluts, (u32*)palettes); /* old shared storage remains immutable */
    CHECK(shot(103)); CHECK(red(13) && !red(11));
    CHECK(picture[(145 * 320 + 190) * 3] > 240);
    aliasDraw(8); CHECK(shot(104)); aliasDraw(12); CHECK(shot(106));
    f = interpolationPicture(&display, base + 106, &before, &after, &alpha);
    CHECK(f && f->pixelCount == 2 * (1 + 256 * 256 / 4)); /* changed palette gets separate pixels */
    CHECK(shot(107));
    CHECK(picture[(145 * 320 + 198) * 3 + 2] > 240 && picture[(145 * 320 + 198) * 3] == 0);
    interpolationSetEnabled(0); return 0;
}
/* 110 distinct 256x256 samples exceed the persistent 32-MiB encoding
 * budget while fitting one owned frame. Eviction must never change an
 * earlier replay, and a later live CLUT edit must still appear. */
static POLY_FT4 pressureQuads[110];
static int pressureOwner;
static void pressureDraw(int delta) {
    DRAWENV env; SetDefDrawEnv(&env, 0, 0, 320, 224); env.dtd = 0; PutDrawEnv(&env);
    pcInterpolationFrameBegin(8, 0, 0, 320, 224);
    RECT r = {0, 0, 320, 224}; ClearImage(&r, 0, 0, 0);
    for (int i = 0; i < 110; i++) {
        POLY_FT4* q = &pressureQuads[i]; SetPolyFT4(q); SetShadeTex(q, 1);
        setXYWH(q, 10 + i % 11 * 25 + delta, 10 + i / 11 * 20, 20, 18);
        q->u0 = q->u2 = q->v0 = q->v1 = 0;
        q->u1 = q->u3 = q->v2 = q->v3 = 255;
        q->tpage = GetTPage(0, 0, 640, 0); q->clut = GetClut(i % 64 * 16, 480 + i / 64);
        pcInterpolationKeyType(&pressureOwner, pressureQuads, i, q, PC_INTERP_MODEL);
        DrawPrim(q);
    }
    pcInterpolationFrameEnd(); interpolationPacketsDone();
}
static int encodingPressure(void) {
    base += 1000; display = (GpuDisplay){0, 0, 320, 224, 0, 1};
    wideReset(); presentSetAspectText("1:1"); presentSetExpandedVertical(0);
    hiresSetUpscale(1); CHECK(gvkHiConfigure(0, HIRES_COLOR_DITHER_1X) == 0);
    static uint16_t indices[64 * 256], palettes[2048];
    for (int i = 0; i < 64 * 256; i++) indices[i] = 0x1111;
    for (int i = 0; i < 110; i++) for (int j = 0; j < 16; j++) palettes[i * 16 + j] = i ? i + 32 : 31;
    RECT page = {640, 0, 64, 256}, cluts = {0, 480, 1024, 2};
    LoadImage(&page, indices); LoadImage(&cluts, palettes);
    interpolationSetEnabled(1); pressureDraw(0); pressureDraw(0); CHECK(shot(100));
    pressureDraw(2); CHECK(shot(102));
    int before, after; double alpha;
    const InterpFrame* f = interpolationPicture(&display, base + 102, &before, &after, &alpha);
    CHECK(f && f->pixelCount == 110 * (1 + 256 * 256 / 4));
    CHECK(picture[(15 * 320 + 15) * 3] > 240);
    for (int j = 0; j < 16; j++) palettes[j] = 31 << 10;
    LoadImage(&cluts, palettes);
    CHECK(shot(103)); CHECK(picture[(15 * 320 + 15) * 3] > 240);
    pressureDraw(4); CHECK(shot(104)); pressureDraw(6); CHECK(shot(106));
    CHECK(shot(107));
    CHECK(picture[(15 * 320 + 18) * 3 + 2] > 240 && picture[(15 * 320 + 18) * 3] == 0);
    interpolationSetEnabled(0); return 0;
}
static POLY_G4 partialQuad;
static int partialOwner;
static void partialDraw(int delta, int half) {
    DRAWENV env; SetDefDrawEnv(&env, 0, 0, 320, 224); env.dtd = 0; PutDrawEnv(&env);
    pcInterpolationFrameBegin(8, 0, 0, 320, 224);
    RECT r = {0, 0, 320, 224}; ClearImage(&r, 0, 0, 0);
    SetPolyG4(&partialQuad); setXYWH(&partialQuad, 40 + delta, 40, 20, 20);
    setRGB0(&partialQuad, 248, 0, 0); setRGB1(&partialQuad, 248, 0, 0);
    setRGB2(&partialQuad, 248, 0, 0); setRGB3(&partialQuad, 248, 0, 0);
    if (half) { partialQuad.x3 = -1000; partialQuad.y3 = -500; }
    else { partialQuad.x0 = -1000; partialQuad.y0 = -500; }
    pcInterpolationKeyType(&partialOwner, &partialQuad, 0, &partialQuad, PC_INTERP_MODEL);
    DrawPrim(&partialQuad); pcInterpolationFrameEnd(); interpolationPacketsDone();
}
static int partialQuads(void) {
    static uint16_t native[320 * 224], again[320 * 224];
    for (int n = 1; n <= 2; n++) for (int half = 0; half < 2; half++) {
        base += 100; interpolationSetEnabled(1); hiresSetUpscale(n);
        CHECK(gvkHiConfigure(n == 1 ? 0 : n, HIRES_COLOR_DITHER_1X) == (n == 1 ? 0 : n));
        partialDraw(0, half); partialDraw(0, half); CHECK(shot(100));
        partialDraw(4, half); CHECK(shot(102));
        int before, after; double alpha;
        const InterpFrame* f = interpolationPicture(&display, base + 103, &before, &after, &alpha);
        CHECK(f && f->vertexCount == 3 && alpha == 0.5);
        gvkReadback((VRect){0, 0, 319, 223}, native, 320);
        CHECK(shot(103));
        int inside = half ? 45 : 57, outside = half ? 40 : 48;
        CHECK(red(inside) && !red(outside));
        gvkReadback((VRect){0, 0, 319, 223}, again, 320);
        CHECK(!memcmp(native, again, sizeof(native)));
        interpolationSetEnabled(0);
    }
    return 0;
}
static int resizeWindow(SDL_Window* window, int width, int height) {
    CHECK(SDL_SetWindowSize(window, width, height));
    /* X11 acknowledges even hidden-window resizes asynchronously. Drain
     * that acknowledgement before checking pixels from the new swapchain. */
    for (int attempt = 0; attempt < 100; attempt++) {
        int w, h;
        SDL_PumpEvents();
        CHECK(SDL_GetWindowSizeInPixels(window, &w, &h));
        if (w == width && h == height) { pictureW = w; pictureH = h; return 0; }
        SDL_Delay(10);
    }
    CHECK(0 && "window resize timed out");
    return 0;
}
/* The compass is projected, but deliberately remains a discrete HUD layer.
 * Its snapshot must retain the live enhanced draw's fractional positions
 * even though it has no object identity for motion interpolation. */
static POLY_F4 projectedHud;
static void projectedHudDraw(int x) {
    DRAWENV env; SetDefDrawEnv(&env, 0, 0, 320, 224); PutDrawEnv(&env);
    pcInterpolationFrameBegin(8, 0, 0, 320, 224);
    RECT r = {0, 0, 320, 224}; ClearImage(&r, 0, 0, 0);
    SetPolyF4(&quad); setRGB0(&quad, 248, 0, 0);
    quad.x0 = quad.x2 = x; quad.x1 = quad.x3 = x + 20;
    quad.y0 = quad.y1 = 40; quad.y2 = quad.y3 = 60;
    pcInterpolationObject(&owner, &quad); pcInterpolationModel(&quad); pcInterpolationPrim(&quad);
    DrawPrim(&quad); pcInterpolationObject(NULL, NULL);
    SetPolyF4(&projectedHud); setRGB0(&projectedHud, 200, 248, 200);
    projectedHud.x0 = projectedHud.x2 = 100; projectedHud.x1 = projectedHud.x3 = 120;
    projectedHud.y0 = projectedHud.y1 = 80; projectedHud.y2 = projectedHud.y3 = 100;
    s16* xy[] = {&projectedHud.x0, &projectedHud.x1, &projectedHud.x2, &projectedHud.x3};
    for (int i = 0; i < 4; i++) {
        GtePrecise p = {.valid = 1, .x = xy[i][0] + 0.375, .y = xy[i][1] + 0.375, .z = 4096 + i * 512};
        memcpy(&p.word, xy[i], sizeof(p.word)); gtePrecisionRecord(xy[i], &p);
    }
    pcTextureClass(&projectedHud, PC_TEX_HUD);
    DrawPrim(&projectedHud);
    pcInterpolationFrameEnd(); interpolationPacketsDone();
}
static int projectedHudReplay(SDL_Window* window) {
    base += 1000;
    int savedPrecision = hiresPrecision();
    CHECK(!resizeWindow(window, 1280, 896));
    CHECK(presentSetAspectText("1:1")); presentSetExpandedVertical(0);
    wideReset(); pcWideSetMode(PC_WIDE_FIELD);
    display = (GpuDisplay){0, 0, 320, 224, 0, 1, 0, 0, 0, 0, 0};
    hiresSetUpscale(4); hiresSetPrecision(1); hiresSetColor(HIRES_COLOR_DITHER_1X);
    CHECK(gvkHiConfigure(4, HIRES_COLOR_DITHER_1X) == 4);
    interpolationSetEnabled(0); projectedHudDraw(40); CHECK(shot(90));
    size_t bytes = (size_t)pictureW * pictureH * 3;
    uint8_t* endpoint = malloc(bytes); CHECK(endpoint); memcpy(endpoint, picture, bytes);
    interpolationSetEnabled(1); projectedHudDraw(40); projectedHudDraw(40); CHECK(shot(100));
    projectedHudDraw(50);
    int before, after; double alpha;
    const InterpFrame* f = interpolationPicture(&display, base + 102, &before, &after, &alpha);
    CHECK(f && f->drawCount == 2 && !f->draws[1].object && f->draws[1].count == 6);
    const int corners[] = {0, 1, 2, 1, 2, 3};
    for (int i = 0; i < 6; i++) {
        const HiVertex* v = &f->vertices[f->draws[1].first + i];
        int corner = corners[i];
        CHECK(v->x == (corner & 1 ? 120 : 100) + 0.375f);
        CHECK(v->y == (corner & 2 ? 100 : 80) + 0.375f);
        CHECK(v->w == (4096 + corner * 512) / 4096.0f);
    }
    /* Force native canvas growth while both immutable endpoints are live.
     * Its pressure path must preserve the cold snapshots, their anchors
     * and the following intermediate samples. */
    const char* pressure = getenv("XG_TEST_HI_WIDE_GROW_FAIL");
    char* savedPressure = pressure ? SDL_strdup(pressure) : NULL;
    testSetEnv("XG_TEST_HI_WIDE_GROW_FAIL","1");
    gvkWideTouch(2047);
    testSetEnv("XG_TEST_HI_WIDE_GROW_FAIL",savedPressure);
    SDL_free(savedPressure);
    CHECK(shot(102));
    CHECK(!memcmp(endpoint,picture,bytes));
    for (unsigned vb = 102; vb <= 104; vb++) {
        CHECK(shot(vb));
        for (int y = 76 * 4; y < 104 * 4; y++)
            CHECK(!memcmp(picture + (y * pictureW + 96 * 4) * 3,
                          endpoint + (y * pictureW + 96 * 4) * 3, 28 * 4 * 3));
    }
    free(endpoint); interpolationSetEnabled(0); hiresSetPrecision(savedPrecision);
    return 0;
}
static int expandedModes(SDL_Window* window) {
    CHECK(!resizeWindow(window, 960, 720));
    static const char* aspects[] = {"4:3tv", "16:9", "21:9", "32:9"};
    static uint16_t native[VRAM_W * VRAM_H], again[VRAM_W * VRAM_H];
    static uint16_t wideBefore[WIDE_FRAME_W * 256], wideAfter[WIDE_FRAME_W * 256];
    uint8_t* endpoint = malloc((size_t)pictureW * pictureH * 3); CHECK(endpoint);
    for (int aspect = 0; aspect < 4; aspect++) for (int vertical = 0; vertical < 2; vertical++)
        for (int n = 1; n <= 4; n *= 2) for (int lines = 0; lines < 2; lines++) {
            base += 100; int height = lines ? 224 : 216;
            wideReset(); pcWideSetMode(PC_WIDE_FIELD);
            CHECK(presentSetAspectText(aspects[aspect])); presentSetExpandedVertical(vertical);
            display = (GpuDisplay){0, 0, 320, height, 0, 1, 0, 10, 8, 1, 240};
            wideVBlank(&display); hiresSetUpscale(n);
            int color = lines ? HIRES_COLOR_DITHER_HI : HIRES_COLOR_DITHER_1X;
            hiresSetColor(color);
            CHECK(gvkHiConfigure(n == 1 ? 0 : n, color) == (n == 1 ? 0 : n));
            interpolationSetEnabled(1);
            expandedDraw(0, height); expandedDraw(0, height); expandedDraw(0, height);
            wideVBlank(&display); CHECK(shot(100));
            memcpy(endpoint, picture, (size_t)pictureW * pictureH * 3);
            display.y = lines ? 256 : 216; expandedDraw(10, height);
            wideVBlank(&display); CHECK(shot(102));
            CHECK(!memcmp(endpoint, picture, (size_t)pictureW * pictureH * 3));
            gvkReadback((VRect){0, 0, VRAM_W - 1, VRAM_H - 1}, native, VRAM_W);
            WideView view = *wideCurrentView();
            if (view.wide) gvkReadWide(wideBefore, view.x, view.y, view.w, view.h);
            uint32_t hiBefore = 0, hiAfter = 0;
            int hx = (view.wide ? view.x + view.m + 67 : 67) * n + n / 2;
            int hy = (view.wide ? view.y + view.top + 50 : display.y + 50) * n + n / 2;
            if (n > 1) CHECK(gvkHiRead(view.wide, &hiBefore, hx, hy, 1, 1));
            CHECK(shot(103));
            int before, after; double alpha;
            const InterpFrame* f = interpolationPicture(&display, base + 103, &before, &after, &alpha);
            CHECK(f && alpha == 0.5 && f->viewW == 320 + 2 * view.m);
            CHECK(expandedColour(47, 50, 0) > 240 && expandedColour(42, 50, 0) == 0 && expandedColour(67, 50, 0) == 0);
            CHECK(expandedColour(108, 80, 0) > 240 && expandedColour(102, 80, 0) == 0);
            CHECK(expandedColour(132, 80, 0) > 240);
            for (int y = 100; y < 104; y++) for (int c = 0; c < 3; c++)
                CHECK(expandedColour(160, y, c) == expandedColourFrom(endpoint, 160, y, c));
            CHECK(expandedColour(302 + view.m, 35, 2) > 240); /* right-anchored HUD */
            if (aspect || vertical) {
                CHECK(expandedColour(190, 50, 1) > 240); /* wide-only centre piece */
                CHECK(expandedColour(225, 50, 0) == 0); /* native-only piece absent */
                CHECK((native[(display.y + 50) * VRAM_W + 190] >> 5 & 31) < 31);
                CHECK(f->wide && f->originX == view.m && f->originY == view.top);
            }
            if (aspect) {
                CHECK(expandedColour(-23, 50, 0) > 240 && expandedColour(337, 50, 0) > 240);
                CHECK(expandedColour(-view.m + 8, 100, 1) > 0 && expandedColour(320 + view.m - 8, 100, 2) > 0);
            }
            if (vertical) {
                CHECK(f->viewH == 240);
                CHECK(expandedColour(77, -5, 0) > 240 && expandedColour(77, height + 5, 0) > 240);
                CHECK(expandedColour(50, -9, 2) > 20); /* fade extends above the native frame */
            }
            gvkReadback((VRect){0, 0, VRAM_W - 1, VRAM_H - 1}, again, VRAM_W);
            CHECK(!memcmp(native, again, sizeof(native)));
            if (n > 1) CHECK(gvkHiRead(view.wide, &hiAfter, hx, hy, 1, 1) && hiBefore == hiAfter);
            if (view.wide) {
                gvkReadWide(wideAfter, view.x, view.y, view.w, view.h);
                CHECK(!memcmp(wideBefore, wideAfter, (size_t)view.w * view.h * 2));
            }
            if (aspect == 1 && vertical && n == 2 && lines) {
                CHECK(!resizeWindow(window, 640, 480));
                CHECK(shot(103)); CHECK(expandedColour(47, 50, 0) > 240 && expandedColour(42, 50, 0) == 0);
            }
            CHECK(shot(104)); CHECK(expandedColour(52, 50, 0) > 240 && expandedColour(47, 50, 0) == 0);
            CHECK(!resizeWindow(window, 960, 720));
            if (lines) CHECK(presentSetAspectText(aspect ? "4:3tv" : "16:9"));
            else presentSetExpandedVertical(!vertical);
            CHECK(!interpolationPicture(&display, base + 105, &before, &after, &alpha));
            interpolationSetEnabled(0);
        }
    free(endpoint); return 0;
}
/* Allocation failure after each partial resource group must be recoverable.
 * Native and enhanced pixels remain intact, and retrying is bounded. */
static int allocationPressure(SDL_Window* window) {
    static uint16_t before[VRAM_W*VRAM_H], after[VRAM_W*VRAM_H];
    uint32_t hiBefore, hiAfter;
    hiresSetUpscale(2); CHECK(gvkHiConfigure(2, HIRES_COLOR_DITHER_1X)==2);
    gpuReadVram(before); CHECK(gvkHiRead(0,&hiBefore,8,8,1,1));
    for (int stage=1;stage<=3;stage++) {
        char value[8]; snprintf(value,sizeof(value),"%d",stage);
        testSetEnv("XG_TEST_INTERPOLATION_ALLOC_FAIL",value);
        interpolationReset();
        InterpFrame f={0}; f.viewW=301+stage; f.viewH=223; f.valid=1;
        gvkInterpolationCapture(0,&f);
        for(int i=0;i<60;i++) CHECK(!gvkInterpolationReady());
        CHECK(gvkInterpolationReady());
        testSetEnv("XG_TEST_INTERPOLATION_ALLOC_FAIL","0");
        gvkInterpolationCapture(0,&f);
        gpuReadVram(after); CHECK(!memcmp(before,after,sizeof(before)));
        CHECK(gvkHiRead(0,&hiAfter,8,8,1,1)&&hiBefore==hiAfter);
    }
    /* No room for any of the workspace while the copy of the wide target is
     * on the device (XG_TEST_INTERPOLATION_SPILL): that copy moves to system
     * memory, once, and the capture is made at once; no pixel changes. */
    gvkWideTouch(2047);
    CHECK(gvkHiWideWidth() > 0 && !gvkHiWideSystem());
    uint32_t wideBefore, wideAfter;
    CHECK(gvkHiRead(1,&wideBefore,8,8,1,1));
    testSetEnv("XG_TEST_INTERPOLATION_SPILL","1");
    interpolationReset();
    InterpFrame spilled={0}; spilled.viewW=309; spilled.viewH=223; spilled.valid=1;
    gvkInterpolationCapture(0,&spilled);
    testSetEnv("XG_TEST_INTERPOLATION_SPILL","0");
    CHECK(gvkHiWideSystem());
    CHECK(gvkInterpolationReady());
    gpuReadVram(after); CHECK(!memcmp(before,after,sizeof(before)));
    CHECK(gvkHiRead(0,&hiAfter,8,8,1,1)&&hiBefore==hiAfter);
    CHECK(gvkHiRead(1,&wideAfter,8,8,1,1)&&wideBefore==wideAfter);
    /* The copies made again on the device, for what follows. */
    hiresSetUpscale(4); CHECK(gvkHiConfigure(4, HIRES_COLOR_DITHER_1X)==4);
    hiresSetUpscale(2); CHECK(gvkHiConfigure(2, HIRES_COLOR_DITHER_1X)==2);
    CHECK(!gvkHiWideSystem());
    interpolationReset(); display.y=0; flip=0;
    wideReset(); presentSetAspectText("1:1"); presentSetExpandedVertical(0);
    CHECK(!resizeWindow(window,320,224));
    interpolationSetEnabled(1); draw(40); interpolationSetEnabled(0);
    return run();
}

/* A captured move larger than the replay scratch image (a wave reaching
 * below every copy) grows only that image, whose contents never outlive one
 * replay: the captured endpoints and the current pair survive. */
static int scratchGrowth(void) {
    base += 1000;
    hiresSetUpscale(2); CHECK(gvkHiConfigure(0, HIRES_COLOR_DITHER_1X) == 0);
    CHECK(gvkHiConfigure(2, HIRES_COLOR_DITHER_1X) == 2);
    interpolationSetEnabled(1);
    DRAWENV env; SetDefDrawEnv(&env, 0, display.y, 320, 224); PutDrawEnv(&env);
    draw(40); draw(40); CHECK(shot(100)); draw(50); CHECK(shot(102));
    int before, after; double alpha;
    const InterpFrame* pair = interpolationPicture(&display, base + 102, &before, &after, &alpha);
    CHECK(pair);
    /* The latest endpoint again, as captured, plus a whole-VRAM move: at 2x
     * far beyond the 640x512 scratch these frames needed so far. */
    InterpOp move = {.kind = INTERP_OP_COPY, .w = VRAM_W, .h = VRAM_H};
    InterpFrame f = *pair; f.ops = &move; f.opCount = 1;
    gvkInterpolationCapture(after, &f);
    CHECK(shot(103)); CHECK(red(45) && !red(44) && !red(65));
    CHECK(interpolationPicture(&display, base + 103, &before, &after, &alpha) && alpha == .5);
    interpolationSetEnabled(0);
    return 0;
}

static void rasterPanel(POLY_G4* panel, int x) {
    SetPolyG4(panel);
    setXYWH(panel, x, 80, 24, 20);
    setRGB0(panel, 16, 0, 0); setRGB1(panel, 240, 0, 0);
    setRGB2(panel, 16, 0, 0); setRGB3(panel, 240, 0, 0);
    s16* xy[] = {&panel->x0, &panel->x1, &panel->x2, &panel->x3};
    for (int i = 0; i < 4; i++) {
        GtePrecise p = {.valid = 1, .x = xy[i][0], .y = xy[i][1], .z = 4096};
        memcpy(&p.word, xy[i], sizeof(p.word));
        gtePrecisionRecord(xy[i], &p);
    }
}

static void sceneRasterFrame(int x, int y) {
    static POLY_G4 scene, hud;
    DRAWENV env; SetDefDrawEnv(&env, 0, y, 320, 224); PutDrawEnv(&env);
    display.y = y;
    pcInterpolationFrameBegin(8, 0, y, 320, 224);
    RECT r = {0, y, 320, 224}; ClearImage(&r, 0, 0, 0);
    rasterPanel(&scene, 100);
    rasterPanel(&hud, 150); /* projected, but linked after the scene's UI tag */
    SetPolyF4(&quad); setRGB0(&quad, 248, 0, 0);
    setXYWH(&quad, x, 40, 20, 20);
    pcInterpolationObject(&owner, &quad); pcInterpolationModel(&quad); pcInterpolationPrim(&quad);
    pcInterpolationObject(NULL, NULL);
    OTag tags[3]; ClearOTagR(tags, 3);
    AddPrim(&tags[2], &scene); AddPrim(&tags[2], &quad);
    AddPrim(&tags[1], &hud);
    pcDrawSceneOTag(&tags[2], &tags[1]);
    pcInterpolationFrameEnd();
}

static int sceneRasterReplay(SDL_Window* window) {
    base += 1000;
    CHECK(!resizeWindow(window, 1280, 896));
    CHECK(presentSetAspectText("1:1")); presentSetExpandedVertical(0);
    wideReset(); pcWideSetMode(PC_WIDE_FIELD);
    display = (GpuDisplay){.w = 320, .h = 224, .enabled = 1};
    hiresSetUpscale(4); hiresSetPrecision(1); hiresSetColor(HIRES_COLOR_RAW);
    CHECK(gvkHiConfigure(4, HIRES_COLOR_RAW) == 4);
    interpolationSetEnabled(1);
    hiresSetSceneScale(3);
    int reduced = gvkOrderedWrites();
    CHECK(hiresSceneScaleNow() == (reduced ? 3 : 4));
    sceneRasterFrame(40, 0); sceneRasterFrame(40, 0);
    CHECK(shot(100));
    sceneRasterFrame(50, 256);
    CHECK(shot(102));
    size_t redScene = ((90 * 4) * (size_t)pictureW + 108 * 4) * 3;
    size_t redHud = ((90 * 4) * (size_t)pictureW + 158 * 4) * 3;
    uint8_t endpoint[12], hud[12];
    memcpy(endpoint, &picture[redScene], sizeof(endpoint));
    memcpy(hud, &picture[redHud], sizeof(hud));
    CHECK(hud[0] < hud[3] && hud[3] < hud[6] && hud[6] < hud[9]);
    CHECK((endpoint[0] == endpoint[3]) == reduced);
    CHECK(endpoint[3] < endpoint[6] && endpoint[6] < endpoint[9]);
    int before, after; double alpha;
    const InterpFrame* f = interpolationPicture(&display, base + 103, &before, &after, &alpha);
    CHECK(f && alpha == 0.5 && f->drawCount == 3);
    CHECK(!!(f->vertices[f->draws[1].first].mode & DRAW_SCENE_RASTER) == reduced);
    CHECK(!(f->vertices[f->draws[2].first].mode & DRAW_SCENE_RASTER));
    static uint16_t native[320 * 224], afterReplay[320 * 224];
    VRect rect = {0, display.y, 319, display.y + 223};
    gvkReadback(rect, native, 320);
    CHECK(shot(103));
    CHECK(picture[((50 * 4) * (size_t)pictureW + 46 * 4) * 3] > 240);
    CHECK(picture[((50 * 4) * (size_t)pictureW + 44 * 4) * 3] == 0);
    CHECK(!memcmp(endpoint, &picture[redScene], sizeof(endpoint)));
    CHECK(!memcmp(hud, &picture[redHud], sizeof(hud)));
    gvkReadback(rect, afterReplay, 320);
    CHECK(!memcmp(native, afterReplay, sizeof(native)));
    CHECK(shot(104) && !memcmp(endpoint, &picture[redScene], sizeof(endpoint)));
    hiresSetSceneScale(0);
    if (reduced) CHECK(!interpolationPicture(&display, base + 105, &before, &after, &alpha));
    interpolationSetEnabled(0);
    return 0;
}

static void msaaTriangle(POLY_F3* face, int x) {
    SetPolyF3(face);
    face->x0 = face->x2 = x; face->x1 = x + 20;
    face->y0 = face->y1 = 52; face->y2 = 72;
    setRGB0(face, 240, 0, 0);
    s16* xy[] = {&face->x0, &face->x1, &face->x2};
    for (int i = 0; i < 3; ++i) {
        GtePrecise p = {.valid = 1, .x = xy[i][0], .y = xy[i][1], .z = 4096};
        memcpy(&p.word, xy[i], sizeof(p.word));
        gtePrecisionRecord(xy[i], &p);
    }
}

static void sceneMsaaFrame(int x, int y) {
    static POLY_F3 model, hud;
    DRAWENV env; SetDefDrawEnv(&env, 0, y, 320, 224); PutDrawEnv(&env);
    display.y = y;
    pcInterpolationFrameBegin(8, 0, y, 320, 224);
    RECT r = {0, y, 320, 224}; ClearImage(&r, 0, 0, 0);
    msaaTriangle(&model, x);
    msaaTriangle(&hud, 150);
    pcInterpolationObject(&owner, &model); pcInterpolationModel(&model); pcInterpolationPrim(&model);
    pcInterpolationObject(&hud, &hud); pcInterpolationModel(&hud); pcInterpolationPrim(&hud);
    pcInterpolationObject(NULL, NULL);
    OTag tags[3]; ClearOTagR(tags, 3);
    AddPrim(&tags[2], &model); AddPrim(&tags[1], &hud);
    pcDrawSceneOTag(&tags[2], &tags[1]);
    pcInterpolationFrameEnd();
}

/* Compare the same shape after shifting it by an integer native pixel
 * distance. A diagonal crosses the hardware samples on both raster grids. */
#define AA_PATCH (24 * 4)
static int msaaPatch(int x, uint8_t out[AA_PATCH * AA_PATCH]) {
    int partial = 0;
    for (int row = 0; row < AA_PATCH; ++row) for (int col = 0; col < AA_PATCH; ++col) {
        size_t at = ((50 * 4 + row) * (size_t)pictureW + (x - 2) * 4 + col) * 3;
        uint8_t red = picture[at];
        out[row * AA_PATCH + col] = red;
        partial += red > 0 && red < 240;
    }
    return partial;
}

static int sceneMsaaReplay(void) {
    int seam = hiresSeamGuard();
    hiresSetSeamGuard(0);
    interpolationSetEnabled(1);
    for (int samples = 2; samples <= 4; samples *= 2) {
        for (int raster = 3; raster <= 4; ++raster) {
            base += 1000;
            hiresSetSceneScale(raster);
            hiresSetSceneMsaaExact(1); /* the samples, on a device that would smooth edges instead */
            hiresSetSceneMsaa(samples);
            int available = hiresSceneMsaaSupported(samples);
            CHECK(hiresSceneMsaaNow() == (available ? samples : 0));
            sceneMsaaFrame(60, 0); sceneMsaaFrame(60, 0);
            CHECK(shot(100));
            sceneMsaaFrame(68, 256);
            CHECK(shot(102));
            uint8_t endpoint[AA_PATCH * AA_PATCH], hud[AA_PATCH * AA_PATCH], patch[AA_PATCH * AA_PATCH];
            CHECK((msaaPatch(60, endpoint) > 0) == available);
            CHECK(msaaPatch(150, hud) == 0);
            int before, after; double alpha;
            CHECK(interpolationPicture(&display, base + 103, &before, &after, &alpha) && alpha == .5);
            CHECK(shot(103));
            CHECK((msaaPatch(64, patch) > 0) == available && !memcmp(endpoint, patch, sizeof(patch)));
            CHECK(msaaPatch(150, patch) == 0 && !memcmp(hud, patch, sizeof(patch)));
            CHECK(shot(104) && (msaaPatch(68, patch) > 0) == available && !memcmp(endpoint, patch, sizeof(patch)));
            if (!gvkHasInterlock() && available && samples == 4 && raster == 4) {
                int mode = gpuOrderingMode();
                gpuSetOrderingMode(GPU_ORDERING_SPLIT);
                CHECK(hiresSceneMsaaNow() == 0);
                CHECK(!interpolationPicture(&display, base + 105, &before, &after, &alpha));
                gpuSetOrderingMode(mode);
                CHECK(hiresSceneMsaaNow() == samples);
            }
            hiresSetSceneMsaa(0);
            hiresSetSceneMsaaExact(0);
            if (available) CHECK(!interpolationPicture(&display, base + 105, &before, &after, &alpha));
        }
    }
    hiresSetSceneScale(0);
    interpolationSetEnabled(0);
    hiresSetSeamGuard(seam);
    return 0;
}
#undef AA_PATCH

static void anisoPanel(POLY_FT4* panel, int x, int tpage, int clut) {
    SetPolyFT4(panel);
    SetShadeTex(panel, 1);
    setXYWH(panel, x, 80, 16, 5);
    setUVWH(panel, 0, 0, 15, 127);
    panel->tpage = tpage;
    panel->clut = clut;
    s16* xy[] = {&panel->x0, &panel->x1, &panel->x2, &panel->x3};
    for (int i = 0; i < 4; ++i) {
        GtePrecise p = {.valid = 1, .x = xy[i][0], .y = xy[i][1], .z = 4096};
        memcpy(&p.word, xy[i], sizeof(p.word));
        gtePrecisionRecord(xy[i], &p);
    }
}

static void anisoFrame(int x, int tpage, int clut, int semi) {
    static POLY_FT4 scene, hud;
    DRAWENV env; SetDefDrawEnv(&env, 0, 0, 320, 224); PutDrawEnv(&env);
    pcInterpolationFrameBegin(8, 0, 0, 320, 224);
    RECT rect = {0, 0, 320, 224}; ClearImage(&rect, 0, 0, 0);
    anisoPanel(&scene, x, tpage, clut);
    anisoPanel(&hud, 150, tpage, clut);
    if (semi) SetSemiTrans(&scene, 1);
    pcInterpolationObject(&owner, &scene); pcInterpolationModel(&scene); pcInterpolationPrim(&scene);
    pcInterpolationObject(NULL, NULL);
    OTag tags[3]; ClearOTagR(tags, 3);
    AddPrim(&tags[2], &scene); AddPrim(&tags[1], &hud);
    pcDrawSceneOTag(&tags[2], &tags[1]);
    pcInterpolationFrameEnd();
}

static int sceneAnisoReplay(void) {
    int seam = hiresSeamGuard();
    hiresSetSeamGuard(0);
    interpolationSetEnabled(1);
    display.y = 0;
    size_t row = (size_t)(82 * 4) * pictureW;
    RECT paletteRect = {960, 480, 16, 1};
    uint16_t palette[16] = {0, 31, 31 << 5};
    LoadImage(&paletteRect, (u32*)palette);
    char root[1200]; snprintf(root, sizeof(root), "%s/aniso-pack", directory);
    CHECK(packDir(root));
    for (int format = 0; format < 3; ++format) {
        int pack = format != 0, indexed = format == 1;
        base += 1000;
        int tpage = GetTPage(pack ? 0 : 2, 0, 640, 0), clut = GetClut(960, 480);
        uint16_t pixels[16 * 128];
        int width = pack ? 4 : 16;
        RECT image = {640, 0, width, 128};
        for (int i = 0; i < width * 128; ++i) pixels[i] = pack ? 0x1111 : palette[1 + (i / width & 1)];
        LoadImage(&image, (u32*)pixels);
        char path[3400];
        if (pack) {
            TextureRequest req = {.tpage = tpage, .clut = clut, .w = 16, .h = 128};
            const DecodedTexture* d = textureCacheGet(req); CHECK(d);
            uint8_t rgba[32 * 256 * 4];
            for (int i = 0; i < 32 * 256; ++i) {
                int green = i / 32 & 1;
                rgba[i * 4] = indexed ? 1 + green : green ? 0 : 255;
                rgba[i * 4 + 1] = indexed ? 1 + green : green ? 255 : 0;
                rgba[i * 4 + 2] = indexed ? 1 + green : 0;
                rgba[i * 4 + 3] = 255;
            }
            CHECK(packPng(root, d, indexed, 32, 256, rgba));
            packPath(path, sizeof(path), root, d, indexed);
            texturePackSetRoot(root);
        }
        hiresSetAnisotropy(0);
        anisoFrame(60, tpage, clut, 0); anisoFrame(60, tpage, clut, 0); CHECK(shot(100));
        uint8_t hud[12]; memcpy(hud, &picture[(row + 152 * 4) * 3], sizeof(hud));
        CHECK(picture[(row + 62 * 4) * 3] == 0 || picture[(row + 62 * 4) * 3 + 1] == 0);
        hiresSetAnisotropy(2);
        int before, after; double alpha;
        CHECK(!interpolationPicture(&display, base + 101, &before, &after, &alpha));
        anisoFrame(60, tpage, clut, 0); anisoFrame(60, tpage, clut, 0); CHECK(shot(102));
        uint8_t endpoint[12]; memcpy(endpoint, &picture[(row + 62 * 4) * 3], sizeof(endpoint));
        CHECK(endpoint[0] >= 126 && endpoint[0] <= 129 && endpoint[1] >= 126 && endpoint[1] <= 129);
        anisoFrame(68, tpage, clut, 0); CHECK(shot(104));
        const InterpFrame* f = interpolationPicture(&display, base + 105, &before, &after, &alpha);
        CHECK(f && alpha == .5 && f->drawCount == 2 && f->mipCount > 0);
        const HiVertex* v = &f->vertices[f->draws[0].first];
        CHECK((v->sample[3] & INTERP_SAMPLE_MIPS) && !(v->wideEdge & INTERP_MIP_BASE_ONLY));
        CHECK(!!((v->sample[3] - 1u) & TEXTURE_FILTER_ANISOTROPIC_PACK) == pack);
        CHECK(!!(v->wideEdge & INTERP_MIP_SHARED) == (pack && !indexed));
        CHECK(!(f->vertices[f->draws[1].first].sample[3] & INTERP_SAMPLE_MIPS));
        static uint16_t native[320 * 224], next[320 * 224];
        VRect rect = {0, 0, 319, 223};
        gvkReadback(rect, native, 320);
        if (indexed) {
            palette[2] = 31 << 10;
            LoadImage(&paletteRect, (u32*)palette);
        }
        CHECK(shot(105));
        CHECK(!memcmp(endpoint, &picture[(row + 66 * 4) * 3], sizeof(endpoint)));
        CHECK(!memcmp(hud, &picture[(row + 152 * 4) * 3], sizeof(hud)));
        gvkReadback(rect, next, 320);
        CHECK(!memcmp(native, next, sizeof(native)));
        if (indexed) {
            palette[2] = 31 << 5;
            LoadImage(&paletteRect, (u32*)palette);
        }
        texturePackSetRoot("none");
        if (pack) CHECK(SDL_RemovePath(path));
    }
    hiresSetAnisotropy(0);
    interpolationSetEnabled(0);
    hiresSetSeamGuard(seam);
    return 0;
}

/* A full 8x page has twice as many texels as the entire snapshot arena has
 * words. Its artwork can outlive the pack and the palette used by live VRAM. */
static int fullPackReplay(void) {
    interpolationSetEnabled(1);
    display.y = 0;
    int tpage = GetTPage(0, 0, 640, 0), clut = GetClut(960, 480);
    static uint16_t native[64 * 256];
    for (size_t i = 0; i < sizeof(native) / sizeof(*native); ++i) native[i] = 0x1111;
    RECT image = {640, 0, 64, 256}, paletteRect = {960, 480, 16, 1};
    uint16_t palette[16] = {0, 31, 0x8000 | (31 << 5), 0};
    LoadImage(&image, (u32*)native);
    char root[1200]; snprintf(root, sizeof(root), "%s/full-pack", directory);
    CHECK(packDir(root));
    for (int indexed = 1; indexed >= 0; --indexed) {
        base += 1000;
        palette[1] = 31; LoadImage(&paletteRect, (u32*)palette);
        TextureRequest req = {.tpage = tpage, .clut = clut, .w = 256, .h = 256};
        const DecodedTexture* d = textureCacheGet(req); CHECK(d);
        uint8_t* rgba = malloc(2048u * 2048u * 4); CHECK(rgba);
        uint8_t row[2048 * 4];
        for (int x = 0; x < 2048; ++x) {
            int stripe = (x / 32) % 3;
            row[x * 4] = indexed ? stripe + 1 : stripe == 0 ? 255 : 0;
            row[x * 4 + 1] = indexed ? stripe + 1 : stripe == 1 ? 255 : 0;
            row[x * 4 + 2] = indexed ? stripe + 1 : 0;
            row[x * 4 + 3] = indexed || stripe == 0 ? 255 : stripe == 1 ? 128 : 0;
        }
        for (int y = 0; y < 2048; ++y) memcpy(rgba + y * sizeof(row), row, sizeof(row));
        int saved = packPng(root, d, indexed, 2048, 2048, rgba);
        free(rgba); CHECK(saved);
        char path[3400]; packPath(path, sizeof(path), root, d, indexed);
        texturePackSetRoot(root);
        anisoFrame(60, tpage, clut, 1); anisoFrame(60, tpage, clut, 1); CHECK(shot(100));
        size_t y = (size_t)(82 * 4) * pictureW;
        CHECK(picture[(y + 61 * 4) * 3] == 255);
        uint8_t green = picture[(y + 66 * 4) * 3 + 1];
        CHECK(green >= 125 && green <= 129);
        CHECK(!picture[(y + 70 * 4) * 3] && !picture[(y + 70 * 4) * 3 + 1]);
        uint8_t colors[16 * 4 * 3]; memcpy(colors, &picture[(y + 60 * 4) * 3], sizeof(colors));
        anisoFrame(68, tpage, clut, 1); CHECK(shot(102));
        int before, after; double alpha;
        const InterpFrame* f = interpolationPicture(&display, base + 103, &before, &after, &alpha);
        CHECK(f && alpha == .5 && f->packPages && f->pixelCount < 1024);
        const HiVertex* v = &f->vertices[f->draws[0].first];
        CHECK(v->sample[3] & INTERP_SAMPLE_RESIDENT);
        CHECK(!!(v->sample[3] & INTERP_SAMPLE_PALETTE) == indexed);
        uint32_t exact, again;
        RECT line = {70, 82, 2, 1}; StoreImage(&line, &exact);
        palette[1] = 31 << 10; LoadImage(&paletteRect, (u32*)palette);
        texturePackSetRoot("none"); CHECK(SDL_RemovePath(path));
        CHECK(shot(103));
        CHECK(!memcmp(colors, &picture[(y + 64 * 4) * 3], sizeof(colors)));
        StoreImage(&line, &again); CHECK(exact == again);
    }
    interpolationSetEnabled(0);
    return 0;
}

/* A box of the scene, x pixels in, and a line of text as wide as a texture page, always in the same place. */
static void lineFrame(int x) {
    static POLY_F4 box;
    DRAWENV env; SetDefDrawEnv(&env, 0, 0, 320, 224); env.tpage = GetTPage(0, 0, 640, 0); PutDrawEnv(&env);
    pcInterpolationFrameBegin(8, 0, 0, 320, 224);
    RECT rect = {0, 0, 320, 224}; ClearImage(&rect, 0, 0, 0);
    SetPolyF4(&box); setRGB0(&box, 248, 0, 0);
    box.x0 = box.x2 = x; box.x1 = box.x3 = x + 20;
    box.y0 = box.y1 = 40; box.y2 = box.y3 = 60;
    pcInterpolationObject(&owner, &box); pcInterpolationModel(&box); pcInterpolationPrim(&box);
    DrawPrim(&box); pcInterpolationObject(NULL, NULL);
    SPRT line; SetSprt(&line); SetShadeTex(&line, 1);
    line.x0 = 30; line.y0 = 80; line.u0 = line.v0 = 0; line.w = 256; line.h = 13; line.clut = GetClut(960, 480);
    pcTextureClass(&line, PC_TEX_TEXT); DrawPrim(&line);
    pcInterpolationFrameEnd(); interpolationPacketsDone();
}

/* A blurred line's picture has clear texels round it, so it is wider than a texture page: the scene still gets pictures
 * between two frames, with the line in them as it is in the frames. */
static int wideLineReplay(void) {
    interpolationSetEnabled(1);
    display.y = 0;
    base += 1000;
    uint16_t letters[13 * 64], palette[16] = {0, 31, 0x7fff};
    for (int i = 0; i < 13 * 64; ++i) letters[i] = i % 3 ? 0x1021 : 0x2101;
    RECT image = {640, 0, 64, 13}, paletteRect = {960, 480, 16, 1};
    LoadImage(&image, (u32*)letters);
    LoadImage(&paletteRect, (u32*)palette);
    textureSetPreBlur(PC_TEX_TEXT, PRE_BLUR_BILINEAR);
    const size_t row = (size_t)pictureW * 3, line = (size_t)(79 * 4) * row, rows = 15 * 4;
    lineFrame(20); lineFrame(20); CHECK(shot(100));
    uint8_t* shown = malloc(rows * row); CHECK(shown);
    memcpy(shown, picture + line, rows * row);
    CHECK(shown[6 * 4 * row + 40 * 4 * 3] || shown[6 * 4 * row + 41 * 4 * 3]);
    lineFrame(30); CHECK(shot(102));
    int before, after, wide = 0; double alpha;
    const InterpFrame* f = interpolationPicture(&display, base + 103, &before, &after, &alpha);
    CHECK(f && alpha == .5);
    for (int i = 0; i < f->drawCount; ++i) wide += f->vertices[f->draws[i].first].sample[2] == (260u | 17u << 16);
    CHECK(wide == 1);
    CHECK(shot(103));
    CHECK(picture[(size_t)(50 * 4) * row + 43 * 4 * 3] > 240 && !picture[(size_t)(50 * 4) * row + 22 * 4 * 3]);
    CHECK(!memcmp(shown, picture + line, rows * row));
    free(shown);
    textureSetPreBlur(PC_TEX_TEXT, PRE_BLUR_NEAREST);
    interpolationSetEnabled(0);
    return 0;
}

/* What the scene's effects keep in the room lies, in the picture between two frames, where a frame drawn there has
 * it: the clouds' and the leaves' shadows (and their drift), the glints on the open sea round it, the light the sea
 * throws on a hull, the light shafts, the firelight's rhythm, the ambient particles and the footstep dust. The eye
 * moves to the side, or turns, over a level ground of strips; for the hull they stand up from ROOM_FOOT. ROOM_FLOOR:
 * how far the ground and the sea lie under the eye; ROOM_STEP: the eye's way from one frame to the next, 16 pixels at
 * the ground's near edge. */
enum { ROOM_HORIZON = 60, ROOM_FAR = 100, ROOM_FOOT = 160, ROOM_NEAR = 220, ROOM_SCREEN = 256, ROOM_FLOOR = 512, ROOM_STRIPS = 10 };
#define ROOM_STEP 51.2f
static int roomFull; /* 1: the span buffer is full as the scene ends, where its effects need room in it */
static int roomHull; /* 1: the strips stand up out of the sea */

/* A frame from `part` of the eye's way, yaw `yaw` (radians), world-map origin shift `worldX` (0 outside the world
 * map), at `time` seconds, with `effects` where its scene ends. When `effects->dustCount > 0`, `effects->dust[k]`
 * holds each puff's room-space ground point, transformed into this view here. */
static int roomFrameAt(const LightParams* effects, float part, float time, float yaw, float worldX) {
    static POLY_F4 strips[ROOM_STRIPS], flame, figure;
    const float eye = part * ROOM_STEP, c = cosf(yaw), s = sinf(yaw);
    const float rot[3][3] = {{c, 0, s}, {0, 1, 0}, {-s, 0, c}};
    /* The camera's room-space offset turned into view space (so turning the
     * camera rotates the room about the eye cleanly, as in a real view). */
    const float roomPos[3] = {100 - eye, ROOM_FLOOR, 2000};
    float player[3];
    for (int i = 0; i < 3; i++)
        player[i] = rot[i][0] * roomPos[0] + rot[i][1] * roomPos[1] + rot[i][2] * roomPos[2];
    SceneParams scene = {.light = *effects};
    int lampScene = effects->lampShadow != 0;
    if (scene.light.lampShadow < 0) scene.light.lampShadow = 0;
    memcpy(scene.light.roomRot, rot, sizeof(rot));
    for (int i = 0; i < 3; i++) {
        float off = rot[i][0] * worldX;
        scene.light.roomOffset[i] = off;
        scene.light.roomTrans[i] = player[i] - off;
        scene.light.sun[i] = rot[i][0] * effects->sun[0] + rot[i][1] * effects->sun[1] + rot[i][2] * effects->sun[2];
    }
    scene.light.surfaceTime = scene.light.particleTime = scene.light.shaftTime = scene.light.flickerTime = time;
    if (effects->clouds > 0) {
        scene.light.cloudDrift[0] = fmodf(time, (float)SCENE_CLOUD_PERIOD);
        scene.light.cloudDrift[1] = fmodf(time + 10.0f, (float)SCENE_CLOUD_PERIOD);
    }
    for (int k = 0; k < effects->dustCount; k++) {
        const float* m = effects->dust[k];
        for (int i = 0; i < 3; i++)
            scene.light.dust[k][i] = rot[i][0] * m[0] + rot[i][1] * m[1] + rot[i][2] * m[2] + player[i];
    }
    if (lampScene) {
        float fz = (float)(ROOM_FLOOR * ROOM_SCREEN) / (float)(160 - ROOM_HORIZON);
        scene.light.figures = 1;
        scene.light.figure[0][0] = 20.0f - eye;
        scene.light.figure[0][1] = (float)ROOM_FLOOR;
        scene.light.figure[0][2] = fz;
    }
    pcInterpolationFrameBegin(8, 0, 0, 320, 224);
    RECT r = {0, 0, 320, 224}; ClearImage(&r, 24, 72, 152); /* the sea, where nothing is drawn */
    gp0Flush();
    CHECK(gvkSceneBegin((VRect){0, 0, 319, 223}, NULL, 0, 0));
    gp0SceneDepth(1, ROOM_SCREEN);
    for (int i = 0; i < ROOM_STRIPS; i++) {
        POLY_F4* p = &strips[i];
        SetPolyF4(p);
        if (lampScene) setRGB0(p, i & 1 ? 26 : 20, i & 1 ? 22 : 18, i & 1 ? 18 : 14);
        else if (effects->dustCount > 0 || (i & 1)) setRGB0(p, 176, 152, 112); else setRGB0(p, 136, 120, 88);
        s16* xy[] = {&p->x0, &p->x1, &p->x2, &p->x3};
        for (int k = 0; k < 4; k++) {
            int row = k < 2 ? ROOM_FAR : roomHull ? ROOM_FOOT : ROOM_NEAR, foot = roomHull ? ROOM_FOOT : row;
            float x = (float)((i + (k & 1) - ROOM_STRIPS / 2) * 160) - eye;
            GtePrecise at = {.valid = 1, .y = (float)row, .z = (float)(ROOM_FLOOR * ROOM_SCREEN) / (float)(foot - ROOM_HORIZON)};
            at.x = 160 + x * ROOM_SCREEN / at.z;
            xy[k][0] = (s16)at.x; xy[k][1] = (s16)row;
            memcpy(&at.word, xy[k], sizeof(at.word));
            gtePrecisionRecord(xy[k], &at);
        }
        pcInterpolationKeyType(strips, strips, (unsigned)i, p, PC_INTERP_TERRAIN);
        DrawPrim(p);
    }
    if (effects->glow > 0) {
        /* A warm fire source on the ground so firelight's flicker modulates its glow. */
        SetPolyF4(&flame);
        setRGB0(&flame, 255, 160, 24);
        s16* xy[] = {&flame.x0, &flame.x1, &flame.x2, &flame.x3};
        const float z = 1280.0f; /* row 162.4 */
        const float cx = 160.0f - eye * ROOM_SCREEN / z;
        for (int k = 0; k < 4; k++) {
            GtePrecise at = {.valid = 1, .x = cx + ((k & 1) ? 14.0f : -14.0f),
                             .y = (k < 2 ? 150.0f : 174.0f), .z = z};
            xy[k][0] = (s16)at.x; xy[k][1] = (s16)at.y;
            memcpy(&at.word, xy[k], sizeof(at.word));
            gtePrecisionRecord(xy[k], &at);
        }
        pcInterpolationKeyType(&flame, &flame, 0, &flame, PC_INTERP_MODEL);
        DrawPrim(&flame);
    } else if (lampScene) {
        /* An orange flame and a figure standing on the dark ground, fixed in the room. */
        float fz = (float)(ROOM_FLOOR * ROOM_SCREEN) / (float)(160 - ROOM_HORIZON);
        SetPolyF4(&flame); setRGB0(&flame, 255, 88, 16);
        s16* fxy[] = {&flame.x0, &flame.x1, &flame.x2, &flame.x3};
        for (int k = 0; k < 4; k++) {
            float x = (k & 1 ? -110.0f : -190.0f) - eye;
            float y = k < 2 ? 105.0f : 160.0f;
            GtePrecise at = {.valid = 1, .x = 160.0f + x * ROOM_SCREEN / fz, .y = y, .z = fz};
            fxy[k][0] = (s16)at.x; fxy[k][1] = (s16)at.y;
            memcpy(&at.word, fxy[k], sizeof(at.word));
            gtePrecisionRecord(fxy[k], &at);
        }
        pcInterpolationKeyType(&flame, &flame, 0, &flame, PC_INTERP_TERRAIN);
        DrawPrim(&flame);
        gp0Flush();
        gp0SceneDepth(1, -ROOM_SCREEN);
        SetPolyF4(&figure); setRGB0(&figure, 160, 80, 60);
        s16* gxy[] = {&figure.x0, &figure.x1, &figure.x2, &figure.x3};
        for (int k = 0; k < 4; k++) {
            float x = (k & 1 ? 50.0f : -10.0f) - eye;
            float y = k < 2 ? 100.0f : 160.0f;
            GtePrecise at = {.valid = 1, .x = 160.0f + x * ROOM_SCREEN / fz, .y = y, .z = fz};
            gxy[k][0] = (s16)at.x; gxy[k][1] = (s16)at.y;
            memcpy(&at.word, gxy[k], sizeof(at.word));
            gtePrecisionRecord(gxy[k], &at);
        }
        pcInterpolationKeyType(&figure, &figure, 0, &figure, PC_INTERP_SPRITE);
        DrawPrim(&figure);
    }
    gp0Flush();
    gp0SceneDepth(0, SCENE_Z_NONE);
    if (roomFull) frame()->spanUsed = SPAN_BYTES;
    gvkSceneEnd(&scene);
    interpolationSceneEnd(&scene);
    pcInterpolationFrameEnd(); interpolationPacketsDone();
    return 0;
}

/* How many pixels of the picture differ from `other` by more than a rounding. */
static int roomDiffer(const uint8_t* other) {
    int count = 0;
    for (size_t i = 0; i < (size_t)pictureW * pictureH; i++) {
        const uint8_t *p = picture + i * 3, *q = other + i * 3;
        count += abs(p[0] - q[0]) > 1 || abs(p[1] - q[1]) > 1 || abs(p[2] - q[2]) > 1;
    }
    return count;
}

static int roomBetween(SDL_Window* window) {
    const LightParams view = {.on = 1, .up = {0, -1, 0}, .sun = {0, -0.5f, 0.8660254f}, .screenZ = ROOM_SCREEN,
                              .centerX = 160, .centerY = ROOM_HORIZON, .focus = 1500, .roomRot = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    LightParams clouds = view, leaves = view, glints = view, water = view, particles = view, snow = view, sand = view,
                lamps = view, shafts = view, fire = view, dust = view;
    clouds.clouds = 0.8f; clouds.cloudSize = 300;
    leaves.clouds = 0.62f; leaves.cloudSize = 129; leaves.cloudFar = leaves.leaves = 1;
    glints.glints = glints.glintDensity = 1; glints.glintSea = 1;
    particles.particles = 3; particles.particleSize = 1; particles.particleBox = 3750;
    snow = particles; snow.placeKind = PLACE_SNOW;
    sand = particles; sand.placeKind = PLACE_SAND;
    water.waterLight = 1; water.waterCell = 60; water.waterReach = 420; water.waterTall = 210;
    water.waterDay = water.waterSea = 1;
    lamps.lampShadow = 0.6f; lamps.lampPool = 0.35f; lamps.lampHeight = 300.0f;
    lamps.lampFlicker = 0.4f; lamps.flickerSpeed = 1.8f; lamps.flickerIrregular = 0.6f;
    shafts.shafts = 0.8f;
    fire.glow = 1.5f; fire.flicker = 0.9f; fire.flickerSpeed = 1.8f; fire.flickerIrregular = 0.6f;
    dust.dustCount = 2; dust.dustSize = 96; dust.dustCover = 0.9f;
    /* Room-space ground points (x, y, z) relative to player origin (100, 512, 2000). */
    dust.dust[0][0] = -140; dust.dust[0][1] = 0; dust.dust[0][2] = -700;
    dust.dust[0][3] = 0.35f; dust.dust[0][4] = 1.0f; dust.dust[0][5] = 0.25f;
    dust.dust[1][0] = 60; dust.dust[1][1] = 0; dust.dust[1][2] = -550;
    dust.dust[1][3] = 0.25f; dust.dust[1][4] = 1.0f; dust.dust[1][5] = 0.75f;
    /* The seconds of the two frames and of the picture between. Where the hour they repeat over starts again, it
     * keeps the earlier frame's; cloud drift wraps cleanly at SCENE_CLOUD_PERIOD. */
    const struct { const char* name; const LightParams* light; float from, to, between, yaw0, yaw1, yawMid; } cases[] = {
        {"cloud shadows", &clouds, 1, 1.5f, 1.25f, 0, 0, 0},
        {"cloud shadows, drift wrap", &clouds, 511.75f, 0.25f, 0.0f, 0, 0, 0},
        {"leaf shadows", &leaves, 1, 1.5f, 1.25f, 0, 0, 0},
        {"leaf shadows, a new hour", &leaves, 3599.5f, 0.25f, 3599.5f, 0, 0, 0},
        {"water glints", &glints, 1, 1.5f, 1.25f, 0, 0, 0},
        {"water glints, a new hour", &glints, 3599.5f, 0.25f, 3599.5f, 0, 0, 0},
        {"light from water", &water, 1, 1.5f, 1.25f, 0, 0, 0},
        {"light from water, a new hour", &water, 3599.5f, 0.25f, 3599.5f, 0, 0, 0},
        {"particles", &particles, 1, 1.5f, 1.25f, 0, 0, 0},
        {"particles, a new hour", &particles, 3599.5f, 0.25f, 3599.5f, 0, 0, 0},
        {"snow", &snow, 1, 1.5f, 1.25f, 0, 0, 0},
        {"sand", &sand, 1, 1.5f, 1.25f, 0, 0, 0},
        {"lamp shadows", &lamps, 1, 1.5f, 1.25f, 0, 0, 0},
        {"lamp shadows, a new hour", &lamps, 3599.5f, 0.25f, 3599.5f, 0, 0, 0},
        {"light shafts", &shafts, 1, 5.0f, 3.0f, 0, 0, 0},
        {"light shafts, a new hour", &shafts, 3599.5f, 0.25f, 3599.5f, 0, 0, 0},
        {"firelight", &fire, 0.0f, 0.25f, 0.125f, 0, 0, 0},
        {"firelight, a new hour", &fire, 3599.5f, 0.25f, 3599.5f, 0, 0, 0},
        {"footstep dust", &dust, 1, 1.5f, 1.25f, 0, 0, 0},
        {"footstep dust, turning", &dust, 1, 1.5f, 1.25f, -0.06f, 0.06f, 0.0f},
    };
    int color = hiresColor();
    CHECK(sceneMakeNow(1));
    CHECK(!resizeWindow(window, 1280, 896));
    CHECK(presentSetAspectText("1:1")); presentSetExpandedVertical(0);
    wideReset(); pcWideSetMode(PC_WIDE_FIELD);
    display = (GpuDisplay){.w = 320, .h = 224, .enabled = 1};
    hiresSetUpscale(4); hiresSetPrecision(1); hiresSetColor(HIRES_COLOR_TRUE);
    CHECK(gvkHiConfigure(4, HIRES_COLOR_TRUE) == 4);
    DRAWENV env; SetDefDrawEnv(&env, 0, 0, 320, 224); PutDrawEnv(&env);
    size_t bytes = (size_t)pictureW * pictureH * 3;
    uint8_t* between = malloc(bytes); CHECK(between);
    int wrong = 0;
    for (size_t i = 0; i < SDL_arraysize(cases); i++) {
        const LightParams* light = cases[i].light;
        const float from = cases[i].from, to = cases[i].to, middle = cases[i].between;
        int before, after, off = 0; double alpha;
        roomHull = light == &water;
        base += 1000;
        interpolationSetEnabled(1);
        CHECK(!roomFrameAt(light, 0, from, cases[i].yaw0, 0) && !roomFrameAt(light, 0, from, cases[i].yaw0, 0)); CHECK(shot(100));
        CHECK(!roomFrameAt(light, 1, to, cases[i].yaw1, 0)); CHECK(shot(102));
        CHECK(interpolationPicture(&display, base + 103, &before, &after, &alpha) && alpha == .5);
        CHECK(shot(103)); memcpy(between, picture, bytes);
        interpolationSetEnabled(0);
        for (roomFull = 0; roomFull < 2; roomFull++) {
            CHECK(!roomFrameAt(light, 0.5f, middle, cases[i].yawMid, 0)); CHECK(shot(110 + (unsigned)roomFull));
            off += roomDiffer(between);
        }
        roomFull = 0;
        LightParams plain = view;
        if (light->glow > 0) plain.glow = light->glow; /* keep the flame itself, without flicker */
        if (light->lampShadow > 0) plain.lampShadow = -1.0f; /* same dark ground, flame and figure, without the effect */
        CHECK(!roomFrameAt(&plain, 0.5f, middle, cases[i].yawMid, 0)); CHECK(shot(112));
        int shown = roomDiffer(between);
        int stale = 1000;
        if (middle != from && (light->clouds > 0 || light->shafts > 0 || light->flicker > 0)) {
            CHECK(!roomFrameAt(light, 0.5f, from, cases[i].yawMid, 0)); CHECK(shot(113));
            stale = roomDiffer(between);
        }
        if (off || shown < 1000 || stale < 500)
            fprintf(stderr, "%s: the picture between two frames has %d pixels unlike a frame drawn there, %d unlike one without the effect, %d unlike unblended time\n",
                    cases[i].name, off, shown, stale);
        wrong += off || shown < 1000 || stale < 500;
    }
    roomHull = 0;
    /* World-map wrap boundary: across a jump of 49148 view units (>= 2000), cloud shadows and footstep dust snap to
     * the earlier frame's map origin instead of blending to the bogus halfway point (24576), while sky reach stays on
     * the player. */
    {
        LightParams wm = clouds;
        wm.dustCount = dust.dustCount; wm.dustSize = dust.dustSize; wm.dustCover = dust.dustCover;
        memcpy(wm.dust, dust.dust, sizeof(wm.dust));
        int before, after; double alpha;
        base += 1000;
        interpolationSetEnabled(1);
        CHECK(!roomFrameAt(&wm, 0, 1.0f, 0, 49150.0f) && !roomFrameAt(&wm, 0, 1.0f, 0, 49150.0f)); CHECK(shot(100));
        CHECK(!roomFrameAt(&wm, 1, 1.0f, 0, 2.0f)); CHECK(shot(102));
        CHECK(interpolationPicture(&display, base + 103, &before, &after, &alpha) && alpha == .5);
        CHECK(shot(103)); memcpy(between, picture, bytes);
        interpolationSetEnabled(0);
        /* Snapped reference: frame 0's map origin (49150) and frame 0's dust, with blended player origin (part 0.5). */
        LightParams snapped = wm;
        snapped.dust[0][0] += 0.5f * ROOM_STEP; snapped.dust[1][0] += 0.5f * ROOM_STEP;
        CHECK(!roomFrameAt(&snapped, 0.5f, 1.0f, 0, 49150.0f - 0.5f * ROOM_STEP)); CHECK(shot(110));
        int off = roomDiffer(between);
        /* Bogus interpolated midpoint (24576) would look completely different. */
        CHECK(!roomFrameAt(&wm, 0.5f, 1.0f, 0, 24576.0f)); CHECK(shot(111));
        int bogus = roomDiffer(between);
        if (off || bogus < 1000)
            fprintf(stderr, "world-map wrap snap: %d pixels unlike snapped frame, %d unlike bogus midpoint\n", off, bogus);
        wrong += off || bogus < 1000;
    }
    /* Camera cut (> 75 deg turn): room and dust snap to the earlier frame instead of blending across the cut. */
    {
        int before, after; double alpha;
        base += 1000;
        interpolationSetEnabled(1);
        CHECK(!roomFrameAt(&dust, 0, 1.0f, 0.0f, 0) && !roomFrameAt(&dust, 0, 1.0f, 0.0f, 0)); CHECK(shot(100));
        CHECK(!roomFrameAt(&dust, 1, 1.0f, 2.0f, 0)); CHECK(shot(102));
        CHECK(interpolationPicture(&display, base + 103, &before, &after, &alpha) && alpha == .5);
        CHECK(shot(103)); memcpy(between, picture, bytes);
        interpolationSetEnabled(0);
        LightParams snapped = dust;
        snapped.dust[0][0] += 0.5f * ROOM_STEP; snapped.dust[1][0] += 0.5f * ROOM_STEP;
        CHECK(!roomFrameAt(&snapped, 0.5f, 1.0f, 0.0f, 0)); CHECK(shot(110));
        int off = roomDiffer(between);
        CHECK(!roomFrameAt(&view, 0.5f, 1.0f, 0.0f, 0)); CHECK(shot(111));
        int shown = roomDiffer(between);
        if (off || shown < 1000)
            fprintf(stderr, "camera cut snap: %d pixels unlike snapped frame, %d unlike no-dust frame\n", off, shown);
        wrong += off || shown < 1000;
    }
    free(between);
    roomHull = 0;
    hiresSetColor(color);
    CHECK(!wrong);
    return 0;
}

/* A scene that stands still shows one picture: the ticks' (a captured
 * endpoint of the live draw) and the frames' between (the replay) agree in
 * every pixel, before a shader preset, under one, after it is unloaded, and
 * after memory pressure moved the wide canvas. Only a small mover on rows of
 * its own changes: without motion the presentation shows an endpoint again and
 * nothing is replayed, and a picture that never changes writes no new dump. */
enum { STILL_MOVER_Y = 8, STILL_MOVER_H = 8, STILL_MOVER_FROM = 40, STILL_MOVER_TO = 60 };
static unsigned stillVblank;
static int stillMover, stillLines;
static int stillWrong, stillLive;

/* A seed moves the ground's, the walls' and the shadow's corners and changes the walls' colours:
 * another scene that stands still too. */
static unsigned stillSeed, stillDrawn;
static unsigned stillRandom(unsigned range) {
    unsigned h = (stillSeed << 16) + ++stillDrawn;
    for (int i = 0; i < 3; i++) { h ^= h >> 15; h *= 0x2c1b3c6du; h ^= h >> 12; }
    return (h >> 8) % range;
}

static void stillVertex(s16* xy, double x, double y, int z) {
    xy[0] = (s16)SDL_floor(x); xy[1] = (s16)SDL_floor(y);
    GtePrecise p = {.valid = 1, .x = x, .y = y, .z = z};
    memcpy(&p.word, xy, sizeof(p.word));
    gtePrecisionRecord(xy, &p);
}

static void stillCorner(s16* xy, double x, double y, int z) {
    if (stillSeed) {
        x += stillRandom(64 * 256) / 256.0 - 32; y += stillRandom(64 * 256) / 256.0 - 32;
        z = 700 + (int)stillRandom(6000);
    }
    stillVertex(xy, x, y, z);
}

/* All of an actor's cell but its corners. */
static void stillCell(POLY_FT4* cells, int i, int* actor) {
    POLY_FT4* p = &cells[i]; SetPolyFT4(p); SetShadeTex(p, 1);
    int height = i ? 17 : 13;
    p->tpage = GetTPage(0, 0, 704, 0); p->clut = GetClut(960, 480);
    setUVWH(p, i * 16, 0, 15, height - 1);
    pcTextureClass(p, PC_TEX_SPRITE);
    pcSpritePosePart(cells, p, &p->x0, &p->x1, &p->x2, p->tpage, p->clut, i * 16, 0, 16, height);
    pcInterpolationKeyType(actor, cells, (unsigned)i, p, PC_INTERP_SPRITE);
}

/* The field as the free camera draws it (system/freecam.c: its tilts and distances are the ends of its ranges or lie
 * between them): fixed points of a room, projected as the GTE does and submitted by the model loops' tests
 * (game/main/render.c). A corner beside the camera or behind it has no exact position, and its whole face is drawn on
 * whole pixels, next to faces that are not. As in the field, each framebuffer has its own packets. */
static const struct { const char* name; double turn, tilt, distance; } stillViews[] = {
    {"turned 30 degrees", 30, 35, 1.4}, {"turned 135 degrees", 135, 35, 1.4}, {"low and close", 60, 8, 0.3}};
enum { STILL_VIEWS = sizeof(stillViews) / sizeof(*stillViews), STILL_DISTANCE = 4096, STILL_GRID = 4, STILL_TILE = 1147 };
static int stillView;               /* counted from 1; 0: the scene of stillFixed */
static int stillFaces, stillWhole;  /* the ground's faces drawn, and those of them on whole pixels */

/* The camera's matrix and the fraction its translation lost, as pcFieldLookAtPrecise makes them. */
static MATRIX stillCamera(double turn, double tilt, double distance, double lost[3]) {
    static const double at[3] = {37.3, 0, -21.6};
    double a = turn * SDL_PI_D / 180, p = tilt * SDL_PI_D / 180;
    double sa = SDL_sin(a), ca = SDL_cos(a), sp = SDL_sin(p), cp = SDL_cos(p);
    const double row[3][3] = {{ca, 0, -sa}, {-sp * sa, cp, -sp * ca}, {cp * sa, sp, cp * ca}}; /* right, down, forward */
    MATRIX m = {0};
    for (int r = 0; r < 3; r++) {
        double t = 0;
        for (int c = 0; c < 3; c++) {
            m.m[r][c] = (s16)SDL_lround(row[r][c] * 4096);
            t -= m.m[r][c] * (at[c] - distance * row[2][c]) / 4096;
        }
        m.t[r] = (s32)SDL_lround(t); lost[r] = t - m.t[r];
    }
    return m;
}

/* A point as the GTE projects it (RTPS; the field's offset and distance; a rounded division for the GTE's table): the word
 * held between -1024 and 1023, the quotient below 2, and an exact position only where neither limit was met (gte/gte.c
 * precisionProjected). */
enum { STILL_OFX = 160, STILL_OFY = 112, STILL_H = 512 };
static int stillPoint(const MATRIX* m, const double lost[3], const SVECTOR* v, GtePrecise* p) {
    s64 row[3]; s16 xy[2];
    for (int r = 0; r < 3; r++)
        row[r] = (s64)m->t[r] * 4096 + m->m[r][0] * v->vx + m->m[r][1] * v->vy + m->m[r][2] * v->vz;
    int z = (int)SDL_clamp(row[2] >> 12, 0, 65535), exact = STILL_H < 2 * z;
    s64 quotient = exact ? (STILL_H * 65536 + z / 2) / z : 0x1FFFF;
    for (int r = 0; r < 2; r++) {
        s64 at = (r ? STILL_OFY : STILL_OFX) + ((quotient * SDL_clamp(row[r] >> 12, -32768, 32767)) >> 16);
        xy[r] = (s16)SDL_clamp(at, -1024, 1023); exact &= at == xy[r];
    }
    *p = (GtePrecise){.valid = exact, .screen = STILL_H, .center = {STILL_OFX * 65536, STILL_OFY * 65536}};
    memcpy(&p->word, xy, sizeof(p->word));
    if (exact) {
        p->z = row[2] / 4096.0 + lost[2];
        p->x = STILL_OFX + (row[0] / 4096.0 + lost[0]) * STILL_H / p->z;
        p->y = STILL_OFY + (row[1] / 4096.0 + lost[1]) * STILL_H / p->z;
    }
    return z;
}

/* The corners go into the packet with what is known of them, as gteCopySxy leaves them. */
static void stillStore(s16* const xy[4], const GtePrecise p[4]) {
    for (int k = 0; k < 4; k++) { memcpy(xy[k], &p[k].word, sizeof(p[k].word)); gtePrecisionRecord(xy[k], &p[k]); }
}

/* The live views' scene effects (scene.c's Medium). A packet's depth is its ordering-table slot's, which counts at a
 * corner without an exact position: the field sorts by a sixteenth of the corners' mean depth. */
static int stillEffects;
static SceneParams stillParams;
static struct { const void* prim; int slot; } stillSlots[STILL_GRID * STILL_GRID + 4];
static int stillSlotCount;
static void stillSlot(const void* prim, int depth) { /* depth: the four corners' sum */
    if (stillSlotCount == (int)SDL_arraysize(stillSlots)) { stillWrong++; return; }
    stillSlots[stillSlotCount].prim = prim; stillSlots[stillSlotCount++].slot = depth / 4 / 16;
}

static void stillProject(const MATRIX* m, const double lost[3], const void* prim, s16* const xy[4], const SVECTOR v[4]) {
    GtePrecise p[4];
    int depth = 0;
    for (int k = 0; k < 4; k++) depth += stillPoint(m, lost, &v[k], &p[k]);
    stillStore(xy, p);
    stillSlot(prim, depth);
}

/* What sceneParams (scene.c) makes of every HD-2D effect at Medium, the vignette then at Subtle, in a field outdoors by
 * day whose sun was set in this view. The clock stands at 100 seconds. Contrast keep is off: it eases from frame to
 * frame by what it measured. */
static void stillMedium(const MATRIX* m, float focus) {
    const float seconds = 100, character = 84 /* scene_dust.h DUST_HEIGHT; the room's scale is 1 */, high = 55 * SDL_PI_F / 180;
    static const float side[3] = {-0.7071f, 0, 0.7071f};
    stillParams = (SceneParams){
        .dof = {.focus = focus, .band = 0.36f, .gain = 4, .radius = 1.25f, .tilt = 3, .bokeh = 4},
        .light = {.on = 1, .top = 0.225f, .shade = 0.5f, .bounce = 0.5f, .figureLight = 1, .glow = 0.5f, .shadow = 0.45f,
                  .fogMost = 0.33f, .fogDensity = 1.1f, .grade = 1, .gradeArea = 1, .vignette = 0.12f, .keepSky = 1,
                  .sheen = 0.42f, .glints = 1, .glintDensity = 1, .glintSea = 1, .surfaceTime = seconds,
                  .waterLight = 1, .waterCell = 10 / 36.0f * character, .waterReach = 2 * character, .waterTall = character,
                  .waterDay = 1, .waterFigures = 1, .shafts = 0.175f, .shaftTime = seconds,
                  .clouds = 0.38f, .cloudSize = 432 * focus / STILL_H, .cloudFar = 1,
                  .cloudDrift = {0.016f * seconds, 0.012f * seconds}, .glare = 1,
                  .particles = 2, .particleSize = 0.45f, .particleTime = seconds, .particleBox = 2.5f * focus,
                  .blurBand = 0.36f, .blurGain = 4, .blurRadius = 1.25f, .blurTilt = 3,
                  .dustSize = 0.2f * character, .dustCover = 0.9f, .figures = 1,
                  .screenZ = STILL_H, .centerX = STILL_OFX, .centerY = STILL_OFY, .focus = focus}};
    LightParams* l = &stillParams.light;
    float along = 0, length = 0, level[3];
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) l->roomRot[r][c] = m->m[r][c] / 4096.0f;
        l->roomTrans[r] = (float)m->t[r];
        l->up[r] = -l->roomRot[r][1];
        along += side[r] * l->up[r];
    }
    for (int r = 0; r < 3; r++) { level[r] = side[r] - along * l->up[r]; length += level[r] * level[r]; }
    for (int r = 0; r < 3; r++) l->sun[r] = l->up[r] * sinf(high) + level[r] / sqrtf(length) * cosf(high);
}

/* The scene from `first` to the tag after it, with the effects. This test links the Original engine, in which every
 * level is off and pcSceneDepth registers no scene: it starts, takes its packets' depths and ends here by the same calls
 * as in DrawOTag's walk (libgpu.c) and scene.c's walkStart and finish. */
static void stillLitScene(const OTag* first, const OTag* after) {
    VRect narrow, wide;
    int inset[2] = {0, 0};
    gp0SceneRaster(1);
    int rects = gp0SceneRects(&narrow, &wide, inset);
    gp0Flush();
    if (rects != 2 || !gvkSceneBegin(narrow, &wide, inset[0], inset[1])) {
        printf("still scene: the device did not take the wide scene for its effects\n"); stillWrong++;
    }
    gp0SceneDepth(1, SCENE_Z_NONE);
    for (const OTag* p = first; p != after; p = (const OTag*)OT_NEXT(*p)) {
        for (int i = 0; i < stillSlotCount; i++)
            if (stillSlots[i].prim == p) { gp0SceneDepth(1, stillSlots[i].slot * 16 + 8.0f); DrawPrim((void*)p); }
    }
    gp0SceneRaster(0);
    gp0Flush();
    gp0SceneDepth(0, SCENE_Z_NONE);
    gvkSceneEnd(&stillParams);
    interpolationSceneEnd(&stillParams);
}

/* A face as a model loop submits it: 0 when the loop drops it. */
static int stillFace(const MATRIX* m, const double lost[3], void* prim, s16* const xy[4], const SVECTOR v[4]) {
    GtePrecise p[4];
    int x[4], y[4], depth = 0, treatment = 0, inX = 0, inY = 0, wideX = 0, wideY = 0;
    for (int k = 0; k < 4; k++) {
        depth += stillPoint(m, lost, &v[k], &p[k]);
        x[k] = (s16)p[k].word; y[k] = (s16)(p[k].word >> 16);
        inX |= (unsigned)x[k] < 320; wideX |= PC_WIDE_UX(x[k], 320);
        inY |= (unsigned)y[k] < 223; wideY |= PC_WIDE_UY(y[k], 223);
    }
    int facing = (x[1] - x[0]) * (y[2] - y[0]) - (y[1] - y[0]) * (x[2] - x[0]);
    if (pcGeometryActive() && p[0].valid && p[1].valid && p[2].valid) {
        double area = (p[1].x - p[0].x) * (p[2].y - p[0].y) - (p[1].y - p[0].y) * (p[2].x - p[0].x);
        if (facing <= 0 && area > 1e-6) treatment = PC_GEOMETRY_ONLY;
        if (facing > 0 && area <= 1e-6) treatment = PC_GEOMETRY_HIDE;
    }
    if (facing <= 0 && treatment != PC_GEOMETRY_ONLY) return 0;
    if (!(inX || wideX) || !(inY || wideY) || !(depth >> 4)) return 0;
    stillStore(xy, p);
    stillSlot(prim, depth);
    if (!inX || !inY) pcWideOnly(prim);
    if (treatment) pcGeometryPrim(prim, treatment);
    return 1;
}

static void stillField(OTag* tag) {
    static struct { POLY_FT4 ground[STILL_GRID * STILL_GRID], cells[2]; POLY_G4 wall; POLY_F4 shadow; } buffers[2], *b;
    static int owners[4];
    b = &buffers[display.y != 0];
    double lost[3];
    MATRIX room = stillCamera(stillViews[stillView - 1].turn, stillViews[stillView - 1].tilt,
                              stillViews[stillView - 1].distance * STILL_DISTANCE, lost);
    unsigned drawn = 0;
    stillFaces = stillWhole = stillSlotCount = 0;
    stillMedium(&room, (float)(int)(stillViews[stillView - 1].distance * STILL_DISTANCE)); /* the look-at point's depth */
    for (int i = 0; i < STILL_GRID * STILL_GRID; i++) {
        POLY_FT4* p = &b->ground[i]; SetPolyFT4(p); SetShadeTex(p, 1);
        p->tpage = GetTPage(2, 0, 640, 0);
        setUVWH(p, 0, 0, 63, 63);
        s16 x = (s16)((i % STILL_GRID - STILL_GRID / 2) * STILL_TILE), z = (s16)((STILL_GRID / 2 - i / STILL_GRID) * STILL_TILE);
        const SVECTOR v[4] = {{x, 0, z}, {x + STILL_TILE, 0, z}, {x, 0, z - STILL_TILE}, {x + STILL_TILE, 0, z - STILL_TILE}};
        s16* const xy[4] = {&p->x0, &p->x1, &p->x2, &p->x3};
        if (!stillFace(&room, lost, p, xy, v)) continue;
        drawn |= 1u << i; stillFaces++;
        for (int k = 0, exact = 1; k < 4 && exact; k++) {
            u32 word; GtePrecise at; memcpy(&word, xy[k], sizeof(word));
            exact = gtePrecisionLookup(xy[k], word, &at); stillWhole += !exact;
        }
        pcInterpolationKeyType(&owners[0], b->ground, (unsigned)i, p, PC_INTERP_MODEL);
    }
    POLY_G4* wall = &b->wall; SetPolyG4(wall);
    setRGB0(wall, 200, 40, 24); setRGB1(wall, 90, 120, 40); setRGB2(wall, 40, 200, 90); setRGB3(wall, 180, 180, 30);
    static const SVECTOR side[4] = {{1022, -700, 894}, {1178, -700, -294}, {1022, 0, 894}, {1178, 0, -294}};
    s16* const wallXy[4] = {&wall->x0, &wall->x1, &wall->x2, &wall->x3};
    int walled = stillFace(&room, lost, wall, wallXy, side);
    if (walled) pcInterpolationKeyType(&owners[1], wall, 0, wall, PC_INTERP_MODEL);
    /* No test for the shadow (RotAverage4) and the actor's cells, which face the camera at the actor's feet. */
    POLY_F4* shadow = &b->shadow; SetPolyF4(shadow); SetSemiTrans(shadow, 1); setRGB0(shadow, 80, 80, 80);
    static const SVECTOR feet = {120, 0, -80}, under[4] = {{24, 0, 16}, {216, 0, 16}, {24, 0, -176}, {216, 0, -176}};
    s16* const shadowXy[4] = {&shadow->x0, &shadow->x1, &shadow->x2, &shadow->x3};
    stillProject(&room, lost, shadow, shadowXy, under);
    pcInterpolationKeyType(&owners[2], shadow, 0, shadow, PC_INTERP_SHADOW);
    MATRIX facing = {.m = {{4096, 0, 0}, {0, 4096, 0}, {0, 0, 4096}}};
    for (int r = 0; r < 3; r++) {
        double t = room.t[r] + lost[r] + (room.m[r][0] * feet.vx + room.m[r][1] * feet.vy + room.m[r][2] * feet.vz) / 4096.0;
        facing.t[r] = (s32)SDL_lround(t); lost[r] = t - facing.t[r];
        stillParams.light.figure[0][r] = (float)facing.t[r]; /* the actor's cast shadow starts at its feet */
    }
    for (int i = 0; i < 2; i++) { /* the upper cell's rows 8 to 12 lie over the lower one's clear rows */
        POLY_FT4* p = &b->cells[i];
        s16 top = i ? -136 : -200, bottom = i ? 0 : -96;
        const SVECTOR v[4] = {{-64, top, 0}, {64, top, 0}, {-64, bottom, 0}, {64, bottom, 0}};
        s16* const xy[4] = {&p->x0, &p->x1, &p->x2, &p->x3};
        stillCell(b->cells, i, &owners[3]);
        stillProject(&facing, lost, p, xy, v);
    }
    AddPrim(tag, &b->cells[0]); AddPrim(tag, &b->cells[1]); /* the last added is the first drawn */
    AddPrim(tag, shadow);
    if (walled) AddPrim(tag, wall);
    for (int i = STILL_GRID * STILL_GRID - 1; i >= 0; i--) if (drawn & 1u << i) AddPrim(tag, &b->ground[i]);
}

static void stillFixed(OTag* tag) {
    static POLY_FT4 ground, cells[2];
    static POLY_G4 walls[3];
    static POLY_F4 shadow;
    static int owners[4];
    /* The ground runs towards the camera and past the lower edge. */
    SetPolyFT4(&ground); SetShadeTex(&ground, 1);
    ground.tpage = GetTPage(2, 0, 640, 0);
    setUVWH(&ground, 0, 0, 63, 63);
    stillCorner(&ground.x0, -60.375, 118.625, 6000); stillCorner(&ground.x1, 381.25, 112.5, 6000);
    stillCorner(&ground.x2, -190.5, 331.75, 900); stillCorner(&ground.x3, 518.625, 338.25, 900);
    pcInterpolationKeyType(&owners[0], &ground, 0, &ground, PC_INTERP_MODEL);
    /* Two walls share an edge, the third overlaps both. */
    static const double corner[3][4][2] = {
        {{60.3, 40.6}, {121.4, 47.7}, {55.8, 150.2}, {118.9, 163.6}},
        {{121.4, 47.7}, {178.2, 36.1}, {118.9, 163.6}, {183.5, 148.4}},
        {{98.7, 70.3}, {150.6, 66.8}, {92.1, 181.9}, {158.3, 176.2}}};
    for (int i = 0; i < 3; i++) {
        POLY_G4* p = &walls[i]; SetPolyG4(p);
        setRGB0(p, 200, 40 + i * 60, 24); setRGB1(p, 90, 120, 40 + i * 60);
        setRGB2(p, 40, 200 - i * 50, 90); setRGB3(p, 180, 180, 30 + i * 40);
        u8* rgb[] = {&p->r0, &p->r1, &p->r2, &p->r3};
        for (int k = 0; stillSeed && k < 12; k++) rgb[k / 3][k % 3] = (u8)stillRandom(256);
        s16* xy[] = {&p->x0, &p->x1, &p->x2, &p->x3};
        for (int k = 0; k < 4; k++) stillCorner(xy[k], corner[i][k][0], corner[i][k][1], k & 1 ? 2600 : 2100);
        pcInterpolationKeyType(&owners[1], walls, (unsigned)i, p, PC_INTERP_MODEL);
    }
    SetPolyF4(&shadow); SetSemiTrans(&shadow, 1); setRGB0(&shadow, 80, 80, 80);
    stillCorner(&shadow.x0, 190.4, 165.3, 1900); stillCorner(&shadow.x1, 280.2, 160.7, 1900);
    stillCorner(&shadow.x2, 170.6, 204.4, 1300); stillCorner(&shadow.x3, 296.1, 210.8, 1300);
    pcInterpolationKeyType(&owners[2], &shadow, 0, &shadow, PC_INTERP_SHADOW);
    /* An actor's two cells, the upper one over the lower one's clear rows,
     * their join a fraction of a pixel off the native rows. */
    for (int i = 0; i < 2; i++) {
        POLY_FT4* p = &cells[i];
        double top = i ? 153.42578125 : 148.05078125, bottom = i ? 164.84765625 : 156.78515625;
        stillCell(cells, i, &owners[3]);
        stillVertex(&p->x0, 230.25, top, 1000); stillVertex(&p->x1, 241.25, top, 1000);
        stillVertex(&p->x2, 230.25, bottom, 1000); stillVertex(&p->x3, 241.25, bottom, 1000);
    }
    AddPrim(tag, &cells[0]); AddPrim(tag, &cells[1]); /* the last added is the first drawn */
    AddPrim(tag, &shadow);
    for (int i = 2; i >= 0; i--) AddPrim(tag, &walls[i]);
    AddPrim(tag, &ground);
}

static void stillDraw(void) {
    static POLY_F4 mover;
    stillMover = stillMover == STILL_MOVER_FROM ? STILL_MOVER_TO : STILL_MOVER_FROM;
    display.y = 256 - display.y;
    stillDrawn = 0;
    DRAWENV env; SetDefDrawEnv(&env, 0, display.y, 320, stillLines); PutDrawEnv(&env);
    pcInterpolationFrameBegin(8, 0, display.y, 320, stillLines);
    RECT r = {0, display.y, 320, stillLines}; ClearImage(&r, 0, 0, 0);
    SetPolyF4(&mover); setRGB0(&mover, 248, 0, 0);
    setXYWH(&mover, stillMover, STILL_MOVER_Y, 8, STILL_MOVER_H);
    pcInterpolationKeyType(&owner, &mover, 0, &mover, PC_INTERP_MODEL);

    OTag tags[3]; ClearOTagR(tags, 3);
    AddPrim(&tags[stillEffects ? 1 : 2], &mover); /* drawn over the scene; no effect may light it or spread its light */
    if (stillView) stillField(&tags[2]); else stillFixed(&tags[2]);
    if (stillEffects) {
        static POLY_F4 strip; /* black beside the mover, as without the effects */
        SetPolyF4(&strip); setRGB0(&strip, 0, 0, 0);
        setXYWH(&strip, STILL_MOVER_FROM, STILL_MOVER_Y, STILL_MOVER_TO + 8 - STILL_MOVER_FROM, STILL_MOVER_H);
        AddPrim(&tags[1], &strip);
        stillLitScene(&tags[2], &tags[1]);
        DrawOTag(&tags[1]);
    } else {
        pcDrawSceneOTag(&tags[2], &tags[1]);
    }
    pcInterpolationFrameEnd();
    wideVBlank(&display);
}

/* shot() keeps the last picture when no dump was written. Here every picture
 * differs from the one before it (the mover), so each needs a dump of its own. */
static int freshShot(unsigned vblank) {
    char path[1200]; snprintf(path, sizeof(path), "%s/present_%06u.png", directory, base + vblank);
    return !SDL_GetPathInfo(path, NULL) && shot(vblank) && SDL_GetPathInfo(path, NULL);
}

static int stillMoverAt(int x) {
    for (int at = STILL_MOVER_FROM; at <= STILL_MOVER_TO; at += 10)
        if ((expandedColour(at + 4, STILL_MOVER_Y + 4, 0) > 0) != (at == x)) return 0;
    return 1;
}

/* Whether this device rounds one scene apart on the two framebuffers' rows. NVIDIA's does (measured on an RTX 3070 Ti): in
 * up to 106 pixels of a picture by one step, and in one, on the edge between two faces of the ground, it takes the other
 * face. Everywhere else the two framebuffers' pictures are equal to the bit. */
enum { STILL_APART = 110, STILL_APART_EDGE = 1 };
static int stillRoundsApart(void) {
    VkPhysicalDeviceProperties device;
    vkGetPhysicalDeviceProperties(vk.physical, &device);
    return device.vendorID == 0x10DE;
}

/* Every pixel but those of the mover's rows. `apart`: the pictures of two framebuffers, on a device that rounds them
 * apart: up to STILL_APART pixels by one step and STILL_APART_EDGE by more. */
static int stillSame(const uint8_t* want, const char* config, const char* stage, const char* which, int apart) {
    PresentConstants pc; presentConstants(&display, pictureW, pictureH, &pc, NULL, 0);
    const WideView* view = wideCurrentView();
    int top = view->wide ? view->top : 0;
    int skip0 = pc.dest[1] + (top + STILL_MOVER_Y - 2) * pc.dest[3] / pc.disp[3];
    int skip1 = pc.dest[1] + (top + STILL_MOVER_Y + STILL_MOVER_H + 2) * pc.dest[3] / pc.disp[3];
    int bad = 0, far = 0, farX = 0, farY = 0, most = 0, x0 = pictureW, y0 = pictureH, x1 = -1, y1 = -1;
    for (int y = 0; y < pictureH; y++) {
        if (y >= skip0 && y <= skip1) continue;
        for (int x = 0; x < pictureW; x++) {
            const uint8_t *a = want + ((size_t)y * pictureW + x) * 3, *b = picture + ((size_t)y * pictureW + x) * 3;
            if (!memcmp(a, b, 3)) continue;
            int step = 0;
            for (int c = 0; c < 3; c++) step = SDL_max(step, abs(a[c] - b[c]));
            most = SDL_max(most, step);
            if (step > 1 && !far++) { farX = x; farY = y; }
            bad++;
            if (x < x0) x0 = x;
            if (x > x1) x1 = x;
            if (y < y0) y0 = y;
            if (y > y1) y1 = y;
        }
    }
    int few = apart && bad <= STILL_APART && far <= STILL_APART_EDGE;
    if (bad) printf("still scene, %s, %s: the picture %s differs in %d pixels (%d,%d..%d,%d) by up to %d%s\n",
                    config, stage, which, bad, x0, y0, x1, y1, most, few ? ", as this device rounds" : "");
    if (far) printf("still scene, %s, %s: %d of them by more than one step, the first at %d,%d\n", config, stage, far, farX, farY);
    return !bad || few;
}

/* A picture of the framebuffer at display row `row`: to the bit that framebuffer's first one since *have was 0, for which
 * `want` has room for two pictures. The two framebuffers' first ones are each other's too. */
static void stillCompare(uint8_t* want, int* have, int row, const char* config, const char* stage, const char* which) {
    size_t bytes = (size_t)pictureW * pictureH * 3;
    int side = row != 0;
    if (*have & 1 << side) {
        stillWrong += !stillSame(want + side * bytes, config, stage, which, 0);
        return;
    }
    memcpy(want + side * bytes, picture, bytes);
    *have |= 1 << side;
    if (*have == 3) stillWrong += !stillSame(want + !side * bytes, config, stage, side ? "of the lower framebuffer beside the upper one's"
                                             : "of the upper framebuffer beside the lower one's", stillRoundsApart());
}

/* The game's own pictures, as the 60 Hz modes show them (smoothing stands
 * aside): the two framebuffers take turns and nothing is replayed. Every
 * picture counts, from the first one after a stage's change. */
static int stillLivePictures(uint8_t* want, int* have, const char* config, const char* stage) {
    uint64_t replayed = vk.interpolatedPictures;
    CHECK(!interpolationEnabled() && gtePrecisionEnabled());
    for (int i = 0; i < 6; i++, stillVblank++) {
        int before, after; double alpha;
        stillDraw();
        CHECK(freshShot(stillVblank));
        CHECK(!interpolationCapturing() && !interpolationPicture(&display, base + stillVblank, &before, &after, &alpha));
        CHECK(stillMoverAt(stillMover));
        stillCompare(want, have, display.y, config, stage, display.y ? "of the lower framebuffer" : "of the upper framebuffer");
    }
    CHECK(vk.interpolatedPictures == replayed);
    return 0;
}

/* Ticks and the frames between them, shown and not compared. */
static int stillShow(void) {
    for (int k = 0; k < 4; k++, stillVblank += 2) {
        stillDraw(); CHECK(shot(stillVblank)); CHECK(shot(stillVblank + 1));
    }
    return 0;
}

/* Three ticks and the frame between after each. The first tick of each
 * framebuffer fills an empty reference; every other picture must equal it
 * (stillWrong counts those that do not, so one run names every stage). */
static int stillPictures(uint8_t* want, int* have, const char* config, const char* stage) {
    if (stillLive) return stillLivePictures(want, have, config, stage);
    /* A preset or a moved canvas may have reset the pair, and two frames make
     * one: its first endpoint can repeat the native picture shown before it. */
    for (int i = 0; i < 3; i++, stillVblank += 2) { stillDraw(); CHECK(shot(stillVblank)); }
    for (int i = 0; i < 3; i++, stillVblank += 2) {
        int before, after, shown = stillMover, row = display.y; double alpha; /* a tick shows the frame drawn before it */
        stillDraw();
        CHECK(freshShot(stillVblank));
        CHECK(interpolationPicture(&display, base + stillVblank, &before, &after, &alpha) && alpha == 0);
        CHECK(stillMoverAt(shown));
        /* The device can round one scene differently on the two framebuffers' rows: the frame
         * between is then the picture of the tick it follows. */
        if (stillSeed) *have = 0;
        stillCompare(want, have, row, config, stage, "on a tick");
        CHECK(freshShot(stillVblank + 1));
        CHECK(interpolationPicture(&display, base + stillVblank + 1, &before, &after, &alpha) && alpha == .5);
        CHECK(stillMoverAt((STILL_MOVER_FROM + STILL_MOVER_TO) / 2)); /* replayed, not an endpoint */
        stillCompare(want, have, row, config, stage, "between ticks");
    }
    return 0;
}

/* The free camera's views, live: all at 4x, the last two with the scene's effects too, then the last at the largest scale
 * from 8 down to 5 that this device holds, in a window of its size. */
static int stillFreeCamera(SDL_Window* window) {
    stillLive = 1;
    for (int part = 0; part < 3; part++) {
        int large = part == 2, effects = part == 1;
        int n = large ? 8 : 4, first = large ? STILL_VIEWS : effects ? STILL_VIEWS - 1 : 1;
        base += 1000; stillVblank = 100; stillLines = 224; stillMover = STILL_MOVER_FROM;
        wideReset(); pcWideSetMode(PC_WIDE_FIELD);
        CHECK(presentSetAspectText("16:9")); presentSetExpandedVertical(1);
        display = (GpuDisplay){0, 0, 320, 224, 0, 1, 0, 10, 8, 1, 240};
        for (;; n--) {
            CHECK(!resizeWindow(window, 427 * n, 240 * n));
            wideVBlank(&display);
            hiresSetUpscale(n); hiresSetPrecision(1); hiresSetColor(HIRES_COLOR_TRUE);
            if (gvkHiConfigure(n, HIRES_COLOR_TRUE) == n) break;
            CHECK(large);
            if (n == 5) { printf("still scene, free camera: no scale from 8x to 5x fits this device\n"); return 0; }
        }
        hiresSetSceneScale(0); hiresSetSceneMsaaExact(1); hiresSetSceneMsaa(4);
        CHECK(hiresSceneMsaaNow() == (hiresSceneMsaaSupported(4) ? 4 : 0));
        interpolationSetEnabled(0);
        uint8_t *want[STILL_VIEWS] = {0}, *filtered = malloc((size_t)pictureW * pictureH * 3 * 2); CHECK(filtered);
        int have[STILL_VIEWS] = {0}, tinted = 0;
        char config[STILL_VIEWS][80];
        CHECK(!effects || sceneMakeNow(1));
        stillEffects = effects;
        for (int stage = 0; stage < 3 + effects; stage++) {
            static const char* const stages[] = {"before a preset", "after a preset", "after a preset with feedback",
                                                 "after the effects were off"};
            int preset = stage == 1 || stage == 2;
            if (preset && !shaderChainAvailable()) continue;
            if (stage == 1) {
                shaderChainEdit(0);
                CHECK(shaderChainSetPath(XG_ROOT "/port/src/gpu/test/slang/twopass.slangp") && shaderChainPasses() == 2);
                CHECK(!stillPictures(filtered, &tinted, config[STILL_VIEWS - 1], "under a preset"));
            } else if (stage == 2) {
                CHECK(shaderChainSetPath(XG_ROOT "/port/src/gpu/test/slang/feedback.slangp") && shaderChainPasses() == 1);
                CHECK(!stillShow());
            } else if (stage == 3) {
                stillEffects = 0;
                for (stillView = first; stillView <= STILL_VIEWS; stillView++) {
                    int v = stillView - 1, plain = 0;
                    CHECK(!stillPictures(filtered, &plain, config[v], "with the effects off"));
                    int changed = roomDiffer(want[v]);
                    printf("still scene, %s: the effects change %d of %d pixels\n", config[v], changed, pictureW * pictureH);
                    CHECK(changed > pictureW * pictureH / 4);
                }
                stillEffects = 1;
            }
            if (preset) { shaderChainSetPath(""); CHECK(shaderChainPasses() == 0); }
            for (stillView = first; stillView <= STILL_VIEWS; stillView++) {
                int v = stillView - 1;
                if (!stage) {
                    want[v] = malloc((size_t)pictureW * pictureH * 3 * 2); CHECK(want[v]);
                    snprintf(config[v], sizeof(config[v]), "%dx, free camera %s, live%s", n, stillViews[v].name,
                             effects ? ", scene effects" : "");
                }
                CHECK(!stillPictures(want[v], &have[v], config[v], stages[stage]));
                CHECK(stillFaces > stillWhole && (stillView < STILL_VIEWS || stillWhole > 0));
                if (!stage) printf("still scene, %s: %d ground faces, %d of them on whole pixels\n", config[v], stillFaces, stillWhole);
            }
            stillView = STILL_VIEWS;
        }
        stillView = stillEffects = 0;
        for (int v = 0; v < STILL_VIEWS; v++) free(want[v]);
        free(filtered);
        hiresSetSceneMsaa(0); hiresSetSceneMsaaExact(0);
        CHECK(gvkHiConfigure(0, HIRES_COLOR_TRUE) == 0);
    }
    return 0;
}

static int stillScene(SDL_Window* window) {
    int precision = hiresPrecision(), color = hiresColor();
    uint16_t texels[64 * 64], cell[8 * 17] = {0}, palette[16] = {0, 31, 31 << 5};
    for (int i = 0; i < 64 * 64; i++) {
        int x = i % 64, y = i / 64;
        texels[i] = (uint16_t)((x / 8 + y / 8) & 1 ? 6 | 14 << 5 | 9 << 10 : (12 + x / 8) | 20 << 5 | y / 8 << 10);
    }
    for (int y = 0; y < 17; y++) for (int x = 0; x < 4; x++) {
        cell[y * 8 + x] = y < 13 ? 0x1111 : 0;
        cell[y * 8 + 4 + x] = y >= 5 ? 0x2222 : 0;
    }
    RECT page = {640, 0, 64, 64}, sheet = {704, 0, 8, 17}, clut = {960, 480, 16, 1};
    LoadImage(&page, (u32*)texels); LoadImage(&sheet, (u32*)cell); LoadImage(&clut, (u32*)palette);
    CHECK(!resizeWindow(window, 1708, 960)); /* the expanded 16:9 view at 4x */
    size_t bytes = (size_t)pictureW * pictureH * 3 * 2; /* one of each framebuffer */
    uint8_t *want = malloc(bytes), *filtered = malloc(bytes); CHECK(want && filtered);
    const char* fill = getenv("XG_TEST_HI_HEAP_PERCENT");
    char* savedFill = SDL_strdup(fill ? fill : "-1");
    /* The random scenes' seeds end at 0. Without subpixel geometry a ground's texels past the last
     * sampled row differ only where its next texel has another colour: the seeds that show it. */
    static const struct { int scale, vertical, precise, live; unsigned seeds[7]; } configs[] = {
        {4, 1, 1, 0, {1, 2, 3, 4, 5, 6}}, {4, 0, 1, 0, {0}}, {9, 1, 1, 0, {0}}, {4, 1, 0, 0, {7, 18}},
        {4, 1, 1, 1, {1, 2, 3, 4, 5, 6}}, {4, 0, 1, 1, {0}}, {9, 1, 1, 1, {0}}};
    for (size_t i = 0; i < sizeof(configs) / sizeof(*configs); i++) {
        int n = configs[i].scale, vertical = configs[i].vertical;
        char config[64];
        stillLive = configs[i].live;
        snprintf(config, sizeof(config), "%dx, vertical %d, subpixel geometry %d%s", n, vertical, configs[i].precise,
                 stillLive ? ", live" : "");
        base += 1000; stillVblank = 100; stillLines = 224; stillMover = STILL_MOVER_FROM;
        wideReset(); pcWideSetMode(PC_WIDE_FIELD);
        CHECK(presentSetAspectText("16:9")); presentSetExpandedVertical(vertical);
        display = (GpuDisplay){0, 0, 320, 224, 0, 1, 0, 10, 8, 1, 240};
        wideVBlank(&display);
        hiresSetUpscale(n); hiresSetPrecision(configs[i].precise); hiresSetColor(HIRES_COLOR_TRUE);
        int got = gvkHiConfigure(n, HIRES_COLOR_TRUE);
        if (got != n && n > 4) { printf("still scene%s: %dx does not fit this device\n", stillLive ? ", live" : "", n); continue; }
        CHECK(got == n);
        hiresSetSceneScale(0); hiresSetSceneMsaaExact(1); hiresSetSceneMsaa(4);
        CHECK(hiresSceneMsaaNow() == (hiresSceneMsaaSupported(4) ? 4 : 0));
        interpolationSetEnabled(!stillLive);
        int have = 0, tinted = 0;
        CHECK(!stillPictures(want, &have, config, "before a preset"));
        /* The ordered lists rasterise the replay on its own canvas's rows and still round it apart. */
        const unsigned* seeds = configs[i].seeds;
        if (*seeds && !gvkHasInterlock()) printf("still scene, %s: random scenes not compared without fragment shader interlock\n", config);
        for (; *seeds && gvkHasInterlock(); seeds++) {
            char stage[32]; int seen = 0;
            stillSeed = *seeds;
            snprintf(stage, sizeof(stage), "random scene %u", stillSeed);
            CHECK(!stillPictures(filtered, &seen, config, stage));
        }
        stillSeed = 0;
        if (shaderChainAvailable()) {
            shaderChainEdit(0);
            CHECK(shaderChainSetPath(XG_ROOT "/port/src/gpu/test/slang/twopass.slangp") && shaderChainPasses() == 2);
            CHECK(!stillPictures(filtered, &tinted, config, "under a preset"));
            shaderChainSetPath(""); CHECK(shaderChainPasses() == 0);
            CHECK(!stillPictures(want, &have, config, "after a preset"));
            /* Its picture takes in the pass's own last output: shown, not compared. */
            CHECK(shaderChainSetPath(XG_ROOT "/port/src/gpu/test/slang/feedback.slangp") && shaderChainPasses() == 1);
            CHECK(!stillShow());
            shaderChainSetPath(""); CHECK(shaderChainPasses() == 0);
            CHECK(!stillPictures(want, &have, config, "after a preset with feedback"));
        }
        if (stillLive) {
            uint64_t replayed = vk.interpolatedPictures;
            interpolationSetEnabled(1); CHECK(!stillShow()); CHECK(vk.interpolatedPictures > replayed);
            interpolationSetEnabled(0);
            CHECK(!stillPictures(want, &have, config, "after smoothing was on"));
        }
        testSetEnv("XG_TEST_HI_HEAP_PERCENT", "95");
        if (!vertical) { /* the expanded view lies on the rows a trim would take */
            gvkPrepareWideCapture(gvkHiWideWidth(), WIDE_SLOT_Y + WIDE_SLOT_H, 320, 224);
            CHECK(gvkHiWideHeight() >= VRAM_H + 256);
            gvkHiTrimWide(VRAM_H); CHECK(gvkHiWideHeight() == VRAM_H);
            CHECK(!stillPictures(want, &have, config, "after the wide rows were trimmed"));
        }
        if (stillLive) interpolationSetEnabled(1); /* its workspace moves the canvas, which then stays there */
        testSetEnv("XG_TEST_INTERPOLATION_SPILL", "1");
        stillDraw(); CHECK(shot(stillVblank)); stillVblank += 2;
        testSetEnv("XG_TEST_INTERPOLATION_SPILL", "0");
        if (stillLive) interpolationSetEnabled(0);
        CHECK(gvkHiWideSystem());
        CHECK(!stillPictures(want, &have, config, "with the wide canvas in system memory"));
        CHECK(gvkHiWideSystem());
        testSetEnv("XG_TEST_HI_HEAP_PERCENT", savedFill);
        interpolationSetEnabled(0); hiresSetSceneMsaa(0); hiresSetSceneMsaaExact(0);
        CHECK(gvkHiConfigure(0, HIRES_COLOR_TRUE) == 0);
    }
    SDL_free(savedFill); free(want); free(filtered);
    CHECK(!stillFreeCamera(window));
    hiresSetPrecision(precision); hiresSetColor(color);
    CHECK(!stillWrong);
    return 0;
}

int main(int argc, char** argv) {
    SDL_setenv_unsafe("XG_SPEEDUP", "1", 1);
    if (argc != 2) return 1;
    snprintf(directory, sizeof(directory), "%s", argv[1]);
    testSetEnv("XG_SETTINGS", "none"); testSetEnv("XG_INTERPOLATION", "0"); testSetEnv("XG_DUMP_PRESENT", directory);
    testSetEnv("XG_DUMP_RANGE", "0-99999"); testSetEnv("XG_ASPECT", "1:1");
    testSetEnv("XG_SCALE", "fit"); testSetEnv("XG_PRESENT_FILTER", "nearest");
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    SDL_Window* w = SDL_CreateWindow("interpolationgputest", 320, 224, SDL_WINDOW_HIDDEN);
    CHECK(w && gpuInit(w)); gpuVBlank();
    int failed = run();
    if (!failed) { display.y = 256; failed = run(); }
    if (!failed) {
        hiresSetUpscale(2); hiresSetPrecision(0); hiresSetColor(HIRES_COLOR_DITHER_1X);
        CHECK(gvkHiConfigure(2, HIRES_COLOR_DITHER_1X) == 2);
        display.y = 0; failed = run();
    }
    if (!failed) failed = splitReplay();
    if (!failed) failed = pauseReplay();
    if (!failed) { flip = 1; failed = run(); }
    if (!failed) { flip = 0; display.y = 0; failed = enteringGround(); flip = 1; }
    if (!failed) failed = resources();
    if (!failed) failed = dirtyCacheFootprint();
    if (!failed) failed = nativeWordSamples();
    if (!failed) failed = windows();
    if (!failed) failed = identities();
    if (!failed) failed = placements();
    if (!failed) failed = filters();
    if (!failed) failed = replacements();
    if (!failed) failed = preShaderReplay();
    if (!failed) failed = presets();
    if (!failed) failed = captions();
    if (!failed) failed = textureAliases();
    if (!failed) failed = encodingPressure();
    if (!failed) failed = partialQuads();
    if (!failed) failed = expandedModes(w);
    if (!failed) failed = projectedHudReplay(w);
    if (!failed) failed = allocationPressure(w);
    if (!failed) failed = scratchGrowth();
    if (!failed) failed = sceneRasterReplay(w);
    if (!failed) failed = sceneMsaaReplay();
    if (!failed) failed = sceneAnisoReplay();
    if (!failed) failed = fullPackReplay();
    if (!failed) failed = wideLineReplay();
    if (!failed) failed = roomBetween(w);
    if (!failed) failed = stillScene(w);
    free(picture); gpuShutdown(); SDL_DestroyWindow(w); SDL_Quit();
    if (!failed) printf("Interpolation GPU: %d checks passed\n", checks);
    return failed;
}
