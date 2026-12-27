/* Exact ordered writes versus individually serialized hardware draws. The
 * reference does not use lists, sorting or compute. Include raw mask and
 * display coverage bits in every comparison. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "gpu/vk_internal.h"
#include "gpu/ordered.h"
#include "gpu/shaders/prompt.glsl"
#include "test/env.h"
static int checks,compact,background;
#include "test/check.h"
#define SIDE 40
#define ORIGIN 16

/* Exercise the same packed words the tile shaders use, including every
 * pair of keyboard characters and every fallback controller glyph. */
static int promptTable(void) {
    static uint32_t words[PROMPT_WORDS];
    promptBuildTable(words);
    for (uint32_t id = 0; id < 65536; ++id) {
        for (uint32_t y = 0; y < 12; ++y) {
            for (uint32_t x = 0; x < 12; ++x) {
                uint32_t i = promptTileIndex(id, x, y);
                CHECK(i / 2u < PROMPT_WORDS);
                CHECK(((words[i / 2u] >> (16u * (i & 1u))) & 65535u) == promptTexel(id, x, y));
            }
        }
    }
    return 0;
}

/* Pixel equality alone misses an invalid viewport when the driver clips
 * the draw anyway. Observe both commands even without validation layers. */
static PFN_vkCmdSetViewport setViewport;
static PFN_vkCmdBeginRendering beginRendering;
static PFN_vkCmdBeginRendering beginTile;
static PFN_vkCmdBeginRenderPass beginRenderPass;
static int highTiles;
static float tallestViewport;
static uint32_t tallestArea;
static VKAPI_ATTR void VKAPI_CALL checkViewport(VkCommandBuffer cmd, uint32_t first, uint32_t count, const VkViewport* vp) {
    for (uint32_t i = 0; i < count; i++)
        if (fabsf(vp[i].height) > tallestViewport) tallestViewport = fabsf(vp[i].height);
    setViewport(cmd, first, count, vp);
}
static VKAPI_ATTR void VKAPI_CALL checkArea(VkCommandBuffer cmd, const VkRenderingInfo* info) {
    uint32_t bottom = (uint32_t)info->renderArea.offset.y + info->renderArea.extent.height;
    if (bottom > tallestArea) tallestArea = bottom;
    beginRendering(cmd, info);
}
static VKAPI_ATTR void VKAPI_CALL checkRenderPassArea(VkCommandBuffer cmd, const VkRenderPassBeginInfo* info,
                                                      VkSubpassContents contents) {
    uint32_t bottom = (uint32_t)info->renderArea.offset.y + info->renderArea.extent.height;
    if (bottom > tallestArea) tallestArea = bottom;
    beginRenderPass(cmd, info, contents);
}

/* A mixed device must take the fast path for supported copies, and must
 * never send a larger one to the driver's dynamic rendering commands. */
static VKAPI_ATTR void VKAPI_CALL checkTile(VkCommandBuffer cmd, const VkRenderingInfo* info) {
    VkImageView view = info->pColorAttachments[0].imageView;
    if (view == vk.hiVramView || view == vk.hiWideView) ++highTiles;
    beginTile(cmd, info);
}

static const int corner[6][2]={{0,0},{1,0},{0,1},{1,0},{1,1},{0,1}};
static void rectangle(int index,int wide,int enhanced,int scene,int serialized) {
    GpuVertex v[6]={0};HiVertex hv[6]={0};
    uint32_t mode=(uint32_t)(index%4)<<3;
    if(index%3)mode|=DRAW_SEMI;
    if(index%7==1)mode|=DRAW_DITHER;
    if(index%17==5)mode|=DRAW_SET_MASK;
    if(index%5==4)mode|=DRAW_CHECK_MASK;
    if(index%11==3)mode|=DRAW_SURFACE;
    if(index%13==4)mode|=DRAW_FRINGE;
    if(index%19==2)mode|=DRAW_FILL;
    if(index%4==2)mode|=DRAW_TEXTURED|DRAW_RAW;
    if(index%4==3)mode|=DRAW_TEXTURED;
    int left=ORIGIN+(index*7)%20,top=ORIGIN+(index*11)%20;
    for(int k=0;k<6;k++) {
        float x=(float)(left+corner[k][0]*20),y=(float)(top+corner[k][1]*20);
        v[k]=(GpuVertex){.x=x,.y=y,.u=(float)(corner[k][0]*7),.v=(float)(corner[k][1]*7),
            .r=(float)(index*43%256),.g=(float)(index*19%256),.b=(float)(index*31%256),
            .mode=mode,.tex=(uint32_t)(10|2<<7|(index%4)<<5),.clipMin=ORIGIN|ORIGIN<<16,
            .clipMax=(ORIGIN+SIDE-1)|(ORIGIN+SIDE-1)<<16,.span=UINT32_MAX};
        hv[k]=(HiVertex){.x=x+.125f,.y=y+.25f,.u=v[k].u,.v=v[k].v,
            .r=v[k].r,.g=v[k].g,.b=v[k].b,.mode=mode|DRAW_PRECISE|(scene?DRAW_SCENE_RASTER:0),.tex=v[k].tex,
            .clipMin=v[k].clipMin,.clipMax=v[k].clipMax,.uvMax=7|7<<16,
            .w=1.0f+(float)corner[k][0]/2};
    }
    if(enhanced) {
        int step = serialized ? 3 : 6;
        for (int first = 0; first < 6; first += step) {
            if (wide) gvkHiDrawWide(hv + first, step); else gvkHiDraw(hv + first, step);
            if (serialized) gvkBarrier();
        }
    }
    else {if(wide)gvkDrawWide(v,6);else gvkDraw(v,6);}
}
static int run(int on,int wide,int n,int color,int raster,int serialized,uint16_t* native,uint32_t* copy) {
    gpuSetOrderingMode(on ? GPU_ORDERING_FALLBACK : GPU_ORDERING_SPLIT);
    CHECK(gvkOrderedWrites()==(on||gvkHasInterlock()));
    hiresSetUpscale(n);hiresSetColor(color);CHECK(gvkHiConfigure(n>1?n:0,color)==(n>1?n:0));
    hiresSetSceneScale(raster);
    if (raster) CHECK(hiresSceneScaleNow() == raster);
    if(wide)gvkWideTouch(ORIGIN+SIDE);
    uint16_t zero[SIDE*SIDE]={0},tex[64];
    for(int i=0;i<64;i++)tex[i]=(uint16_t)(i%5==0?0:(i*913)&0x7fff)|((i%3==0)?0x8000:0);
    gvkUpload((VRect){640,0,647,7},tex,8);
    VRect rect={ORIGIN,ORIGIN,ORIGIN+SIDE-1,ORIGIN+SIDE-1};
    if(wide)gvkUploadWide(rect,zero,SIDE);else gvkUpload(rect,zero,SIDE);
    /* Four native-sized backing pixels, arbitrary destination high bits,
     * and 173 overdraws span several ordered groups and buffer stripes. */
    if(n>1) {
        uint16_t init[SIDE*SIDE];for(int i=0;i<SIDE*SIDE;i++)init[i]=(uint16_t)(i*39)&0x7fff;
        if(wide)gvkUploadWide(rect,init,SIDE);else {gvkUpload(rect,init,SIDE);gvkHiLoad(rect,init,SIDE,HI_LOAD_REPLICATE,0,NULL,0);}
    }
    for(int i=0;i<(compact?73:173);i++) {
        rectangle(i,wide,0,0,0);
        if(n>1)rectangle(i,wide,1,raster && i%6!=1,serialized);
        if(!on)gvkBarrier();
    }
    gvkBarrier();
    if(wide)gvkReadWide(native,ORIGIN,ORIGIN,SIDE,SIDE);else gvkReadback(rect,native,SIDE);
    if(n>1)CHECK(gvkHiRead(wide,copy,ORIGIN*n,ORIGIN*n,SIDE*n,SIDE*n));
    CHECK(gvkOrderedOverflow()==0);return 0;
}
static int planner(void) {
    const uint32_t caps[]={64,103,4096,ORDERED_CAPACITY};
    for(int count=1;count<=64;count++)for(int c=0;c<4;c++) {
        OrderedBox boxes[64];
        for(int i=0;i<count;i++)boxes[i]=(OrderedBox){i%9,i%13,50+i%29,60+i%31};
        int width=(int)(caps[c]/(unsigned)count);if(width>80)width=80;
        for(int x=0;x<80;x+=width) {
            OrderedBox col={x,0,x+width<80?x+width:80,96};
            for(int y=0;y<96;) {
                int end=orderedBandEnd(boxes,count,col,y,caps[c]);CHECK(end>y&&end<=96);
                uint64_t actual=0;
                /* Independent exhaustive count of all potential triangle
                 * fragments, including overlapping boxes. */
                for(int yy=y;yy<end;yy++)for(int xx=x;xx<col.x1;xx++)for(int i=0;i<count;i++)
                    actual+=xx>=boxes[i].x0&&xx<boxes[i].x1&&yy>=boxes[i].y0&&yy<boxes[i].y1;
                CHECK(actual<=caps[c]);CHECK((uint64_t)(col.x1-x)*(end-y)<=caps[c]);y=end;
            }
        }
    }
    float pair[6][3]={{0,0,1},{20,0,1},{0,20,1},{20,0,1},{20,20,1},{0,20,1}};
    CHECK(orderedIndependent(pair,sizeof(pair[0]),3,8));
    CHECK(orderedIndependent(pair,sizeof(pair[0]),6,8));
    pair[4][0]=2;pair[4][1]=2;CHECK(!orderedIndependent(pair,sizeof(pair[0]),6,8));
    pair[4][0]=20;pair[4][1]=20;pair[3][2]=2;CHECK(!orderedIndependent(pair,sizeof(pair[0]),6,8));
    pair[3][2]=1;pair[0][0]=NAN;CHECK(!orderedIndependent(pair,sizeof(pair[0]),6,8));
    CHECK(!orderedIndependent(pair,sizeof(pair[0]),9,8));
    float p[3][2]={{-1e30f,-1e30f},{1e30f,1e30f},{0,0}};
    OrderedBox b=orderedBounds(p,sizeof(p[0]),12,24576,6144);CHECK(b.x0==0&&b.y0==0&&b.x1==24576&&b.y1==6144);
    p[0][0]=NAN;b=orderedBounds(p,sizeof(p[0]),4,100,90);CHECK(b.x0==0&&b.y0==0&&b.x1==100&&b.y1==90);
    return 0;
}
static int rectPixels(const HiVertex* v, int count, VRect r) {
    uint16_t clear[SIDE*SIDE] = {0};
    uint32_t image[2][SIDE*SIDE*16];
    for (int wide = 0; wide < 2; ++wide) {
        if (wide) gvkWideTouch(ORIGIN+SIDE);
        for (int serial = 0; serial < 2; ++serial) {
            gpuSetOrderingMode(serial ? GPU_ORDERING_SPLIT : GPU_ORDERING_FALLBACK);
            if (wide) gvkUploadWide(r,clear,SIDE);
            else gvkHiLoad(r,clear,SIDE,HI_LOAD_REPLICATE,0,NULL,0);
            int step = serial ? 3 : count;
            for (int i = 0; i < count; i += step) {
                if (wide) gvkHiDrawWide(v+i,step);
                else gvkHiDraw(v+i,step);
                gvkBarrier();
            }
            CHECK(gvkHiRead(wide,image[serial],ORIGIN*4,ORIGIN*4,SIDE*4,SIDE*4));
        }
        CHECK(image[0][0] && image[0][0] != image[0][SIDE*4-1]);
        CHECK(!memcmp(image[0],image[1],sizeof(image[0])));
    }
    return 0;
}
/* Overlapping passes across three touching panels. Later passes read the
 * first's colour and mask. Compare the shared edges to serialized draws. */
static int rectLayers(void) {
    static const int edges[][2] = {{0,8}, {32,SIDE}, {8,32}};
    HiVertex v[90];
    uint32_t ends[HI_RECT_LAYERS];
    VRect r = {ORIGIN, ORIGIN, ORIGIN+SIDE-1, ORIGIN+SIDE-1};
    for (int i = 0; i < 15; ++i) for (int k = 0; k < 6; ++k) {
        v[6*i+k] = (HiVertex) {
            .x = ORIGIN + edges[i%3][corner[k][0]], .y = ORIGIN + SIDE*corner[k][1], .w = 1,
            .r = i < 3 ? 208 : 48, .g = 32 + 12*i, .b = i < 3 ? 104 : 8,
            .mode = i < 3 ? DRAW_SURFACE | (i == 1 ? DRAW_SET_MASK : 0) :
                    DRAW_SEMI | ((i/3 % 2 ? 2u : 0u) << DRAW_SEMI_SHIFT) | DRAW_CHECK_MASK,
            .clipMin = ORIGIN | ORIGIN << 16, .clipMax = r.x1 | r.y1 << 16
        };
    }
    CHECK(hiRectLayers(v,18,ends) == 1 && ends[0] == 18);
    CHECK(hiRectLayers(v,36,ends) == 2 && ends[0] == 18 && ends[1] == 36);
    CHECK(hiRectLayers(v,42,ends) == 3 && ends[2] == 42);
    CHECK(hiRectLayers(v,90,ends) == 5);
    for (int i = 0; i < 5; ++i) CHECK(ends[i] == 18u * (i+1));
    HiVertex stack[6*(HI_RECT_LAYERS+1)];
    for (int i = 0; i <= HI_RECT_LAYERS; ++i) memcpy(stack+6*i,v,6*sizeof(*v));
    CHECK(hiRectLayers(stack,6*HI_RECT_LAYERS,ends) == HI_RECT_LAYERS);
    CHECK(!hiRectLayers(stack,6*(HI_RECT_LAYERS+1),ends));
    CHECK(!hiRectLayers(v,15,ends));
    CHECK(!hiRectLayers(v,3*ORDERED_TRIANGLES+6,ends));
    HiVertex save = v[7];
    v[7].w = 2; CHECK(!hiRectLayers(v,18,ends)); v[7] = save;
    v[7].x = NAN; CHECK(!hiRectLayers(v,18,ends)); v[7] = save;
    v[7] = v[6]; CHECK(!hiRectLayers(v,18,ends)); v[7] = save;
    v[7].rasterShift = 1; CHECK(!hiRectLayers(v,18,ends)); v[7] = save;
    for (int k = 0; k < 6; ++k) v[k].x += .5f;
    CHECK(!hiRectLayers(v,18,ends));
    for (int k = 0; k < 6; ++k) v[k].x -= .5f;

    hiresSetUpscale(4);
    CHECK(gvkHiConfigure(4, HIRES_COLOR_RAW) == 4);
    CHECK(rectPixels(v,36,r) == 0);

    /* Extend the left and top panels through the viewport edges. The
     * visible portion must still agree with clipping each triangle. */
    for (int i = 0; i < 90; ++i) {
        if (v[i].x == ORIGIN) v[i].x = -8;
        if (v[i].y == ORIGIN) v[i].y = -4;
    }
    CHECK(hiRectLayers(v,90,ends) == 5 && ends[4] == 90);
    CHECK(rectPixels(v,90,r) == 0);
    /* Culling can remove one half of the next layer's left panel.
     * Keep the neighbouring panels together, but never overlap the base. */
    HiVertex clipped[33];
    memcpy(clipped, v, 18 * sizeof(*v));
    memcpy(clipped + 18, v + 21, 15 * sizeof(*v));
    for (int i = 18; i < 21; ++i) clipped[i].mode |= DRAW_TEXTURED;
    CHECK(hiRectLayers(clipped, 33, ends) == 2 && ends[0] == 18 && ends[1] == 33);
    CHECK(rectPixels(clipped, 33, r) == 0);
    clipped[19].x = NAN;
    CHECK(!hiRectLayers(clipped, 33, ends));
    /* An invalid last rectangle rejects the entire plan. */
    for (int k = 84; k < 90; ++k) if (v[k].y < 0) v[k].y = -WIDE_H - 1;
    CHECK(!hiRectLayers(v,90,ends));
    return 0;
}
/* A picture's hash (FNV-1a over its words): clipped() names both of its pictures, so that a device where the
 * two differ (RADV, Adreno 650: xg-an3z) can be set beside one where they do not. */
static uint32_t pictureHash(const uint32_t* p, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}
static int clipped(void) {
    hiresSetUpscale(2);CHECK(gvkHiConfigure(2,HIRES_COLOR_RAW)==2);
    uint32_t a[SIDE*SIDE*4],b[SIDE*SIDE*4];uint16_t clear[SIDE*SIDE]={0};
    VRect r={ORIGIN,ORIGIN,ORIGIN+SIDE-1,ORIGIN+SIDE-1};
    for(int on=0;on<2;on++) {
        gpuSetOrderingMode(on ? GPU_ORDERING_FALLBACK : GPU_ORDERING_SPLIT);
        gvkUpload(r,clear,SIDE);gvkHiLoad(r,clear,SIDE,HI_LOAD_REPLICATE,0,NULL,0);
        HiVertex v[9]={0};
        for(int t=0;t<3;t++)for(int k=0;k<3;k++)v[t*3+k]=(HiVertex){
            .x=(float)(ORIGIN+8+(k==1?8:0)),.y=(float)(ORIGIN+8+(k==2?8:0)),
            .r=(float)(t*70+40),.g=90,.b=144,.w=t==1&&k==2?-1:1,
            .mode=DRAW_SEMI|DRAW_PRECISE,.clipMin=ORIGIN|ORIGIN<<16,
            .clipMax=(ORIGIN+SIDE-1)|(ORIGIN+SIDE-1)<<16};
        if(on)gvkHiDraw(v,9);else for(int t=0;t<3;t++){gvkHiDraw(v+t*3,3);gvkBarrier();}
        CHECK(gvkHiRead(0,on?b:a,ORIGIN*2,ORIGIN*2,SIDE*2,SIDE*2));
    }
    size_t n = sizeof(a) / sizeof(*a), differ = 0, first = n;
    for (size_t i = 0; i < n; i++)
        if (a[i] != b[i] && differ++ == 0) first = i;
    printf("clipped: split %08x, ordered %08x", pictureHash(a, n), pictureHash(b, n));
    if (differ) printf(": %zu of %zu pixels differ, the first at (%zu,%zu): %08x split, %08x ordered", differ, n,
                       first % (SIDE * 2), first / (SIDE * 2), a[first], b[first]);
    printf("\n");
    CHECK(!memcmp(a,b,sizeof(a)));CHECK(!gvkOrderedOverflow());return 0;
}
static int hdrEmissivePixels(void) {
    hiresSetUpscale(2);
    CHECK(gvkHiConfigure(2, HIRES_COLOR_RAW) == 2);
    uint16_t clear[SIDE * SIDE] = {0};
    VRect rect = {ORIGIN, ORIGIN, ORIGIN + SIDE - 1, ORIGIN + SIDE - 1};
    const int at = (ORIGIN + 9) * 2;
    HiVertex draw[6] = {0};
    for (int i = 0; i < 6; i++) {
        draw[i] = (HiVertex){.x = ORIGIN + 8 + (i % 3 == 1 ? 8 : 0),
                             .y = ORIGIN + 8 + (i % 3 == 2 ? 8 : 0),
                             .r = 255, .g = 255, .b = 255, .w = 1,
                             .clipMax = 1023u | (511u << 16)};
    }
    for (int ordered = 0; ordered < 2; ordered++) {
        gpuSetOrderingMode(ordered ? GPU_ORDERING_FALLBACK : GPU_ORDERING_SPLIT);
        gvkUpload(rect, clear, SIDE);
        gvkHiLoad(rect, clear, SIDE, HI_LOAD_REPLICATE, 0, NULL, 0);
        for (int i = 0; i < 6; i++)
            draw[i].mode = DRAW_HDR_EMISSION | DRAW_SEMI | (1u << DRAW_SEMI_SHIFT);
        if (ordered) gvkHiDraw(draw, 6);
        else {
            gvkHiDraw(draw, 3);
            gvkBarrier();
            gvkHiDraw(draw + 3, 3);
        }
        uint32_t pixel = 0;
        CHECK(gvkHiRead(0, &pixel, at, at, 1, 1));
        CHECK(pixel == ((63u << 26) | 0xFFFFFFu));
        for (int i = 0; i < 6; i++) draw[i].mode = 0; /* an opaque white overlay */
        gvkHiDraw(draw, 3);
        CHECK(gvkHiRead(0, &pixel, at, at, 1, 1));
        CHECK(pixel == 0xFFFFFFu);
    }
    return 0;
}

static int msaaAcrossGroups(void) {
    gpuSetOrderingMode(GPU_ORDERING_FALLBACK);
    hiresSetUpscale(4);
    CHECK(gvkHiConfigure(4, HIRES_COLOR_RAW) == 4);
    uint16_t clear[SIDE * SIDE] = {0};
    HiVertex faces[9] = {0};
    const int xy[6][2] = {{32, 32}, {40, 32}, {32, 40}, {40, 32}, {40, 40}, {32, 40}};
    for (int i = 0; i < 6; ++i) {
        faces[i] = (HiVertex){.x = xy[i][0], .y = xy[i][1], .w = 1, .clipMin = 16u | (16u << 16),
            .clipMax = 55u | (55u << 16), .mode = DRAW_PRECISE | DRAW_SCENE_RASTER | DRAW_SURFACE};
        if (i < 3) {
            faces[i].r = 240;
            faces[i].mode |= DRAW_SET_MASK;
        } else {
            faces[i].g = 120;
            faces[i].mode |= DRAW_SEMI | DRAW_CHECK_MASK | (1u << DRAW_SEMI_SHIFT);
            faces[i + 3] = faces[i];
            faces[i + 3].x = faces[i - 3].x;
            faces[i + 3].y = faces[i - 3].y;
        }
    }
    for (int samples = 2; samples <= 4; samples *= 2) {
        if (!hiresSceneMsaaSupported(samples)) continue;
        /* Asked for alone, a device on the lists smooths the scene's edges in its direct passes
         * and takes no samples (hires.c hiresSceneEdgesNow); these runs are the samples'. */
        hiresSetSceneMsaaExact(0);
        hiresSetSceneMsaa(samples);
        CHECK(hiresSceneEdgesNow() == gvkSceneEdges());
        CHECK(hiresSceneMsaaNow() == (gvkSceneEdges() ? 0 : samples));
        hiresSetSceneMsaaExact(1);
        CHECK(!hiresSceneEdgesNow());
        CHECK(hiresSceneMsaaNow() == samples);
        for (int raster = 3; raster <= 4; ++raster) for (int wide = 0; wide <= 1; ++wide) {
            hiresSetSceneScale(raster);
            /* The narrow full-width clip places the diagonal on a scratch
             * band boundary as well as separating its two draws by a list. */
            int y = samples == 4 ? 60 : 92;
            VRect area = {16, 16 + y, 55, 55 + y};
            uint32_t pixels[2][48 * 48];
            for (int padded = 0; padded < 2; ++padded) {
                HiVertex run[(ORDERED_TRIANGLES + 2) * 3];
                memcpy(run, faces, sizeof(HiVertex) * 3);
                int last = padded ? ORDERED_TRIANGLES * 3 : 3;
                for (int i = 3; i < last; ++i) {
                    run[i] = faces[i % 3];
                    run[i].x -= 15;
                    run[i].y -= 15;
                }
                memcpy(run + last, faces + 3, sizeof(HiVertex) * 6);
                for (int i = 0; i < last + 6; ++i) {
                    run[i].y += y;
                    run[i].clipMin = 0;
                    run[i].clipMax = 1023u | (511u << 16);
                }
                if (wide) {
                    gvkUploadWide(area, clear, SIDE);
                    gvkHiDrawWide(run, last + 6);
                } else {
                    gvkHiLoad(area, clear, SIDE, HI_LOAD_REPLICATE, 0, NULL, 0);
                    gvkHiDraw(run, last + 6);
                }
                CHECK(gvkHiRead(wide, pixels[padded], 30 * 4, (30 + y) * 4, 48, 48));
            }
            CHECK(!memcmp(pixels[0], pixels[1], sizeof(pixels[0])));
            uint32_t edge = pixels[0][24 * 48 + 24];
            CHECK((edge & 0xFFFFFFu) == 0x003C78u);
            CHECK(!gvkOrderedOverflow());
        }
    }
    hiresSetSceneMsaa(0);
    hiresSetSceneMsaaExact(0);
    hiresSetSceneScale(0);
    return 0;
}

/* Direct passes (vk.c hiDirectRun): runs of opaque faces, fills and seam
 * strips long enough to leave the lists, against the same triangles one at a
 * time on split batches. The faces overlap each other and the strips; strips
 * overlap each other over covered pixels and over bare ones; a fill follows
 * strips (it starts a new segment) and strips follow a fill; blended,
 * mask-checked and plain triangles between the runs keep their places; some
 * triangles are clipped to part of the area, which no fill is. Then the few
 * cases where the order of a fill and a strip decides a pixel, each on bare
 * pixels of its own (directOrderTriangles): the mixed run's faces cover
 * nearly every pixel, where a strip writes nothing either way. */
static uint32_t directHash(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
    return x;
}
static int directTriangles(HiVertex* out, int index) {
    int kind = index % 29 == 0 || index % 58 == 41 ? 2 : index % 29 == 13 ? 3 : index % 29 == 21 ? 4 :
               index % 29 == 27 ? 5 : index % 3 == 2 ? 1 : 0;
    uint32_t mode = DRAW_PRECISE;
    if (kind == 0 || kind == 1 || kind == 4) mode |= DRAW_SURFACE;
    if (kind == 1) mode |= DRAW_FRINGE;
    if (kind == 2) mode = DRAW_FILL;
    if (kind == 3) mode |= DRAW_SEMI | (uint32_t)(index % 4) << DRAW_SEMI_SHIFT | (index % 2 ? DRAW_SURFACE : 0);
    if (kind == 4) mode |= DRAW_CHECK_MASK;
    if (kind != 2) {
        if (index % 5 == 0) mode |= DRAW_SET_MASK;
        if (index % 7 == 1) mode |= DRAW_DITHER;
        if (index % 4 == 2) mode |= DRAW_TEXTURED | DRAW_RAW;
        if (index % 4 == 3) mode |= DRAW_TEXTURED;
    }
    /* One in eleven is clipped to the area's left part, the rest to all of it. */
    uint32_t clipMax = (uint32_t)(ORIGIN + (index % 11 == 5 ? 23 : SIDE - 1)) | (uint32_t)(ORIGIN + SIDE - 1) << 16;
    int count = kind == 2 ? 6 : 3;
    for (int k = 0; k < count; k++) {
        uint32_t h = directHash((uint32_t)index * 8u + (uint32_t)(kind == 2 ? 0 : k));
        float x, y;
        if (kind == 2) { /* a rectangle's two triangles, past the area's edge on one side */
            int left = (int)(h % 24) - 4, top = (int)((h >> 8) % 24) - 4;
            x = (float)(ORIGIN + left + corner[k][0] * (10 + (int)((h >> 16) % 14)));
            y = (float)(ORIGIN + top + corner[k][1] * (10 + (int)((h >> 20) % 14)));
        } else {
            x = (float)ORIGIN + (float)(h % 320) / 8.0f;
            y = (float)ORIGIN + (float)((h >> 9) % 320) / 8.0f;
        }
        out[k] = (HiVertex){.x = x, .y = y, .u = (float)(h >> 18 & 7), .v = (float)(h >> 21 & 7),
            .r = (float)(index * 43 % 256), .g = (float)(index * 19 % 256), .b = (float)(index * 31 % 256),
            .mode = mode, .tex = (uint32_t)(10 | 2 << 7 | (index % 4) << 5), .clipMin = ORIGIN | ORIGIN << 16,
            .clipMax = clipMax, .uvMax = 7 | 7 << 16, .w = kind == 2 ? 1.0f : 1.0f + (float)(h >> 24 & 3) / 4};
    }
    return count;
}
/* fill, strip, face | fill, face, strip, strip, face: two segments.
 *   - the first strip fills bare pixels of the first fill, and the second fill replaces them
 *     (in one segment the strip would come back over that fill);
 *   - a strip fills the second fill's bare pixels; the strip after it loses where they overlap;
 *   - the last face replaces part of both. */
static int directOrderTriangles(HiVertex* out, int index) {
    static const struct { int kind; float xy[6][2]; uint8_t rgb[3]; } list[8] = {
        {2, {{0, 0}, {40, 0}, {0, 40}, {40, 0}, {40, 40}, {0, 40}}, {16, 16, 16}},
        {1, {{2, 2}, {18, 2}, {2, 30}}, {248, 0, 0}},
        {0, {{30, 2}, {38, 2}, {30, 10}}, {248, 248, 248}},
        {2, {{0, 0}, {20, 0}, {0, 40}, {20, 0}, {20, 40}, {0, 40}}, {0, 0, 248}},
        {0, {{31, 3}, {38.5f, 3}, {31, 9.5f}}, {128, 128, 0}},
        {1, {{22, 20}, {38, 20}, {22, 38}}, {0, 248, 0}},
        {1, {{24, 22}, {38, 36}, {24, 36}}, {248, 248, 0}},
        {0, {{30, 28}, {38, 28}, {30, 38}}, {0, 248, 248}},
    };
    int count = list[index].kind == 2 ? 6 : 3;
    uint32_t mode = list[index].kind == 2 ? DRAW_FILL : DRAW_PRECISE | DRAW_SURFACE | (list[index].kind == 1 ? DRAW_FRINGE : 0);
    for (int k = 0; k < count; k++)
        out[k] = (HiVertex){.x = ORIGIN + list[index].xy[k][0], .y = ORIGIN + list[index].xy[k][1],
            .r = list[index].rgb[0], .g = list[index].rgb[1], .b = list[index].rgb[2], .mode = mode, .w = 1,
            .clipMin = ORIGIN | ORIGIN << 16, .clipMax = (ORIGIN + SIDE - 1) | (ORIGIN + SIDE - 1) << 16};
    return count;
}
static int direct(int (*triangles)(HiVertex* out, int index), int primitives, int passes) {
    enum { PRIMITIVES = 232 };
    static HiVertex batch[PRIMITIVES * 6];
    CHECK(primitives <= PRIMITIVES);
    const int scales[] = {2, 5};
    uint64_t before = gvkDirectPasses();
    for (int wide = 0; wide < 2; wide++) for (int si = 0; si < 2; si++) for (int color = 0; color < 4; color += compact ? 3 : 1) {
        int n = scales[si];
        size_t size = (size_t)SIDE * SIDE * n * n * 4;
        uint32_t* copy[2] = {malloc(size), malloc(size)};
        CHECK(copy[0] && copy[1]);
        for (int on = 0; on < 2; on++) {
            gpuSetOrderingMode(on ? GPU_ORDERING_FALLBACK : GPU_ORDERING_SPLIT);
            hiresSetUpscale(n); hiresSetColor(color); CHECK(gvkHiConfigure(n, color) == n);
            if (wide) gvkWideTouch(ORIGIN + SIDE);
            uint16_t tex[64], init[SIDE * SIDE];
            for (int i = 0; i < 64; i++) tex[i] = (uint16_t)(i % 5 == 0 ? 0 : (i * 913) & 0x7fff) | ((i % 3 == 0) ? 0x8000 : 0);
            gvkUpload((VRect){640, 0, 647, 7}, tex, 8);
            for (int i = 0; i < SIDE * SIDE; i++) init[i] = (uint16_t)(i * 39) & 0x7fff;
            VRect rect = {ORIGIN, ORIGIN, ORIGIN + SIDE - 1, ORIGIN + SIDE - 1};
            if (wide) gvkUploadWide(rect, init, SIDE);
            else { gvkUpload(rect, init, SIDE); gvkHiLoad(rect, init, SIDE, HI_LOAD_REPLICATE, 0, NULL, 0); }
            int total = 0;
            for (int i = 0; i < primitives; i++) {
                int count = triangles(batch + total, i);
                if (!on) for (int first = 0; first < count; first += 3) {
                    if (wide) gvkHiDrawWide(batch + total + first, 3); else gvkHiDraw(batch + total + first, 3);
                    gvkBarrier();
                }
                total += count;
            }
            if (on) { if (wide) gvkHiDrawWide(batch, total); else gvkHiDraw(batch, total); }
            gvkBarrier();
            CHECK(gvkHiRead(wide, copy[on], ORIGIN * n, ORIGIN * n, SIDE * n, SIDE * n));
        }
        if (memcmp(copy[0], copy[1], size)) for (size_t i = 0; i < size / 4; i++) if (copy[0][i] != copy[1][i]) {
            fprintf(stderr, "direct mismatch wide%d n%d colour%d at %zu,%zu: %08x serialized, %08x in one batch\n", wide, n, color,
                    i % (size_t)(SIDE * n), i / (size_t)(SIDE * n), copy[0][i], copy[1][i]);
            break;
        }
        CHECK(memcmp(copy[0], copy[1], size) == 0);
        free(copy[0]); free(copy[1]);
    }
    CHECK(!gvkOrderedOverflow());
    /* A lists device can refuse the optional direct pipelines. In that case
     * the same pixels must come from the lists alone. A tile device has its
     * own passes. */
    if (gpuOrderingStatus() == GPU_ORDERING_COMPUTE) {
        if (vk.direct.state < 0) {
            CHECK(gvkDirectPasses() == before);
            printf("direct passes unavailable: checked ordered lists against serialized draws\n");
        } else {
            CHECK(gvkDirectPasses() >= before + (uint64_t)passes);
        }
    }
    return 0;
}

/* What a device may lack, forced (each read as the device is made, or as the
 * copy's images are): with a small list arena (XG_ORDERED_TEST_CAPACITY: more
 * bands and groups per batch), and with the copy's images in system memory
 * (XG_TEST_NATIVE_IMAGE_SYSTEM: device memory short), the lists still draw
 * what serialized draws do; without the fallback at all (XG_ORDERED_TEST_FAIL:
 * no compute queue, or no room for the lists) it is unavailable, said so, and
 * the split batches draw the same again. */
static int start(void) {
    CHECK(gpuInit(NULL));
    /* A headless start normally compiles synchronously. In the worker test,
     * request the pending mode immediately to exercise the join and handoff
     * before running the same pixel and fallback checks. */
    if (background) gvkSetOrderingMode(gpuOrderingMode());
    gpuVBlank();
    return 0;
}
static int restart(const char* name,const char* value) {
    gpuShutdown();CHECK(testSetEnv(name,value)==0);CHECK(start()==0);return 0;
}
static int pressure(void) {
    enum { N = 2 };
    size_t size=(size_t)SIDE*SIDE*N*N*4;
    uint16_t native[2][SIDE*SIDE],other[SIDE*SIDE];
    uint32_t* copy[2]={malloc(size),malloc(size)};uint32_t* check=malloc(size);
    CHECK(copy[0]&&copy[1]&&check);
    /* Exercise both recording policies on the same pixels, independently
     * of the device default. The small arena forces repeated submissions. */
    CHECK(testSetEnv("XG_VK_RETAIN_COMMANDS","1")==0);
    CHECK(restart("XG_ORDERED_TEST_CAPACITY","103")==0);
    for(int wide=0;wide<2;wide++) {
        CHECK(run(0,wide,N,0,0,0,native[wide],copy[wide])==0);
        CHECK(run(1,wide,N,0,0,0,other,check)==0);
        CHECK(!memcmp(native[wide],other,sizeof(other)));CHECK(!memcmp(copy[wide],check,size));
    }
    if (!tileAny() && !vk.safeLevel) {
        CHECK(vk.retained && vk.peakPasses > 0);
        for (int i=0; i<FRAMES; i++) {
            CHECK(vk.frames[i].cmd && vk.frames[i].cmd != vk.retained);
            for (int j=0; j<i; j++) CHECK(vk.frames[i].cmd != vk.frames[j].cmd);
        }
    } else {
        CHECK(!vk.retained);
    }
    CHECK(testSetEnv("XG_VK_RETAIN_COMMANDS","0")==0);
    CHECK(testSetEnv("XG_ORDERED_TEST_CAPACITY","0")==0);
    if (vk.frameBlock || vk.targetBlock) {
        if (vk.frameBlock) CHECK(vk.readback.map && !vk.readback.memory);
        if (vk.targetBlock) CHECK(!vk.vramMemory && !vk.wideMemory && !vk.scratchMemory && !vk.dummy32Memory);
        /* Refuse each block after binding. The retry needs individually
         * owned images and buffers, a mapped readback and the same output. */
        CHECK(restart("XG_VK_FAIL","frameblock")==0);
        CHECK(!vk.frameBlock && !vk.targetBlock && vk.readback.memory && vk.readback.map);
        CHECK(vk.vramMemory && vk.wideMemory && vk.scratchMemory && vk.dummy32Memory);
        for (int i=0; i<FRAMES; i++) {
            FrameCtx* f=&vk.frames[i];
            CHECK(f->vertices.memory && f->staging.memory && f->spans.memory);
        }
        for(int wide=0;wide<2;wide++) {
            CHECK(run(1,wide,N,0,0,0,other,check)==0);
            CHECK(!memcmp(native[wide],other,sizeof(other)));CHECK(!memcmp(copy[wide],check,size));
        }
        CHECK(testSetEnv("XG_VK_FAIL","")==0);
    }
    CHECK(restart("XG_TEST_NATIVE_IMAGE_SYSTEM","1")==0);
    CHECK(!vk.retained && !vk.peakPasses);
    for(int wide=0;wide<2;wide++) {
        CHECK(run(1,wide,N,0,0,0,other,check)==0);
        CHECK(!memcmp(native[wide],other,sizeof(other)));CHECK(!memcmp(copy[wide],check,size));
    }
    CHECK(testSetEnv("XG_TEST_NATIVE_IMAGE_SYSTEM","0")==0);
    CHECK(restart("XG_ORDERED_TEST_FAIL","1")==0);
    gpuSetOrderingMode(GPU_ORDERING_FALLBACK);
    CHECK(!gvkOrderedWrites());CHECK(gpuOrderingStatus()==GPU_ORDERING_FALLBACK_UNAVAILABLE);
    for(int wide=0;wide<2;wide++) {
        CHECK(run(0,wide,N,0,0,0,other,check)==0);
        CHECK(!memcmp(native[wide],other,sizeof(other)));CHECK(!memcmp(copy[wide],check,size));
    }
    CHECK(restart("XG_ORDERED_TEST_FAIL","0")==0);
    gpuSetOrderingMode(GPU_ORDERING_AUTO);
    free(copy[0]);free(copy[1]);free(check);return 0;
}

int main(int argc,char** argv) {
    for (int i=1; i<argc; ++i) {
        if (!strcmp(argv[i],"--compact")) compact=1;
        if (!strcmp(argv[i],"--background")) background=1;
    }
    CHECK(promptTable() == 0);
    CHECK(planner()==0);
    testSetEnv("XG_SETTINGS","none");testSetEnv("XG_VK_NO_INTERLOCK","1");
    if (background) CHECK(testSetEnv("XG_VK_BACKGROUND_BUILD","1")==0);
#ifndef __ANDROID__ /* from a shell on the device there is no activity for SDL to start with */
    CHECK(SDL_Init(SDL_INIT_VIDEO));
#endif
    CHECK(start()==0);CHECK(!gvkHasInterlock());
    CHECK(gpuOrderingMode() == GPU_ORDERING_AUTO);
    GpuOrderingStatus automatic = gpuOrderingStatus();
    CHECK(automatic == GPU_ORDERING_TILE || automatic == GPU_ORDERING_TILE_AND_COMPUTE || automatic == GPU_ORDERING_COMPUTE);
    uint16_t a[SIDE*SIDE],b[SIDE*SIDE];
    const int scales[]={1,2,4,12};
    setViewport = vkCmdSetViewport;
    beginRendering = vkCmdBeginRendering;
    beginRenderPass = vkCmdBeginRenderPass;
    vkCmdSetViewport = checkViewport;
    vkCmdBeginRendering = checkArea;
    vkCmdBeginRenderPass = checkRenderPassArea;
    if (vk.tileMaxScale) {
        CHECK(automatic == GPU_ORDERING_TILE_AND_COMPUTE || automatic == GPU_ORDERING_COMPUTE);
        beginTile = vk.tileBegin;
        vk.tileBegin = checkTile;
    }
    /* The backend grows the wide canvas to the touched area. A 40x40
     * comparison does not require a full WIDE_H*n image, even at 12x. */
    for(int wide=0;wide<2;wide++)for(int si=0;si<(compact?3:4);si++)for(int color=0;color<4;color++) {
        int n=scales[si];
        size_t size=(size_t)SIDE*SIDE*n*n*4;
        uint32_t* ha=malloc(size),*hb=malloc(size);CHECK(ha&&hb);
        CHECK(run(0,wide,n,color,0,0,a,ha)==0);
        highTiles = 0;
        CHECK(run(1,wide,n,color,0,0,b,hb)==0);
        if (vk.tileMaxScale && n > 1 && (wide ? vk.tileHiWideDraw : vk.tileHiDraw))
            CHECK((highTiles > 0) == (n <= vk.tileMaxScale));
        CHECK(memcmp(a,b,sizeof(a))==0);
        if(n>1) {
            if(memcmp(ha,hb,size))for(size_t i=0;i<size/4;i++)if(ha[i]!=hb[i]) {fprintf(stderr,"ordered mismatch wide%d n%d colour%d at %zu: %08x/%08x\n",wide,n,color,i,ha[i],hb[i]);break;}
            CHECK(memcmp(ha,hb,size)==0);
        }
        free(ha);free(hb);
    }
    vkCmdSetViewport = setViewport;
    vkCmdBeginRendering = beginRendering;
    vkCmdBeginRenderPass = beginRenderPass;
    if (vk.tileMaxScale) vk.tileBegin = beginTile;
    CHECK(tallestViewport > 0 && tallestViewport <= vk.limits.maxViewportDimensions[1]);
    CHECK(tallestArea > 0 && tallestArea <= vk.limits.maxFramebufferHeight);
    /* Compare bounded coarse lists against a triangle at a time at a 3:4
     * ratio. Alternate in full-resolution draws with masks and dither. */
    for (int wide = 0; wide < 2; ++wide) for (int color = 0; color < 4; ++color) {
        uint32_t* reference = malloc(SIDE * SIDE * 16 * sizeof(*reference));
        uint32_t* resolved = malloc(SIDE * SIDE * 16 * sizeof(*resolved));
        CHECK(reference && resolved);
        CHECK(run(1,wide,4,color,3,1,a,reference)==0);
        CHECK(run(1,wide,4,color,3,0,b,resolved)==0);
        CHECK(memcmp(a,b,sizeof(a))==0);
        CHECK(memcmp(reference,resolved,SIDE*SIDE*16*sizeof(*reference))==0);
        free(reference);
        free(resolved);
    }
    hiresSetSceneScale(0);
    CHECK(rectLayers()==0);
    CHECK(clipped()==0);
    CHECK(direct(directTriangles, 232, 64) == 0);
    CHECK(direct(directOrderTriangles, 8, 8) == 0);
    CHECK(hdrEmissivePixels() == 0);
    CHECK(msaaAcrossGroups() == 0);
    gpuSetOrderingMode(GPU_ORDERING_SPLIT);
    CHECK(!gvkOrderedWrites());
    CHECK(gpuOrderingStatus() == GPU_ORDERING_SPLIT_ACTIVE);
    gpuSetOrderingMode(GPU_ORDERING_AUTO);
    CHECK(gvkOrderedWrites());
    CHECK(gpuOrderingStatus() == automatic);
    CHECK(!gvkOrderedOverflow());
    CHECK(pressure()==0);
    if (background) {
        /* Close while compiling, without ever enabling the ordered passes. */
        gpuShutdown();
        CHECK(gpuInit(NULL));
    }
    gpuShutdown();SDL_Quit();printf("orderedgputest: %d checks passed\n",checks);return 0;
}
