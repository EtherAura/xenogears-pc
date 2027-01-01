/* File validation, live CLUTs and bounded cache lifetime without Vulkan. */
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "test/env.h"
#include "pack_fixture.h"
#include "gpu/pose_key.h"
#include "system/settings.h"
static int checks;
#define CHECK_DETAIL SDL_GetError()
#include "test/check.h"
/* gp0.c's texture cache hook (vram.c): no GP0 here. */
void gp0VramChanging(VRect r) { (void)r; }
/* No GPU-side draw is queued by this CPU texture fixture. */
void gvkUpload(VRect r,const uint16_t* src,int pitch) { (void)r;(void)src;(void)pitch; }
void gvkReadback(VRect r, uint16_t* dst, int pitch) {
    for (int y = r.y0; y <= r.y1; y++)
        memcpy(dst+(y-r.y0)*pitch,&vramShadow[y][r.x0],(size_t)(r.x1-r.x0+1)*2);
}
void gpuLog(const char* fmt, ...) {
    va_list args; va_start(args,fmt); vfprintf(stderr,fmt,args); va_end(args); fputc('\n',stderr);
}
static int rawFile(const char* path, const void* p, size_t n) {
    SDL_IOStream* io=SDL_IOFromFile(path,"wb"); if (!io) return 0;
    int ok=SDL_WriteIO(io,p,n)==n; return SDL_CloseIO(io) && ok;
}
typedef struct { const char *label, *bom, *end; } TextFormat;
static const TextFormat formats[]={
    {"LF","","\n"}, {"CRLF","","\r\n"}, {"BOM+CRLF","\xEF\xBB\xBF","\r\n"}, {"CR","","\r"}
};
/* A real first record, a blank line and a last record without a line end. */
static int textPair(const char* dir, const char* name, const TextFormat* fmt, const char* first, const char* last) {
    char path[3600], text[512]; snprintf(path,sizeof(path),"%s/%s",dir,name);
    int n=snprintf(text,sizeof(text),"%s%s%s%s%s",fmt->bom,first,fmt->end,fmt->end,last);
    return n>0 && (size_t)n<sizeof(text) && rawFile(path,text,(size_t)n);
}
/* wide.c's ordering tables drawn (the pose cache keeps the last two tables' poses): none here, the test's own count */
static unsigned testSerial;
unsigned widePoseSerial(void) { return testSerial; }
/* hw.c's vblank count (a room's first frames: the page waits); the test's own */
static uint32_t testVblank;
uint32_t hwVSyncCount(void) { return testVblank; }
/* options.c's field id (the room whose pages texturePackSample asks for); the test's own */
static int testField=-1;
int gpuTextureField(void) { return testField; }
/* A sprite pack pose: <root>/<version>/poses/<key>.pose and its index map (every index `value`). */
static int poseFiles(const char* root, uint64_t key, int w, int h, int scale, int value) {
    char path[3400], text[160];
    snprintf(path,sizeof(path),"%s/%s/poses/%016" PRIx64 ".pose",root,texturePackVersion(),key);
    int n=snprintf(text,sizeof(text),"size %d %d\nscale %d\nquad -1 -2 %d -2 -1 %d\n",w,h,scale,w-1,h-2);
    if (!rawFile(path,text,(size_t)n)) return 0;
    size_t count=(size_t)w*h*scale*scale; uint8_t* px=malloc(count*4); if (!px) return 0;
    for (size_t i=0;i<count;++i) { memset(px+i*4,value,3); px[i*4+3]=255; }
    SDL_Surface* sf=SDL_CreateSurfaceFrom(w*scale,h*scale,SDL_PIXELFORMAT_RGBA32,px,w*scale*4);
    snprintf(path,sizeof(path),"%s/%s/poses/%016" PRIx64 ".indices.png",root,texturePackVersion(),key);
    int ok=sf && SDL_SavePNG(sf,path); SDL_DestroySurface(sf); free(px); return ok;
}
/* A two-colour strip moving two native texels right inside the same bounds. */
static int stripPose(const char* root, uint64_t key, int offset) {
    if (!poseFiles(root,key,16,16,8,0)) return 0;
    uint8_t pixels[128*128*4];
    for (int y=0;y<128;y++) for (int x=0;x<128;x++) {
        int u=x-offset;
        uint8_t* p=pixels+4*(y*128+x);
        memset(p,u<0 || u>=64 ? 0 : u<32 ? 2 : 12,3);
        p[3]=255;
    }
    char path[3400];
    snprintf(path,sizeof(path),"%s/%s/poses/%016" PRIx64 ".indices.png",root,texturePackVersion(),key);
    return packPngAt(path,128,128,pixels);
}
static void waitPreloads(void) { for (int i=0;i<4000 && texturePackPreloadPending();++i) SDL_Delay(5); }
#ifdef XG_TEST_PACK_DIR
/* Both passes look for default libraries only in the test's scratch folder. */
static const char* packBase;
char* __wrap_enginePackDir(const char* name, char* out, unsigned long size) {
    snprintf(out,size,"%s/%s",packBase,name);
    return out;
}
static int defaultPackReload(void) {
    CHECK(SDL_unsetenv_unsafe("XG_TEXTURE_PACK")==0);
    CHECK(SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(),"XG_TEXTURE_PACK"));
    settingsUnset("texture_pack");
    CHECK(settingsSave() && !settingsGet("texture_pack"));
    char lib[3400]; snprintf(lib,sizeof(lib),"%s/texture-packs",packBase);
    CHECK(!SDL_GetPathInfo(lib,NULL));
    texturePackPrepare();
    CHECK(!texturePackEnabled());

    /* Install after startup, then reload in the same session. */
    DecodedTexture page={0}; page.request=(TextureRequest){0,0,0,0,0,1,1,0,0}; page.texelKey=0x51ac;
    uint8_t pixels[]={255,0,0,255, 0,255,0,255, 0,0,255,255, 255,255,255,255};
    CHECK(packDir(lib) && packPng(lib,&page,0,2,2,pixels));
    texturePackReload();
    CHECK(texturePackEnabled());
    CHECK(!texturePackChosen() && !settingsGet("texture_pack"));
    TextureSample s;
    CHECK(texturePackSample(&page,page.request,0,&s));
    CHECK(s.scale==2 && s.rgba && !memcmp(s.rgba,pixels,sizeof(pixels)));

    /* A library already there at startup stays a default across reloads. */
    texturePackShutdown(); texturePackPrepare();
    CHECK(texturePackEnabled() && !texturePackChosen());
    texturePackReload();
    CHECK(texturePackEnabled() && !texturePackChosen() && !settingsGet("texture_pack"));
    CHECK(texturePackSample(&page,page.request,0,&s) && s.scale==2);

    /* The default stays on disk while the user disables it or picks another root. */
    texturePackSetRoot("none"); texturePackReload();
    CHECK(!texturePackEnabled() && !strcmp(texturePackRoot(),"none"));
    texturePackSetRoot(packBase); texturePackReload();
    CHECK(texturePackEnabled() && texturePackChosen() && !strcmp(texturePackRoot(),packBase));
    CHECK(!texturePackSample(&page,page.request,0,&s));

    /* Disable saves "none" and Reload reads it back right away as well as on the next run. */
    texturePackSetRoot(""); texturePackReload();
    CHECK(!texturePackEnabled() && !strcmp(texturePackRoot(),"none"));
    texturePackShutdown(); texturePackPrepare(); texturePackReload();
    CHECK(!texturePackEnabled() && !strcmp(texturePackRoot(),"none"));

    /* An unusable setting still rules out the default library. */
    texturePackShutdown();
    char tooLong[3400]; memset(tooLong,'x',sizeof(tooLong)-1); tooLong[sizeof(tooLong)-1]=0;
    settingsSet("texture_pack",tooLong);
    texturePackPrepare(); texturePackReload();
    CHECK(!texturePackEnabled() && !texturePackRoot()[0]);
    return 0;
}
#endif
int main(int argc, char** argv) {
    CHECK(argc>=3); CHECK(testSetEnv("XG_SETTINGS",argv[2])==0);
#ifdef XG_TEST_PACK_DIR
    packBase=argv[1];
#endif
    if (argc<=3) CHECK(testSetEnv("XG_TEXTURE_PACK","none")==0); /* the first pass: not the default library beside the executable */
    CHECK(SDL_Init(0));
    /* no room page waits but where the room pages' checks ask for them: big replacements load in the
     * background, the original meanwhile, as these checks expect */
    settingsSet("texture_pack_room_wait_ms","0");
    if (argc>3) {
        CHECK(!strcmp(texturePackRoot(),argv[1]));
        CHECK(!strcmp(textureDumpRoot(),argv[1]));
        CHECK(texturePackEnabled()); SDL_Quit(); puts("texture pack settings reloaded"); return 0;
    }
    CHECK(!texturePackEnabled()); CHECK(packDir(argv[1]));
    texturePackSetRoot(argv[1]); CHECK(texturePackEnabled());
    int failures=0;
    char versionDir[3400]; snprintf(versionDir,sizeof(versionDir),"%s/%s",argv[1],texturePackVersion());
    for (size_t i=0;i<SDL_arraysize(formats);++i) {
        CHECK(textPair(versionDir,"pack.ini",&formats[i],"name = Procedural fixture","author = GPU tests"));
        texturePackReload();
        TexturePackStats info; texturePackStats(&info);
        EXPECTF(!strcmp(info.name,"Procedural fixture") && !strcmp(info.author,"GPU tests"),
                "%s: name '%s', author '%s'",formats[i].label,info.name,info.author);
    }
    char path[3400]; snprintf(path,sizeof(path),"%s/%s/pack.ini",argv[1],texturePackVersion());
    const char meta[]="# user pack\nname = Procedural fixture\nauthor = GPU tests\n";
    CHECK(rawFile(path,meta,sizeof(meta)-1)); texturePackReload();
    TexturePackStats stats; texturePackStats(&stats);
    CHECK(!strcmp(stats.name,"Procedural fixture") && !strcmp(stats.author,"GPU tests"));
    {   /* What else the pack holds. A reload reads the setting again: the menu's Off and On change it. */
        char glyphs[3400], movies[3400];
        CHECK(!stats.glyphs && !stats.movies);
        snprintf(glyphs,sizeof(glyphs),"%s/%s/glyphs",argv[1],texturePackVersion()); CHECK(SDL_CreateDirectory(glyphs));
        snprintf(movies,sizeof(movies),"%s/%s/movies",argv[1],texturePackVersion()); CHECK(SDL_CreateDirectory(movies));
        settingsSet("texture_pack","none"); texturePackReload(); CHECK(!texturePackEnabled());
        settingsSet("texture_pack",argv[1]); texturePackReload(); texturePackStats(&stats);
        CHECK(texturePackEnabled() && texturePackChosen() && stats.glyphs && stats.movies);
        CHECK(SDL_RemovePath(glyphs) && SDL_RemovePath(movies)); texturePackReload();
    }
    DecodedTexture d={0}; d.request=(TextureRequest){0,0,0,7,8,4,1,0,0};
    d.texelKey=123; d.paletteKey=456; d.paletteSize=16;
    d.palette[0]=31; d.palette[1]=0; d.palette[2]=0x8000; d.palette[3]=0x83e0;
    TextureSample s;
    CHECK(!texturePackSample(&d,d.request,0,&s)); texturePackStats(&stats); CHECK(stats.misses==2);
    CHECK(!texturePackSample(&d,d.request,0,&s)); texturePackStats(&stats); CHECK(stats.misses==2);
    uint8_t pixels[64];
    for (int i=0;i<16;++i) { memset(pixels+i*4,i%8/2,3); pixels[i*4+3]=255; }
    CHECK(packPng(argv[1],&d,1,8,2,pixels));
    CHECK(!texturePackSample(&d,d.request,0,&s)); /* negative lookup waits for reload */
    texturePackReload(); CHECK(texturePackSample(&d,d.request,0,&s)); CHECK(s.scale==2 && s.u==7 && s.v==8);
    CHECK(s.rgba[0]==255 && s.rgba[3]==255 && s.rgba[11]==0 && s.rgba[19]==128);
    CHECK(s.rgba[18]==0 && s.rgba[25]==255 && s.rgba[27]==128);
    uint64_t before=s.revision; const uint8_t* cached=s.rgba;
    CHECK(texturePackSample(&d,d.request,0,&s) && s.revision==before && s.rgba==cached);
    d.palette[0]=31<<10; d.palette[3]=0; ++d.paletteKey;
    CHECK(texturePackSample(&d,d.request,1,&s)); CHECK(s.revision!=before && s.rgba[2]==255 && s.rgba[27]==0);
    texturePackStats(&stats); CHECK(stats.loads==1 && stats.recolours==2);
    /* RGBA exact-palette file wins; alpha is PS1 clear/STP/opaque. */
    for (int i=0;i<16;++i) { pixels[i*4]=255; pixels[i*4+1]=pixels[i*4+2]=0; pixels[i*4+3]=(uint8_t)(i*16); }
    CHECK(packPng(argv[1],&d,0,8,2,pixels)); texturePackReload();
    CHECK(texturePackSample(&d,d.request,0,&s));
    CHECK(s.rgba[15]==0 && s.rgba[19]==128 && s.rgba[47]==128 && s.rgba[51]==255);
    before=s.revision; pixels[0]=0; pixels[1]=255;
    CHECK(packPng(argv[1],&d,0,8,2,pixels));
    CHECK(texturePackSample(&d,d.request,0,&s) && s.revision==before && s.rgba[0]==255);
    texturePackReload(); CHECK(texturePackSample(&d,d.request,0,&s) && s.revision!=before && s.rgba[1]==255);
    TextureRequest outside=d.request; --outside.u; CHECK(!texturePackSample(&d,outside,0,&s));
    /* Partial/scaled/aspect-changing PNGs cannot be used. */
    packPath(path,sizeof(path),argv[1],&d,0); CHECK(SDL_RemovePath(path));
    packPath(path,sizeof(path),argv[1],&d,1); CHECK(SDL_RemovePath(path));
    uint8_t small[9*2*4]; memset(small,255,sizeof(small));
    CHECK(packPng(argv[1],&d,0,7,2,small)); texturePackReload(); CHECK(!texturePackSample(&d,d.request,0,&s));
    CHECK(packPng(argv[1],&d,0,9,2,small)); texturePackReload(); CHECK(!texturePackSample(&d,d.request,0,&s));
    packPath(path,sizeof(path),argv[1],&d,0);
    uint8_t huge[33]={137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,1,0,0,0,1,0,0};
    CHECK(rawFile(path,huge,sizeof(huge))); texturePackReload(); CHECK(!texturePackSample(&d,d.request,0,&s));
    huge[17]=0; huge[19]=8; huge[21]=0; huge[23]=2;
    CHECK(rawFile(path,huge,sizeof(huge))); texturePackReload(); CHECK(!texturePackSample(&d,d.request,0,&s));
    /* Valid dimensions, invalid PNG stream, and excessive file size. */
    SDL_IOStream* io=SDL_IOFromFile(path,"wb"); CHECK(io);
    CHECK(SDL_SeekIO(io,16*1024*1024,SDL_IO_SEEK_SET)>=0 && SDL_WriteIO(io,huge,1)==1 && SDL_CloseIO(io));
    texturePackReload(); CHECK(!texturePackSample(&d,d.request,0,&s));
    CHECK(SDL_RemovePath(path));
    for (int invalid=0;invalid<3;++invalid) {
        for (int i=0;i<16;++i) { memset(pixels+i*4,1,3); pixels[i*4+3]=255; }
        if (invalid==0) pixels[0]=pixels[1]=pixels[2]=16;
        if (invalid==1) pixels[1]=2;
        if (invalid==2) pixels[3]=128;
        CHECK(packPng(argv[1],&d,1,8,2,pixels)); texturePackReload(); CHECK(!texturePackSample(&d,d.request,0,&s));
        texturePackStats(&stats); CHECK(stats.invalid==1);
    }
    /* Alternate short index filename and a 1x edge variant. */
    memset(pixels,1,sizeof(pixels)); for (int i=0;i<16;++i) pixels[i*4+3]=255;
    CHECK(packPng(argv[1],&d,1,4,1,pixels));
    char shortPath[3400]; snprintf(shortPath,sizeof(shortPath),"%s/%s/%016" PRIx64 ".png",argv[1],texturePackVersion(),d.texelKey);
    packPath(path,sizeof(path),argv[1],&d,1); CHECK(SDL_RenamePath(path,shortPath));
    texturePackReload(); CHECK(texturePackSample(&d,d.request,2,&s) && s.scale==2);
    /* An index map under its full name still wins over that short name. */
    snprintf(path,sizeof(path),"%s/%016" PRIX64 ".indices.PNG",versionDir,d.texelKey);
    CHECK(packPngAt(path,8,2,pixels)); texturePackReload();
    EXPECT(texturePackSample(&d,d.request,0,&s) && s.scale==2);
    CHECK(SDL_RemovePath(path));
    {
        const uint8_t* indices; int scale;
        char gdir[3400];
        snprintf(gdir,sizeof(gdir),"%s/glyphs",versionDir); CHECK(SDL_CreateDirectory(gdir));
        snprintf(path,sizeof(path),"%s/%016" PRIX64 ".PNG",gdir,d.texelKey);
        CHECK(packPngAt(path,4,1,pixels)); texturePackReload();
        EXPECT(texturePackGlyph(d.texelKey,4,1,16,&indices,&scale) && scale==1 && indices[0]==1);
        CHECK(SDL_RemovePath(path) && SDL_RemovePath(gdir)); texturePackReload();
    }
    /* Key and extension case vary independently. On a case-sensitive volume both
     * names can exist, and the original spelling must win. */
    {
        DecodedTexture page={0}; page.request=(TextureRequest){0,0,0,0,0,1,1,0,0};
        page.texelKey=0xabcd; page.paletteKey=0xefab;
        uint8_t alt[]={17,0,0,255}, exact[]={31,0,0,255};
        const char* names[]={"000000000000ABCD-000000000000EFAB.png","000000000000abcd-000000000000efab.PNG",
                             "000000000000ABCD-000000000000EFAB.PNG"};
        char other[3500]; packPath(path,sizeof(path),argv[1],&page,0);
        for (size_t i=0;i<SDL_arraysize(names);++i) {
            snprintf(other,sizeof(other),"%s/%s",versionDir,names[i]);
            CHECK(packPngAt(other,1,1,alt)); texturePackReload();
            EXPECTF(texturePackSample(&page,page.request,0,&s) && s.rgba[0]==17,"%s",names[i]);
            if (!SDL_GetPathInfo(path,NULL)) {
                CHECK(packPng(argv[1],&page,0,1,1,exact)); texturePackReload();
                EXPECTF(texturePackSample(&page,page.request,0,&s) && s.rgba[0]==31,"exact over %s",names[i]);
                CHECK(SDL_RemovePath(path));
            }
            CHECK(SDL_RemovePath(other));
        }
    }
    /* Stable regions: with no image for the region, a patch still finds the
     * image a pack made before stable regions has under the patch's own
     * key; pack.ini rect_keys=no skips that second look-up. */
    {
        DecodedTexture region={0};
        region.request=(TextureRequest){0,0,0,0,0,64,64,10,20}; region.texelKey=777; region.paletteSize=16;
        TextureRequest patch={0,0,0,4,4,8,8,0,0};
        const DecodedTexture* own=textureCacheGet(patch); CHECK(own);
        DecodedTexture ownKey=*own;
        uint8_t grey[16*16*4];
        for (int i=0;i<16*16;++i) { memset(grey+i*4,1,3); grey[i*4+3]=255; }
        CHECK(packPng(argv[1],&ownKey,1,16,16,grey)); texturePackReload();
        CHECK(texturePackSample(&region,patch,0,&s) && s.scale==2 && s.u==4 && s.v==4 && s.w==8 && s.h==8);
        const char noRect[]="name = Procedural fixture\nrect_keys = no\n";
        char ini[3400]; snprintf(ini,sizeof(ini),"%s/%s/pack.ini",argv[1],texturePackVersion());
        CHECK(rawFile(ini,noRect,sizeof(noRect)-1)); texturePackReload();
        CHECK(!texturePackSample(&region,patch,0,&s));
        region.request.stableFrom=region.request.stableTo=0; /* an ordinary texture: no second look-up */
        CHECK(rawFile(ini,meta,sizeof(meta)-1)); texturePackReload();
        CHECK(!texturePackSample(&region,patch,0,&s));
    }
    /* A big replacement goes out as the sampled patch in its live palette;
     * the crop is kept until the palette or the patch changes. */
    {
        DecodedTexture page={0};
        page.request=(TextureRequest){0,0,0,0,0,256,256,1,2}; page.texelKey=4242; page.paletteSize=16;
        page.paletteKey=1; page.palette[3]=31;
        uint8_t* idx=malloc(512*512*4); CHECK(idx);
        for (int i=0;i<512*512;++i) { memset(idx+i*4,(i%512)/128,3); idx[i*4+3]=255; }
        CHECK(packPng(argv[1],&page,1,512,512,idx)); free(idx); texturePackReload();
        TextureRequest patch={0,0,0,200,10,8,4,0,0};
        CHECK(texturePackSample(&page,patch,0,&s) && s.u==200 && s.v==10 && s.w==8 && s.h==4 && s.scale==2);
        CHECK(s.rgba[0]==255 && s.rgba[3]==255); /* index 3 (x 400..) in palette word 31: red */
        uint64_t crop=s.revision;
        CHECK(texturePackSample(&page,patch,0,&s) && s.revision==crop);
        page.palette[3]=31<<10; page.paletteKey=2;
        CHECK(texturePackSample(&page,patch,0,&s) && s.revision!=crop && s.rgba[2]==255 && s.rgba[0]==0);
        CHECK(texturePackSample(&page,page.request,0,&s) && s.w==256 && s.u==0); /* the whole image: as before */
    }
    /* A room's pages (xg-hbc.27): rooms.txt names a field's big pages; the field load (pcSpritePackPreload
     * (field, -1)) queues them for the loader threads; a page still loading when the room's first frames
     * draw it is waited for (or decoded there when no loader has started it), within the room's bound, so the
     * draw never shows the original; a page no room lists, first drawn in those frames, is decoded there;
     * later in the room a page first drawn shows the original while it loads (counted once). Bound 0: the
     * original while loading, as before; texture_pack_sync=1: every page decoded as it is asked for. */
    {
        DecodedTexture pg[4];
        uint8_t* noise=malloc(2048u*2048u*4); CHECK(noise); uint32_t seed=7;
        for (int k=0;k<4;++k) {
            memset(&pg[k],0,sizeof(pg[k])); pg[k].request=(TextureRequest){0,0,0,0,0,256,256,0,0};
            pg[k].texelKey=UINT64_C(0x7a01)+(uint64_t)k; pg[k].paletteKey=1; pg[k].paletteSize=16; pg[k].palette[1]=31;
            for (size_t i=0;i<2048u*2048u;++i) { seed=seed*1664525u+1013904223u; memset(noise+i*4,(int)(seed>>28),3); noise[i*4+3]=255; }
            CHECK(packPng(argv[1],&pg[k],1,2048,2048,noise));   /* 8x, about 2 MB: above ASYNC_FROM */
        }
        DecodedTexture title={0};
        title.request=(TextureRequest){0,0,0,0,0,255,224,0,0}; title.depth=15; title.texelKey=0x7a05;
        CHECK(packPng(argv[1],&title,0,255*8,224*8,noise));
        free(noise);
        char rooms[3400], ini[3400];
        snprintf(rooms,sizeof(rooms),"%s/%s/rooms.txt",argv[1],texturePackVersion());
        const char list[]="7 0000000000007a01 256 256 16\n7 0000000000007a02 256 256 16\n9 0000000000007a04 256 256 16\nbad\n";
        CHECK(rawFile(rooms,list,sizeof(list)-1));
        snprintf(ini,sizeof(ini),"%s/%s/pack.ini",argv[1],texturePackVersion());
        const char big[]="name = Room fixture\ncache_mb = 256\n";
        CHECK(rawFile(ini,big,sizeof(big)-1));
        settingsSet("texture_pack_room_wait_ms","1000"); settingsSet("sprite_packs","none"); texturePackReload();
        testVblank=1000; testField=7;
        pcSpritePackPreload(7,-1); texturePackStats(&stats); CHECK(stats.pagePreloads==2 && stats.pageLoads==0);
        CHECK(texturePackSample(&pg[0],pg[0].request,0,&s) && s.scale==8);   /* the room's first frame */
        testVblank+=2;
        CHECK(texturePackSample(&pg[1],pg[1].request,0,&s) && s.scale==8);
        texturePackStats(&stats); CHECK(stats.pageLoads==2 && stats.pageWaits>=1 && stats.pageNative==0 && stats.roomsOverBudget==0);
        uint64_t sync=stats.pageSync;
        CHECK(texturePackSample(&pg[2],pg[2].request,0,&s));   /* no room lists it: decoded there */
        texturePackStats(&stats); CHECK(stats.pageSync==sync+1 && stats.pageNative==0 && stats.pageWaitUs>0);
        testVblank+=60;   /* later in the room */
        texturePackDrewLoading();   /* the spoilt pages above were drawn unread: forget them */
        CHECK(!texturePackSample(&pg[3],pg[3].request,0,&s));
        CHECK(texturePackDrewLoading() && !texturePackDrewLoading());
        CHECK(!texturePackSample(&pg[3],pg[3].request,0,&s));
        CHECK(texturePackDrewLoading()); /* again, even though counted once */
        texturePackStats(&stats); CHECK(stats.pageNative==1 && stats.pageSync==sync+1);
        for (int i=0;i<4000 && !texturePackSample(&pg[3],pg[3].request,0,&s);++i) SDL_Delay(5);
        texturePackStats(&stats); CHECK(stats.pageLoads==4 && stats.pageLoader>=1 && stats.pageNative==1);
        texturePackDrewLoading(); /* the polls above can have drawn the original */
        CHECK(texturePackSample(&pg[3],pg[3].request,0,&s) && !texturePackDrewLoading());
        /* bound 0: the original while loading, as before */
        settingsSet("texture_pack_room_wait_ms","0"); texturePackReload(); testField=9;
        pcSpritePackPreload(9,-1); texturePackStats(&stats); CHECK(stats.pagePreloads==1);
        CHECK(!texturePackSample(&pg[3],pg[3].request,0,&s));
        texturePackStats(&stats); CHECK(stats.pageWaits==0 && stats.pageNative==1);
        waitPreloads(); CHECK(texturePackSample(&pg[3],pg[3].request,0,&s));
        /* texture_pack_sync=1: the room's pages decoded at the field load */
        settingsSet("texture_pack_sync","1"); texturePackReload(); testField=7;
        pcSpritePackPreload(7,-1); texturePackStats(&stats); CHECK(stats.pageSync==2 && stats.pagePreloads==0 && !texturePackPreloadPending());
        CHECK(texturePackSample(&pg[0],pg[0].request,0,&s)); texturePackStats(&stats); CHECK(stats.pageWaits==0 && stats.pageNative==0);
        settingsSet("texture_pack_sync","0");
        /* The movie outlasts field 490's initial wait window. The first direct-colour title draw
         * still needs the replacement immediately. Indexed pages and other rooms stay asynchronous. */
        texturePackReload(); testField=490;
        CHECK(!texturePackSample(&pg[2],pg[2].request,0,&s));
        testVblank+=1200;
        CHECK(texturePackSample(&title,title.request,0,&s) && s.scale==8);
        CHECK(texturePackSample(&title,title.request,0,&s));
        texturePackStats(&stats); CHECK(stats.pageSync==1 && stats.pageNative==1 && stats.pageWaits==0);
        texturePackReload(); testField=8;
        CHECK(!texturePackSample(&title,title.request,0,&s));
        testField=490;
        CHECK(texturePackSample(&title,title.request,0,&s) && s.scale==8);
        texturePackReload();   /* release any loader still reading the fixture before removing it */
        packPath(path,sizeof(path),argv[1],&title,0); CHECK(SDL_RemovePath(path));
        for (int k=0;k<4;++k) { packPath(path,sizeof(path),argv[1],&pg[k],1); CHECK(SDL_RemovePath(path)); }
        CHECK(SDL_RemovePath(rooms)); CHECK(rawFile(ini,meta,sizeof(meta)-1)); testField=-1; texturePackReload();
    }
    /* The sprite pack's room preload (xg-hbc.23): parts.tsv and npcs.tsv beside
     * its pack.ini name a field NPC slot's cels; pcSpritePackPreload queues them
     * for the loader thread and the draw finds them loaded (no decode on the game
     * thread); a cel drawn before its decode finished is decoded there and then. */
    {
        char sprites[3400], tsv[3400]; snprintf(sprites,sizeof(sprites),"%s/sprites",argv[1]);
        CHECK(packDir(sprites));
        DecodedTexture cel={0}; cel.request=(TextureRequest){0,0,0,16,8,4,6,0,0};
        cel.texelKey=UINT64_C(0xabcdef0123456789); cel.paletteSize=16; cel.palette[1]=31;
        uint8_t grey[8*12*4];
        for (int i=0;i<8*12;++i) { memset(grey+i*4,1,3); grey[i*4+3]=255; }
        CHECK(packPng(sprites,&cel,1,8,12,grey));
        DecodedTexture other=cel; other.texelKey=UINT64_C(0x1111); CHECK(packPng(sprites,&other,1,8,12,grey));
        const char parts[]="# part\tkey\tw\th\tdepth\n\nvillager-g2\tabcdef0123456789\t4\t6\t4\nbad line\nvillager-g3\t0000000000001111\t4\t6\t4\n";
        snprintf(tsv,sizeof(tsv),"%s/parts.tsv",sprites); CHECK(rawFile(tsv,parts,sizeof(parts)-1));
        const char npcs[]="# disc\tfield\tnpc\tpart\n1\t7\t2\tvillager-g2\n1\t7\t3\tvillager-g3\n2\t7\t4\tnobody\n";
        snprintf(tsv,sizeof(tsv),"%s/npcs.tsv",sprites); CHECK(rawFile(tsv,npcs,sizeof(npcs)-1));
        settingsSet("sprite_packs",sprites); texturePackReload(); CHECK(textureSpriteCelEnabled());
        pcSpritePackPreload(7,2); texturePackStats(&stats); CHECK(stats.celPreloads==1 && stats.celSkipped==0);
        pcSpritePackPreload(7,2); pcSpritePackPreload(7,9); pcSpritePackPreload(7,4);   /* queued already; no such slot; a part with no cels */
        texturePackStats(&stats); CHECK(stats.celPreloads==1);
        for (int i=0;i<2000 && texturePackPreloadPending();++i) SDL_Delay(5);
        CHECK(!texturePackPreloadPending());
        texturePackStats(&stats); CHECK(stats.loads==1 && stats.gameThreadLoads==0 && stats.celSync==0);
        CHECK(textureSpriteCelSample(&cel,cel.request,0,&s) && s.scale==2 && s.w==4 && s.h==6 && s.rgba[0]==255);
        texturePackStats(&stats); CHECK(stats.loads==1 && stats.gameThreadLoads==0 && stats.celLate==0);
        /* the other slot's cel was not queued: its first draw decodes it on the game thread, as before */
        CHECK(textureSpriteCelSample(&other,other.request,0,&s));
        texturePackStats(&stats); CHECK(stats.loads==2 && stats.gameThreadLoads==1 && stats.celSync==1);
        /* drawn before its decode finished: decoded there and then, the loader's result dropped
         * (pages go first and the two loaders take jobs in order: two big pages queued first keep the cel waiting) */
        DecodedTexture big={0}; big.request=(TextureRequest){0,0,0,0,0,256,256,0,0}; big.texelKey=9999; big.paletteKey=1;
        DecodedTexture big2=big; big2.texelKey=9998;
        {
            uint8_t* noise=malloc(1536*1536*4); CHECK(noise); uint32_t seed=1;
            for (size_t i=0;i<1536u*1536u*4;++i) { seed=seed*1664525u+1013904223u; noise[i]=(i&3)==3?255:(uint8_t)(seed>>24); }
            CHECK(packPng(argv[1],&big,0,1536,1536,noise)); CHECK(packPng(argv[1],&big2,0,1536,1536,noise)); free(noise);
        }
        texturePackReload();
        CHECK(!texturePackSample(&big,big.request,0,&s));   /* above ASYNC_FROM: on a loader thread, the original meanwhile */
        CHECK(!texturePackSample(&big2,big2.request,0,&s));
        pcSpritePackPreload(7,3);
        CHECK(textureSpriteCelSample(&other,other.request,0,&s));
        texturePackStats(&stats); CHECK(stats.celPreloads==1 && stats.celLate==1 && stats.celSync==1 && stats.loads==1);
        for (int i=0;i<4000 && texturePackPreloadPending();++i) SDL_Delay(5);
        for (int i=0;i<4000 && !texturePackSample(&big,big.request,0,&s);++i) SDL_Delay(5);
        CHECK(texturePackSample(&big2,big2.request,0,&s));
        texturePackStats(&stats); CHECK(stats.loads==3 && stats.gameThreadLoads==1 && stats.entries==3 && stats.pageLoader==2 && stats.pageNative==2);
        packPath(path,sizeof(path),argv[1],&big,0); CHECK(SDL_RemovePath(path));
        packPath(path,sizeof(path),argv[1],&big2,0); CHECK(SDL_RemovePath(path));
        /* sprite_preload=0 keeps the first-draw decodes */
        settingsSet("sprite_preload","0"); texturePackReload(); pcSpritePackPreload(7,2);
        texturePackStats(&stats); CHECK(stats.celPreloads==0);
        /* npc -1: every slot of the field (sheets that arrive with the texture file, as in Lahan) */
        settingsSet("sprite_preload","1"); texturePackReload(); pcSpritePackPreload(7,-1); pcSpritePackPreload(8,-1);
        texturePackStats(&stats); CHECK(stats.celPreloads==2);
        for (int i=0;i<2000 && texturePackPreloadPending();++i) SDL_Delay(5);
        texturePackStats(&stats); CHECK(stats.loads==2 && stats.gameThreadLoads==0);
        /* the party's dolls (xg-hbc.27): no NPC slot; their parts.tsv cels (the part a poses.tsv member) are
         * queued with the party at the field load (pcSpritePackParty), and drawn with no game-thread decode */
        DecodedTexture doll=cel; doll.texelKey=UINT64_C(0x2222); CHECK(packPng(sprites,&doll,1,8,12,grey));
        const char dollParts[]="villager-g2\tabcdef0123456789\t4\t6\t4\nfei-doll\t0000000000002222\t4\t6\t4\n";
        snprintf(tsv,sizeof(tsv),"%s/parts.tsv",sprites); CHECK(rawFile(tsv,dollParts,sizeof(dollParts)-1));
        const char dollPoses[]="fei-doll\t00000000000000f9\t4\t6\t2\t0\n";
        snprintf(tsv,sizeof(tsv),"%s/poses.tsv",sprites); CHECK(rawFile(tsv,dollPoses,sizeof(dollPoses)-1));
        texturePackReload(); pcSpritePackParty(0xFF,0xFF,0xFF); pcSpritePackPreload(8,-1);
        texturePackStats(&stats); CHECK(stats.celPreloads==0);   /* no party: field 8 has no slots */
        pcSpritePackParty(0,0xFF,0xFF); pcSpritePackPreload(9,-1);
        texturePackStats(&stats); CHECK(stats.celPreloads==1);
        waitPreloads();
        CHECK(textureSpriteCelSample(&doll,doll.request,0,&s) && s.scale==2);
        texturePackStats(&stats); CHECK(stats.celSync==0 && stats.celLate==0 && stats.gameThreadLoads==0);
        snprintf(tsv,sizeof(tsv),"%s/poses.tsv",sprites); CHECK(SDL_RemovePath(tsv));
        /* A part drawn scaled samples a part of its cell, an x-mirrored one the texel left of it (xg-3hyf.2):
         * textureSpriteCelCorners finds the cell from the quad's corners, and leaves a patch its own look-up
         * places alone. The cell: 8x10 4-bit texels at u 40, v 100 of page 5 (VRAM x 330), the gutter left
         * of it clear; written before anything decodes there. */
        {
            for (int y=0;y<10;++y) for (int x=0;x<8;++x) {
                int u=40+x; uint16_t* w=&vramShadow[100+y][320+(u>>2)];
                *w=(uint16_t)((*w&~(15u<<((u&3)*4)))|(uint16_t)((1+(x*3+y)%15)<<((u&3)*4)));
            }
            TextureRequest cell={5,0,0,40,100,8,10,0,0}, got;
            const DecodedTexture* dc=textureCacheGet(cell); CHECK(dc && dc->texelKey && dc->paletteSize==16);
            uint8_t ones[16*20*4];
            for (int i=0;i<16*20;++i) { memset(ones+i*4,1,3); ones[i*4+3]=255; }
            DecodedTexture lib=*dc; CHECK(packPng(sprites,&lib,1,16,20,ones)); texturePackReload();
            TextureRequest scaled={5,0,0,41,100,6,8,0,0};   /* a far camera's texels: inside the cell */
            CHECK(textureSpriteCelCorners(scaled,cell,0,&got) && got.u==40 && got.v==100 && got.w==8 && got.h==10);
            TextureRequest early={5,0,0,39,100,8,10,0,0};   /* sprite.c's mirrored corners, a texel early */
            CHECK(textureSpriteCelCorners(early,early,1,&got) && got.u==40 && got.v==100 && got.w==8 && got.h==10);
            CHECK(textureSpriteCelCorners(scaled,cell,1,&got) && got.u==40 && got.w==8);   /* mirrored, not shifted */
            TextureRequest oneX={5,0,0,40,100,7,9,0,0};      /* 1x: found a texel larger, as before */
            CHECK(!textureSpriteCelCorners(oneX,cell,0,&got));
            CHECK(textureSpriteCelSample(textureCacheGet(oneX),oneX,0,&s) && s.u==40 && s.w==8 && s.h==10);
            /* a part a texel wide drawn mirrored samples only the clear texel beside its cell: shown as the PS1 shows it */
            TextureRequest thin={5,0,0,40,100,1,10,0,0}, gutter={5,0,0,39,100,1,10,0,0};
            DecodedTexture thinLib=*textureCacheGet(thin); CHECK(packPng(sprites,&thinLib,1,2,20,ones)); texturePackReload();
            CHECK(textureSpriteCelCorners((TextureRequest){5,0,0,40,102,1,6,0,0},thin,0,&got) && got.u==40 && got.w==1);
            CHECK(!textureSpriteCelCorners(gutter,gutter,1,&got));
            TextureRequest outside={5,0,0,52,100,4,4,0,0};   /* texels beside the corners' cell */
            CHECK(!textureSpriteCelCorners(outside,cell,0,&got));
            TextureRequest blank={5,0,0,60,100,8,10,0,0}, blankPart={5,0,0,61,101,6,8,0,0};   /* a cell the library lacks */
            CHECK(!textureSpriteCelCorners(blankPart,blank,0,&got));
            textureReplacementsShow(0); CHECK(!textureSpriteCelCorners(scaled,cell,0,&got)); textureReplacementsShow(1);
            CHECK(textureSpriteCelCorners(scaled,cell,0,&got));

            /* A directory is no cel. The negative probe lasts until reload. */
            packPath(path,sizeof(path),sprites,&lib,1);
            CHECK(SDL_RemovePath(path) && SDL_CreateDirectory(path)); texturePackReload();
            EXPECT(!textureSpriteCelKnown(lib.texelKey));
            CHECK(SDL_RemovePath(path));
            snprintf(shortPath,sizeof(shortPath),"%s/%s/%016" PRIx64 ".png",sprites,texturePackVersion(),lib.texelKey);
            CHECK(packPngAt(shortPath,16,20,ones));
            EXPECT(!textureSpriteCelKnown(lib.texelKey));
            texturePackReload();
            EXPECT(textureSpriteCelSample(textureCacheGet(cell),cell,0,&s) && s.scale==2);
            EXPECT(textureSpriteCelSample(textureCacheGet(oneX),oneX,0,&s) && s.w==8 && s.h==10 && s.scale==2);
            EXPECT(textureSpriteCelCorners(scaled,cell,0,&got) && got.u==40 && got.w==8 && got.h==10 &&
                   textureSpriteCelSample(textureCacheGet(got),scaled,0,&s) && s.scale==2);
            TexturePackImage image; texturePackReload();
            EXPECT(texturePackFind(TEXTURE_FIND_CEL,lib.texelKey,0,8,10,16,&image)==1 && image.scale==2 && image.indices && image.indices[0]==1);
            /* The full name wins at 1x over the short name at 2x, with either extension. */
            CHECK(packPngAt(path,8,10,ones)); texturePackReload();
            EXPECT(textureSpriteCelSample(textureCacheGet(cell),cell,0,&s) && s.scale==1);
            CHECK(SDL_RemovePath(path));
            snprintf(path,sizeof(path),"%s/%s/%016" PRIx64 ".indices.PNG",sprites,texturePackVersion(),lib.texelKey);
            CHECK(packPngAt(path,8,10,ones)); texturePackReload();
            EXPECT(textureSpriteCelSample(textureCacheGet(cell),cell,0,&s) && s.scale==1);
            CHECK(SDL_RemovePath(shortPath)); texturePackReload();
            EXPECT(textureSpriteCelKnown(lib.texelKey) && textureSpriteCelSample(textureCacheGet(cell),cell,0,&s) && s.scale==1);
        }
        /* Two slots share a cel and a pose. Reload between fields so each has to queue its own row. */
        char poses[3600]; snprintf(poses,sizeof(poses),"%s/%s/poses",sprites,texturePackVersion());
        CHECK(SDL_CreateDirectory(poses)); CHECK(poseFiles(sprites,0xa1,4,6,2,3));
        for (size_t i=0;i<SDL_arraysize(formats);++i) {
            const TextFormat* fmt=&formats[i];
            CHECK(textPair(sprites,"pack.ini",fmt,"cache_mb=64","name=Sprite fixture"));
            CHECK(textPair(sprites,"parts.tsv",fmt,"part-a\tabcdef0123456789\t4\t6\t4","part-b\tabcdef0123456789\t4\t6\t4"));
            CHECK(textPair(sprites,"poses.tsv",fmt,"part-a\t00000000000000a1\t4\t6\t2\t-1","part-b\t00000000000000a1\t4\t6\t2\t-1"));
            CHECK(textPair(sprites,"npcs.tsv",fmt,"1\t7\t2\tpart-a","1\t8\t2\tpart-b"));
            CHECK(textPair(poses,"00000000000000a1.pose",fmt,"size 4 6","quad -1 -2 3 -2 -1 4"));
            for (int field=7;field<=8;++field) {
                texturePackReload();
                size_t bytes,peak,limit; texturePackPoseCache(&bytes,&peak,&limit);
                EXPECTF(limit==64u*1024u*1024u,"%s: %zu MiB",fmt->label,limit>>20);
                pcSpritePackPreload(field,2); texturePackStats(&stats);
                EXPECTF(stats.celPreloads==1 && stats.posePreloads==1,"%s field %d: %" PRIu64 " cels, %" PRIu64 " poses",
                        fmt->label,field,stats.celPreloads,stats.posePreloads);
                waitPreloads(); CHECK(!texturePackPreloadPending());
                const SpritePose* pose=texturePoseGet(0xa1);
                EXPECTF(pose && pose->w==4 && pose->h==6 && pose->scale==2 && pose->indices[0]==3,"%s field %d",fmt->label,field);
                texturePackStats(&stats);
                EXPECTF(stats.poseLoader==1 && !stats.poseSync,"%s field %d",fmt->label,field);
            }
        }
        /* The same pose map on a loader and on the game thread. */
        char map[sizeof(poses)+32];
        snprintf(map,sizeof(map),"%s/00000000000000a1.indices.png",poses);
        CHECK(SDL_RemovePath(map));
        snprintf(map,sizeof(map),"%s/00000000000000a1.indices.PNG",poses);
        CHECK(packPngAt(map,8,12,grey)); texturePackReload();
        pcSpritePackPreload(7,2); waitPreloads();
        const SpritePose* loadedPose=texturePoseGet(0xa1); texturePackStats(&stats);
        EXPECT(loadedPose && loadedPose->indices[0]==1 && stats.poseLoader==1);
        texturePackReload(); loadedPose=texturePoseGet(0xa1);
        EXPECT(loadedPose && loadedPose->indices[0]==1);
        /* CR at the end of a 4096-byte block, LF at the start of the next.
         * A mark on a later line must stay part of the key. */
        char mixed[4200];
        int n=snprintf(mixed,sizeof(mixed),"%-4095s\r\nname=Sprites\rcache_mb=64\r\xEF\xBB\xBF" "cache_mb=128","cache_mb=256");
        snprintf(tsv,sizeof(tsv),"%s/pack.ini",sprites);
        CHECK(n>0 && (size_t)n<sizeof(mixed) && rawFile(tsv,mixed,(size_t)n));
        texturePackReload();
        size_t bytes,peak,limit; texturePackPoseCache(&bytes,&peak,&limit);
        CHECK(limit==64u*1024u*1024u);
        settingsSet("sprite_packs","none"); texturePackReload();
    }
    /* The room's poses (xg-hbc.26): poses.tsv beside the sprite pack's pack.ini names each part's poses
     * (member: the party doll of a character); pcSpritePackPreload queues a field's NPC parts' poses and
     * the party's (pcSpritePackParty) for the pose loaders, and texturePoseGet finds them decoded (none on
     * the game thread); a pose drawn before its decode finished is decoded there and then; a drawn pose of
     * a part no preload asked for queues the rest of that part; the pack.ini cache_mb budget makes the
     * earlier rooms' poses make way, never one drawn in the last two ordering tables. */
    {
        char sprites[3400], file[3400]; snprintf(sprites,sizeof(sprites),"%s/pose-sprites",argv[1]);
        CHECK(packDir(sprites)); snprintf(file,sizeof(file),"%s/%s/poses",sprites,texturePackVersion()); CHECK(SDL_CreateDirectory(file));
        const uint64_t villager[2]={0xa1,0xa2}, fei[2]={0xf1,0xf2}, scene[3]={0x51,0x52,0x53};
        for (int i=0;i<2;++i) { CHECK(poseFiles(sprites,villager[i],4,6,2,3)); CHECK(poseFiles(sprites,fei[i],5,7,2,4)); }
        for (int i=0;i<3;++i) CHECK(poseFiles(sprites,scene[i],3,3,2,5));
        /* the budget's rooms: 12 poses of 4 MiB each in parts big-a (field 8) and big-b (field 9); a slow
         * part (field 10): eight of them, then a small one the loaders reach last */
        for (int i=0;i<24;++i) CHECK(poseFiles(sprites,UINT64_C(0xb000)+(uint64_t)i,256,256,8,1+i%15));
        CHECK(poseFiles(sprites,0xc1,4,4,2,6));
        char tsv[65536]; int at=snprintf(tsv,sizeof(tsv),"# part\tkey\tw\th\tscale\tmember\n");
        for (int i=0;i<2;++i) at+=snprintf(tsv+at,sizeof(tsv)-(size_t)at,"villager-g2\t%016" PRIx64 "\t4\t6\t2\t-1\nfei-doll\t%016" PRIx64 "\t5\t7\t2\t0\n",villager[i],fei[i]);
        for (int i=0;i<3;++i) at+=snprintf(tsv+at,sizeof(tsv)-(size_t)at,"scene-f2d\t%016" PRIx64 "\t3\t3\t2\t-1\n",scene[i]);
        for (int i=0;i<24;++i) at+=snprintf(tsv+at,sizeof(tsv)-(size_t)at,"big-%c\t%016" PRIx64 "\t256\t256\t8\t-1\n",i<12?'a':'b',UINT64_C(0xb000)+(uint64_t)i);
        for (int i=0;i<8;++i) at+=snprintf(tsv+at,sizeof(tsv)-(size_t)at,"slow\t%016" PRIx64 "\t256\t256\t8\t-1\n",UINT64_C(0xb000)+(uint64_t)(16+i));
        at+=snprintf(tsv+at,sizeof(tsv)-(size_t)at,"slow\t00000000000000c1\t4\t4\t2\t-1\nbad line\n");
        snprintf(file,sizeof(file),"%s/poses.tsv",sprites); CHECK(rawFile(file,tsv,(size_t)at));
        const char npcs[]="# disc\tfield\tnpc\tpart\n1\t7\t2\tvillager-g2\n1\t8\t0\tbig-a\n1\t9\t0\tbig-b\n1\t10\t0\tslow\n";
        snprintf(file,sizeof(file),"%s/npcs.tsv",sprites); CHECK(rawFile(file,npcs,sizeof(npcs)-1));
        const char ini[]="name = Pose fixture\ncache_mb = 64\n";
        snprintf(file,sizeof(file),"%s/pack.ini",sprites); CHECK(rawFile(file,ini,sizeof(ini)-1));
        settingsSet("sprite_packs",sprites); settingsSet("sprite_preload","1"); texturePackReload(); CHECK(textureSpriteCelEnabled());
        size_t bytes=0, peak=0, limit=0; texturePackPoseCache(&bytes,&peak,&limit); CHECK(limit==64u*1024u*1024u && bytes==0);
        /* the room: the villager's poses and Fei's (the party: character 0) */
        pcSpritePackParty(0,0xFF,0xFF); pcSpritePackPreload(7,-1);
        texturePackStats(&stats); CHECK(stats.posePreloads==4 && stats.poseSkipped==0);
        waitPreloads(); CHECK(!texturePackPreloadPending());
        texturePackStats(&stats); CHECK(stats.poseLoads==4 && stats.poseLoader==4 && stats.poseSync==0);
        const SpritePose* pose=texturePoseGet(villager[1]);
        CHECK(pose && pose->w==4 && pose->h==6 && pose->scale==2 && pose->indices[0]==3 && pose->indices[8*12-1]==3 && pose->revision);
        CHECK(pose->a[0]==-1.0f && pose->b[2]==4.0f);
        pose=texturePoseGet(fei[0]); CHECK(pose && pose->w==5 && pose->indices[0]==4);
        texturePackStats(&stats); CHECK(stats.poseSync==0 && stats.poseLate==0);
        texturePackPoseCache(&bytes,&peak,&limit); CHECK(bytes==2*(4*6+5*7)*4 && peak==bytes);
        /* not in the library: remembered as missing */
        CHECK(!texturePoseGet(0x1234) && !texturePoseGet(0x1234)); texturePackStats(&stats); CHECK(stats.poseLoads==4);
        /* a scene's actor (no NPC slot): its first pose decodes on the game thread, the rest of its part is queued */
        CHECK(texturePoseGet(scene[1])); texturePackStats(&stats); CHECK(stats.poseSync==1 && stats.posePartsSeen==1 && stats.posePreloads==6);
        waitPreloads(); CHECK(texturePoseGet(scene[0]) && texturePoseGet(scene[2]));
        texturePackStats(&stats); CHECK(stats.poseSync==1 && stats.poseLoader==6);
        /* the budget: room 8 fills 48 of 64 MiB; room 9 needs as much again, so room 8's poses make way,
         * least recently drawn first, except the one the last ordering table drew */
        testSerial+=2;
        pcSpritePackPreload(8,-1); waitPreloads();
        texturePackStats(&stats); CHECK(stats.posePreloads==6+12 && stats.poseLoader==6+12 && stats.poseSkipped==0 && stats.poseEvictions==0);
        testSerial+=2;
        CHECK(texturePoseGet(UINT64_C(0xb000)));   /* drawn in this table: held */
        pcSpritePackPreload(9,-1); waitPreloads();
        /* 32 MiB and the small poses over: room 7's villager and the scene's poses first (the least recently
         * drawn; Fei's stay, the party is in every room), then nine of room 8's */
        texturePackStats(&stats); CHECK(stats.posePreloads==18+12 && stats.poseSkipped==0 && stats.poseEvictions==5+9);
        texturePackPoseCache(&bytes,&peak,&limit); CHECK(bytes<=limit && peak<=limit);
        uint64_t sync=stats.poseSync;
        CHECK(texturePoseGet(UINT64_C(0xb000)) && texturePoseGet(UINT64_C(0xb000)+12) && texturePoseGet(UINT64_C(0xb000)+23) && texturePoseGet(fei[1]));
        texturePackStats(&stats); CHECK(stats.poseSync==sync);   /* kept, and room 9's loaded */
        CHECK(texturePoseGet(UINT64_C(0xb001)));                   /* made way: decoded again at its draw */
        texturePackStats(&stats); CHECK(stats.poseSync==sync+1);
        /* drawn before its decode finished: decoded there and then (the loaders, at most four, are busy with eight big poses) */
        texturePackReload(); testSerial+=2;
        pcSpritePackParty(0xFF,0xFF,0xFF); pcSpritePackPreload(10,-1);
        pose=texturePoseGet(0xc1);
        texturePackStats(&stats); CHECK(pose && pose->indices[0]==6 && stats.posePreloads==9 && stats.poseLate==1 && stats.poseSync==1);
        waitPreloads(); CHECK(texturePoseGet(0xc1)==pose);
        texturePackStats(&stats); CHECK(stats.poseLoader==8 && stats.poseLoads==9);
        /* sprite_preload=0: nothing queued, each pose decodes at its first draw */
        settingsSet("sprite_preload","0"); texturePackReload(); pcSpritePackParty(0,0xFF,0xFF); pcSpritePackPreload(7,-1);
        texturePackStats(&stats); CHECK(stats.posePreloads==0);
        CHECK(texturePoseGet(villager[0]) && texturePoseGet(scene[0]));
        texturePackStats(&stats); CHECK(stats.poseSync==2 && stats.posePreloads==0 && stats.posePartsSeen==0);
        /* a library made from the other disc (xg-j9m.13): with no folder of this disc's version the other's
         * is read, its poses keyed by texture content as on either release */
        char own[3400], other[3400]; snprintf(own,sizeof(own),"%s/%s",sprites,texturePackVersion());
        snprintf(other,sizeof(other),"%s/%s",sprites,strcmp(texturePackVersion(),"SLUS-00664")?"SLUS-00664":"SLPS-01160");
        CHECK(SDL_RenamePath(own,other)); texturePackReload(); CHECK(textureSpriteCelEnabled());
        pose=texturePoseGet(villager[0]); CHECK(pose && pose->w==4 && pose->indices[0]==3);
        CHECK(SDL_RenamePath(other,own));
        texturePackReload();
        CHECK(stripPose(sprites,1,24) && stripPose(sprites,2,40) && stripPose(sprites,3,40) && stripPose(sprites,4,32));
        const SpritePose* from=texturePoseGet(1);
        const SpritePose* to=texturePoseGet(2);
        CHECK(from && to && texturePoseGet(3) && texturePoseGet(4));
        float weight;
        CHECK(!texturePoseStep(1,2,3,0,4,&weight) && !texturePoseStep(1,2,3,4,4,&weight));
        CHECK(!texturePoseStep(1,2,3,1,POSE_MOTION_TICKS+1,&weight));
        /* Use both sides of a real midpoint. The drawing itself, including
         * its authored anchor, must win at the middle of the transition. */
        CHECK(texturePoseStep(1,2,4,1,4,&weight) && weight==0.5f);
        CHECK(texturePoseStep(1,2,4,2,4,&weight)==texturePoseGet(4) && weight==0);
        CHECK(texturePoseStep(1,2,4,3,4,&weight) && weight==0);
        CHECK(texturePoseStep(1,2,4,2,3,&weight)==texturePoseGet(4));
        texturePackPoseCache(&bytes,&peak,&limit);
        size_t original=bytes;
        uint64_t prev=from->revision;
        int last=24;
        for (unsigned i=1;i<=3;i++) {
            const SpritePose* step=texturePoseStep(1,2,3,i,4,&weight);
            CHECK(step && step->revision!=prev && step->revision!=to->revision);
            CHECK(step==texturePoseStep(1,2,3,i,4,&weight));
            int left=step->w*8;
            for (int x=0;x<step->w*8;x++) {
                int index=step->indices[step->h*4*step->w*8+x];
                CHECK(index==0 || index==2 || index==12);
                if (index && x<left) left=x;
            }
            left-=(step->w-16)*4;
            CHECK(left>last && left<40);
            last=left; prev=step->revision;
        }
        texturePackPoseCache(&bytes,&peak,&limit);
        CHECK(bytes>original && peak>=bytes && bytes<=limit);
        /* field_sprite_tween.tween_keys(1,2). A partial set stays on
         * the original midpoint path, even with Q1 available. */
        uint64_t m=spritePoseTween(1,2), q1=spritePoseTween(1,m), q3=spritePoseTween(m,2);
        CHECK(m==UINT64_C(0xea1c108fcf9334f9) && q1==UINT64_C(0xaee9546877f6a071) &&
              q3==UINT64_C(0xfc2693cbe9b5683e));
        CHECK(stripPose(sprites,m,32) && stripPose(sprites,q1,28));
        CHECK(texturePoseGet(m) && texturePoseGet(q1));
        CHECK(!texturePoseTurn(1,2,0)); /* missing from the room's index */
        const char turns[]="doll 1 16 16 8 -1\ndoll 2 16 16 8 -1\n"
                           "doll aee9546877f6a071 16 16 8 -1\ndoll ea1c108fcf9334f9 16 16 8 -1\n"
                           "doll fc2693cbe9b5683e 16 16 8 -1\n";
        snprintf(file,sizeof(file),"%s/poses.tsv",sprites);
        CHECK(rawFile(file,turns,sizeof(turns)-1));
        texturePackReload();
        CHECK(texturePoseGet(1) && texturePoseGet(2) && texturePoseGet(m) && texturePoseGet(q1));
        CHECK(!texturePoseTurn(1,2,0)); /* do not start a partial turn */
        CHECK(texturePoseStep(1,2,m,1,4,&weight)!=texturePoseGet(q1) && weight==0.5f);
        CHECK(texturePoseStep(1,2,m,2,4,&weight)==texturePoseGet(m));
        CHECK(stripPose(sprites,q3,36));
        texturePackReload();
        CHECK(texturePoseGet(1) && texturePoseGet(2) && texturePoseGet(m));
        const uint64_t keys[]={q1,m,q3};
        for (unsigned i=0; i<3; ++i) CHECK(texturePoseTurn(1,2,i)==texturePoseGet(keys[i]));
        CHECK(!texturePoseTurn(1,2,3) && !texturePoseTurn(2,1,0));
        for (unsigned i=1; i<12; ++i) {
            const SpritePose* sample=texturePoseStep(1,2,m,i,12,&weight);
            CHECK(sample && weight>=0 && (i<3 ? weight>0 : weight==0));
            if (!(i%3)) CHECK(sample==texturePoseGet(keys[i/3-1]));
            if (!(i%2)) CHECK(sample==texturePoseStep(1,2,m,i/2,6,&weight));
            for (unsigned j=1; j<i; ++j) CHECK(sample!=texturePoseStep(1,2,m,j,12,&weight));
        }
        CHECK(texturePoseStep(1,2,m,2,3,&weight)==texturePoseGet(m));
        /* Two names can share a drawing. Match any common part and
         * keep the synthetic samples out of normal library lookups. */
        const char owners[]="other 1 16 16 8 -1\ndoll 1 16 16 8 -1\ndoll 2 16 16 8 -1\nstranger 3 16 16 8 -1\n"
                            "doll 5 16 16 8 -1\ndoll 6 80 50 8 -1\ndoll 7 78 52 8 -1\n";
        snprintf(file,sizeof(file),"%s/poses.tsv",sprites);
        CHECK(rawFile(file,owners,sizeof(owners)-1));
        CHECK(stripPose(sprites,5,88));
        CHECK(poseFiles(sprites,6,80,50,8,3) && poseFiles(sprites,7,78,52,8,3));
        texturePackReload();
        CHECK(texturePoseGet(1) && texturePoseGet(2) && texturePoseGet(3) && texturePoseGet(5));
        CHECK(!texturePoseGet(10) && !texturePoseGet(11) && !texturePoseGet(12));
        CHECK(!texturePoseStep(1,3,11,1,2,&weight)); /* unrelated actor */
        CHECK(!texturePoseStep(1,5,12,1,2,&weight)); /* disjoint silhouettes */
        const SpritePose* half=texturePoseStep(1,2,10,1,2,&weight);
        CHECK(half && weight==0.5f && !texturePoseGet(10));
        CHECK(texturePoseStep(1,2,10,3,6,&weight)==half);
        CHECK(texturePoseStep(1,2,10,2,6,&weight)!=half);
        CHECK(texturePoseGet(6) && texturePoseGet(7) && !texturePoseGet(13));
        CHECK(texturePoseStep(6,7,13,1,6,&weight));
        /* A pair of swapped, mirrored world-map cells. The transition
         * endpoints are borrowed for motion only, never a library hit. */
        TextureRequest cell={5,0,0,40,100,8,10,0,0};
        const DecodedTexture* dc=textureCacheGet(cell);
        uint8_t pixels[64*80*4];
        for (int i=0;i<64*80;++i) { memset(pixels+i*4,(i%64)<32?3:7,3); pixels[i*4+3]=255; }
        CHECK(dc && packPng(sprites,dc,1,64,80,pixels));
        PoseGroup body={.n=2,.part={{.cell=cell,.sx={0,8,0},.sy={0,0,10},.space=1},
                                    {.cell=cell,.sx={16,8,16},.sy={0,0,10},.space=1}},.key=14};
        CHECK(!texturePoseGet(body.key));
        const SpritePose* assembled=texturePoseFromCells(&body);
        CHECK(assembled && assembled->w==16 && assembled->h==10 && assembled->scale==8);
        CHECK(!body.nativeCells);
        CHECK(assembled->indices[0]==3 && assembled->indices[63]==7 &&
              assembled->indices[64]==7 && assembled->indices[127]==3);
        CHECK(!texturePoseGet(body.key) && texturePoseFromCells(&body)==assembled);
        body.part[1].cell.clut=1;
        CHECK(!texturePoseFromCells(&body)); /* a cached pose must still check the palettes */
        body.key=15;
        CHECK(!texturePoseGet(15) && !texturePoseFromCells(&body));
        body.part[1].cell.clut=0;
        body.part[1].cell.u+=1;
        CHECK(texturePoseFromCells(&body));
        CHECK(!texturePoseGet(16) && texturePoseStep(14,15,16,1,2,&weight));
        /* Overlap the two cells. The first packet submitted is on top. */
        body.key=18;
        body.part[1].cell=cell;
        body.part[1].sx[0]=body.part[1].sx[2]=8;
        body.part[1].sx[1]=0;
        CHECK(!texturePoseGet(18));
        assembled=texturePoseFromCells(&body);
        CHECK(assembled && assembled->w==8 && assembled->indices[0]==3 && assembled->indices[63]==7);
        body.key=17;
        body.part[0].sx[1]=0;
        CHECK(!texturePoseGet(17) && !texturePoseFromCells(&body));
        /* Three poses without any replacement cells. Half of a thin
         * figure steps two texels right. A colour change over the same
         * area must not pass on the strength of one shared texel. */
        for (int y=0; y<10; ++y) {
            vramShadow[100+y][340]=0x0020;
            vramShadow[100+y][341]=y<5?0x0020:0x2000;
            vramShadow[100+y][342]=y==0?0x0020:y<5?0x0030:0x3000;
        }
        vramMarkUploaded((VRect){340,100,342,109},0);
        PoseGroup native={.n=2,.part={{.cell={5,0,0,80,100,4,10,0,0},.sx={0,4,0},.sy={0,0,10},.space=1},
                                     {.space=1}},.key=20};
        for (int i=0; i<3; ++i) {
            native.key=20+i;
            native.part[0].cell.u=80+4*i;
            CHECK(!texturePoseGet(native.key));
            const SpritePose* p=texturePoseFromCells(&native);
            CHECK(p && p->w==4 && p->h==10 && p->indices[8]==2 && p->indices[7]==0);
            CHECK(!texturePoseGet(native.key) && texturePoseFromCells(&native)==p);
            const SpritePose* sample=native.nativeCells;
            CHECK(sample && sample->scale==1 && sample->w==8 && sample->h==14);
            CHECK(sample && sample->a[0]==-2 && sample->b[0]==-2 && sample->indices[2*8+3]==2);
            CHECK(sample && !sample->indices[0] && !sample->indices[13*8+7]);
        }
        CHECK(!texturePoseGet(23) && !texturePoseGet(24));
        CHECK(texturePoseStep(20,21,23,1,4,&weight) && weight==0.75f);
        CHECK(!texturePoseStep(20,22,24,1,4,&weight));
        native.part[1].sx[1]=1; /* empty UV with a nonempty edge */
        CHECK(!texturePoseFromCells(&native));
        /* Slice 2: 256-colour owned-palette RGB tracking across a 7-texel limb swing
         * (beyond old +-4 reach) with perceptually matching shading indices, plus
         * async motionTrack offload on poseThreads. */
        {
            char ppath[3400], ipath[3400];
            char palLine[4096];
            int pl = snprintf(palLine, sizeof(palLine), "size 32 16\nquad 0 0 32 0 0 16\npalette");
            for (int c = 1; c <= 255; ++c) {
                uint32_t rgb = 0x102030;
                if (c == 1) rgb = 0x181818;      /* dark cel outline */
                else if (c == 20) rgb = 0x3058b0; /* stationary torso blue */
                else if (c == 50) rgb = 0xf0c090; /* skin shade A */
                else if (c == 51) rgb = 0xecbe92; /* near-identical skin shade B */
                pl += snprintf(palLine + pl, sizeof(palLine) - (size_t)pl, " %06x", rgb);
            }
            pl += snprintf(palLine + pl, sizeof(palLine) - (size_t)pl, "\n");
            for (int k = 0; k < 2; ++k) {
                uint64_t pk = 30u + (uint64_t)k;
                snprintf(ppath, sizeof(ppath), "%s/%s/poses/%016" PRIx64 ".pose", sprites, texturePackVersion(), pk);
                CHECK(rawFile(ppath, palLine, (size_t)pl));
                uint8_t* rgba = calloc((size_t)(32 * 8) * (16 * 8) * 4, 1);
                CHECK(rgba != NULL);
                int limbX = k == 0 ? 11 * 8 : 18 * 8; /* +7 native texels = +56 cel px */
                uint8_t limbIdx = k == 0 ? 50 : 51;
                for (int y = 0; y < 16 * 8; ++y) {
                    for (int x = 0; x < 32 * 8; ++x) {
                        uint8_t idx = 0;
                        /* Stationary torso at x in [48..88), y in [16..120). */
                        if (x >= 48 && x < 88 && y >= 16 && y < 120)
                            idx = (x == 48 || x == 87) ? 1 : 20;
                        /* Swinging limb at y in [32..96), 4 native texels (32 cel px) wide. */
                        if (x >= limbX && x < limbX + 32 && y >= 32 && y < 96)
                            idx = (x == limbX || x == limbX + 31) ? 1 : limbIdx;
                        uint8_t* q = rgba + (size_t)(y * 32 * 8 + x) * 4;
                        q[0] = q[1] = q[2] = idx; q[3] = 255;
                    }
                }
                snprintf(ipath, sizeof(ipath), "%s/%s/poses/%016" PRIx64 ".indices.png", sprites, texturePackVersion(), pk);
                CHECK(packPngAt(ipath, 32 * 8, 16 * 8, rgba));
                free(rgba);
            }
            const char owners2[] = "other 1 16 16 8 -1\ndoll 1 16 16 8 -1\ndoll 2 16 16 8 -1\nstranger 3 16 16 8 -1\n"
                                   "doll 5 16 16 8 -1\ndoll 6 80 50 8 -1\ndoll 7 78 52 8 -1\n"
                                   "hero 1e 32 16 8 -1\nhero 1f 32 16 8 -1\n";
            snprintf(file, sizeof(file), "%s/poses.tsv", sprites);
            CHECK(rawFile(file, owners2, sizeof(owners2) - 1));
            texturePackReload();
            CHECK(texturePoseGet(30) && texturePoseGet(31));
            CHECK(!texturePoseGet(32) && !texturePoseGet(33));
            /* Sync tracking: limb moves from x=88..120 (pad+16 = 104..136) to x=144..176 (pad+16 = 160..192);
             * at t=0.5 its left edge must sit strictly between the endpoints around x=132. */
            const SpritePose* mid30 = texturePoseStep(30, 31, 32, 2, 4, &weight);
            CHECK(mid30 != NULL && weight == 0.5f);
            int skinXSum = 0, skinCount = 0;
            int row = (mid30->h - 8) * 8;
            for (int x = 0; x < mid30->w * 8; ++x) {
                uint8_t idx = mid30->indices[row * mid30->w * 8 + x];
                if (idx == 50 || idx == 51) { skinXSum += x; skinCount++; }
            }
            int meanSkin = skinCount ? skinXSum / skinCount - (mid30->w - 32) * 4 : -1;
            CHECK(skinCount > 16 && meanSkin > 112 && meanSkin < 152);
            /* Async path: queues MotionJob on poseThreads without blocking, then serves once ready. */
            const SpritePose* asyncFirst = texturePoseStepAsync(30, 31, 33, 1, 4, &weight);
            if (!asyncFirst) {
                for (int wait = 0; wait < 2000 && texturePoseMotionPending(); ++wait) SDL_Delay(1);
                CHECK(!texturePoseMotionPending());
                asyncFirst = texturePoseStepAsync(30, 31, 33, 1, 4, &weight);
            }
            CHECK(asyncFirst != NULL && weight == 0.75f);
        }
        texturePackPoseCache(&bytes,&peak,&limit);
        CHECK(bytes>original && peak>=bytes && bytes<=limit);
        settingsSet("sprite_preload","1"); settingsSet("sprite_packs","none"); texturePackReload();
        texturePackPoseCache(&bytes,&peak,&limit); CHECK(bytes==0);
    }
    /* A truncated native version path must never select an existing prefix directory. */
    {
        const char* version=texturePackVersion();
        char prefix[3400], resolved[3400];
        int n=snprintf(prefix,sizeof(prefix),"%s/%.*s",argv[1],(int)strlen(version)-1,version);
        CHECK(n>0 && (size_t)n+1<sizeof(resolved));
        CHECK(SDL_CreateDirectory(prefix));
        CHECK(!texturePackVersionDir(argv[1],resolved,(size_t)n+1));
        CHECK(SDL_RemovePath(prefix));
    }
    /* The texture library likewise: only the other disc's folder, then it; with both, this disc's. */
    {
        char lib[3400], own[3400], other[3400]; snprintf(lib,sizeof(lib),"%s/other-disc",argv[1]);
        snprintf(own,sizeof(own),"%s/%s",lib,texturePackVersion());
        snprintf(other,sizeof(other),"%s/%s",lib,strcmp(texturePackVersion(),"SLUS-00664")?"SLUS-00664":"SLPS-01160");
        DecodedTexture o={0}; o.request=(TextureRequest){0,0,0,0,0,4,4,0,0}; o.texelKey=0x51ab;
        uint8_t image[8*8*4]; memset(image,255,sizeof(image));
        CHECK(SDL_CreateDirectory(lib) && packDir(lib) && packPng(lib,&o,0,8,8,image) && SDL_RenamePath(own,other));
        texturePackSetRoot(lib); CHECK(texturePackEnabled());
        CHECK(texturePackSample(&o,o.request,0,&s) && s.scale==2);
        CHECK(packDir(lib)); texturePackReload(); CHECK(texturePackEnabled() && !texturePackSample(&o,o.request,0,&s));
        texturePackSetRoot(argv[1]); CHECK(texturePackEnabled());
    }
    /* A page with an animated region (animated.txt, xg-3hyf.4): every frame finds the image by its still key (the
     * texel key with the region's texels as 0); a patch outside the region samples the image, one inside it is
     * drawn as the original, one across its edge gets the image above and the game's texels (VRAM, its CLUT)
     * below; a page whose static texels differ finds nothing. */
    {
        uint8_t tex[16*16], frame2[16*16], other[16*16];
        for (int i=0;i<16*16;++i) tex[i]=(uint8_t)(i/16<12 ? 1+(i*7)%3 : 5);
        memcpy(frame2,tex,sizeof(tex)); memset(frame2+12*16,9,4*16);
        memcpy(other,frame2,sizeof(tex)); other[3]^=1;
        uint64_t still=UINT64_C(14695981039346656037);
        const uint8_t head[]={'x','g','t','e','x','1',4,16,0,16,0};
        for (size_t i=0;i<sizeof(head);++i) still=(still^head[i])*UINT64_C(1099511628211);
        for (int i=0;i<16*16;++i) still=(still^(i/16<12?tex[i]:0))*UINT64_C(1099511628211);
        DecodedTexture an={0}; an.request=(TextureRequest){0,32000,0,0,0,16,16,1,2};
        an.depth=4; an.paletteSize=16; an.paletteKey=0x5151; an.texelKey=0xa11; an.texels=tex;
        for (int i=0;i<16;++i) an.palette[i]=(uint16_t)(i==1?31:i==5?31<<10:i==2?31<<5:0x4210);
        for (int i=0;i<16;++i) vramShadow[500][i]=an.palette[i];   /* clut 32000: row 500, x 0 */
        for (int y=8;y<16;++y) for (int x=0;x<4;++x) vramShadow[y][x]=y<12?0x2222:0x5555;   /* the patch's texels in VRAM */
        vramMarkUploaded((VRect){0,500,15,500},0); vramMarkUploaded((VRect){0,8,3,15},0);
        DecodedTexture named=an; named.texelKey=still;
        uint8_t ones[32*32*4]; for (int i=0;i<32*32;++i) { memset(ones+i*4,1,3); ones[i*4+3]=255; }
        CHECK(packPng(argv[1],&named,1,32,32,ones));
        char list[3400], line[160]; snprintf(list,sizeof(list),"%s/%s/animated.txt",argv[1],texturePackVersion());
        int n=snprintf(line,sizeof(line),"# a page\nzz 1 2\n%016" PRIx64 " 16 16 4 0,12,16,4\n",still);
        CHECK(rawFile(list,line,(size_t)n)); texturePackReload();
        TextureRequest above={0,32000,0,0,0,16,8,0,0}, within={0,32000,0,2,12,8,4,0,0}, across={0,32000,0,0,8,16,8,0,0};
        CHECK(texturePackSample(&an,above,0,&s) && s.scale==2 && s.w==16 && s.h==16 && s.rgba && s.rgba[0]==255 && s.rgba[2]==0);
        CHECK(!texturePackSample(&an,within,0,&s));
        CHECK(texturePackSample(&an,across,0,&s) && s.u==0 && s.v==8 && s.w==16 && s.h==8 && s.scale==2 && s.rgba && !s.keep);
        CHECK(s.rgba[0]==255 && s.rgba[2]==0 && s.rgba[3]==255);                       /* row 8: the image's index 1 */
        CHECK(s.rgba[(8*32)*4]==0 && s.rgba[(8*32)*4+2]==255 && s.rgba[(8*32+31)*4+2]==255); /* row 12: VRAM's index 5 */
        uint64_t composite=s.revision;
        CHECK(texturePackSample(&an,across,0,&s) && s.revision==composite);              /* kept */
        vramShadow[13][1]=0x5255; vramMarkUploaded((VRect){0,13,3,13},0);              /* the region animates */
        CHECK(texturePackSample(&an,across,0,&s) && s.revision!=composite && s.rgba[(10*32+12)*4+1]==255);
        DecodedTexture b=an; b.texels=frame2; b.texelKey=0xb22;                         /* another frame */
        CHECK(texturePackSample(&b,above,0,&s) && s.w==16 && s.rgba[0]==255);
        DecodedTexture c=an; c.texels=other; c.texelKey=0xc33;                          /* another page */
        CHECK(!texturePackSample(&c,above,0,&s));
        texturePackSetGpu(1);   /* the GPU colours index maps: the image kept, the composite an index map */
        CHECK(texturePackSample(&an,above,0,&s) && s.keep && s.indices && !s.rgba);
        CHECK(texturePackSample(&an,across,0,&s) && !s.keep && s.indices && !s.rgba && s.indices[0]==1 && s.indices[8*32]==5);
        texturePackSetGpu(0);
        char first[80], last[80];
        snprintf(first,sizeof(first),"7 %016" PRIx64 " 16 16 16",still);
        snprintf(last,sizeof(last),"8 %016" PRIx64 " 16 16 16",still);
        snprintf(line,sizeof(line),"%016" PRIx64 " 16 16 4 0,12,16,4",still);
        for (size_t i=0;i<SDL_arraysize(formats);++i) {
            CHECK(textPair(versionDir,"rooms.txt",&formats[i],first,last));
            CHECK(textPair(versionDir,"animated.txt",&formats[i],line,"# end"));
            texturePackReload();
            for (int field=7;field<=8;++field) {
                testField=field;
                EXPECTF(texturePackSample(&an,above,0,&s) && s.scale==2 && s.rgba && s.rgba[0]==255,
                        "%s field %d",formats[i].label,testField);
            }
            /* A page missing from rooms.txt altogether would appear in field 9 too. */
            testField=9;
            EXPECTF(!texturePackSample(&an,above,0,&s),"%s field 9",formats[i].label);
        }
        testField=-1;
        snprintf(path,sizeof(path),"%s/rooms.txt",versionDir); CHECK(SDL_RemovePath(path));
        CHECK(SDL_RemovePath(list)); packPath(path,sizeof(path),argv[1],&named,1); CHECK(SDL_RemovePath(path));
        texturePackReload(); CHECK(!texturePackSample(&an,above,0,&s));
    }
    /* Wide-wing variants (.wideL.png / .wideR.png): preferred when texturePackSetVariant
     * is 1/2, distinct cache entries from normal, and fall back seamlessly when absent. */
    {
        DecodedTexture w = {0};
        w.request = (TextureRequest){0, 0, 0, 0, 0, 4, 2, 0, 0};
        w.texelKey = 0xfeedface00000001ull; w.paletteKey = 0x123456789abcdef0ull;
        uint8_t basePx[8*4*4], leftPx[8*4*4], rightPx[8*4*4];
        for (int i = 0; i < 8*4; ++i) {
            basePx[i*4+0]=200; basePx[i*4+1]=20; basePx[i*4+2]=20; basePx[i*4+3]=255;
            leftPx[i*4+0]=20; leftPx[i*4+1]=220; leftPx[i*4+2]=20; leftPx[i*4+3]=255;
            rightPx[i*4+0]=20; rightPx[i*4+1]=20; rightPx[i*4+2]=240; rightPx[i*4+3]=255;
        }
        CHECK(packPng(argv[1], &w, 0, 8, 4, basePx));
        texturePackReload();
        /* Without .wideL/.wideR files, variants 1 and 2 fall back to the normal page. */
        texturePackSetVariant(0);
        CHECK(texturePackSample(&w, w.request, 0, &s) && s.scale == 2 && s.rgba[0] == 200);
        uint64_t revBase = s.revision;
        texturePackSetVariant(1);
        CHECK(texturePackSample(&w, w.request, 0, &s) && s.revision == revBase && s.rgba[0] == 200);
        texturePackSetVariant(2);
        CHECK(texturePackSample(&w, w.request, 0, &s) && s.revision == revBase && s.rgba[0] == 200);
        /* Install .wideL.png and .wideR.png: each variant returns its own art & revision. */
        char wp[3400];
        snprintf(wp, sizeof(wp), "%s/%s/%016" PRIx64 "-%016" PRIx64 ".wideL.png",
                 argv[1], texturePackVersion(), w.texelKey, w.paletteKey);
        SDL_Surface* sf = SDL_CreateSurfaceFrom(8, 4, SDL_PIXELFORMAT_RGBA32, leftPx, 8*4);
        CHECK(sf && SDL_SavePNG(sf, wp)); SDL_DestroySurface(sf);
        snprintf(wp, sizeof(wp), "%s/%s/%016" PRIx64 "-%016" PRIx64 ".wideR.png",
                 argv[1], texturePackVersion(), w.texelKey, w.paletteKey);
        sf = SDL_CreateSurfaceFrom(8, 4, SDL_PIXELFORMAT_RGBA32, rightPx, 8*4);
        CHECK(sf && SDL_SavePNG(sf, wp)); SDL_DestroySurface(sf);
        texturePackReload();
        texturePackSetVariant(0);
        CHECK(texturePackSample(&w, w.request, 0, &s) && s.scale == 2 && s.rgba[0] == 200);
        revBase = s.revision;
        texturePackSetVariant(1);
        CHECK(texturePackSample(&w, w.request, 0, &s) && s.scale == 2 && s.revision != revBase && s.rgba[1] == 220);
        uint64_t revLeft = s.revision;
        texturePackSetVariant(2);
        CHECK(texturePackSample(&w, w.request, 0, &s) && s.scale == 2 && s.revision != revBase && s.revision != revLeft && s.rgba[2] == 240);
        texturePackSetVariant(0);
        CHECK(texturePackSample(&w, w.request, 0, &s) && s.revision == revBase && s.rgba[0] == 200);
        /* Uppercase hex leaves the variant tag alone. */
        ++w.texelKey;
        for (int side=1;side<=2;++side) {
            snprintf(wp,sizeof(wp),"%s/%016" PRIX64 "-%016" PRIX64 ".wide%c.PNG",versionDir,w.texelKey,w.paletteKey,side==1?'L':'R');
            CHECK(packPngAt(wp,8,4,side==1?leftPx:rightPx));
            texturePackSetVariant(side);
            EXPECT(texturePackSample(&w,w.request,0,&s) && s.rgba[side]==(side==1?220:240));
        }
        texturePackSetVariant(0);
    }
    /* The pixel budget: at cache_mb = 32 eight 4 MiB PNGs fill it, and more evict actual pixel storage. At
     * the default all ten stay, each decoded once however often a screen draws them (xg-tyhga). */
    {
        uint8_t* large=malloc(1024*1024*4); CHECK(large); memset(large,255,1024*1024*4);
        d.request=(TextureRequest){0,0,0,0,0,256,256,0,0}; d.paletteSize=0; d.paletteKey=0;
        for (int i=0;i<10;++i) { d.texelKey=1000+i; CHECK(packPng(argv[1],&d,0,1024,1024,large)); }
        free(large);
        char ini[3400]; snprintf(ini,sizeof(ini),"%s/%s/pack.ini",argv[1],texturePackVersion());
        const char small[]="name = Procedural fixture\ncache_mb = 32\n";
        for (int byDefault=0;byDefault<2;++byDefault) {
            CHECK(byDefault ? rawFile(ini,meta,sizeof(meta)-1) : rawFile(ini,small,sizeof(small)-1)); texturePackReload();
            for (int i=0;i<20;++i) { d.texelKey=1000+i%10; CHECK(texturePackSample(&d,d.request,0,&s) && s.scale==4); }
            texturePackStats(&stats);
            if (byDefault) CHECK(stats.loads==10 && stats.evictions==0 && stats.bytes==40*1024*1024);
            else CHECK(stats.bytes<=32*1024*1024 && stats.evictions>=2);
        }
    }
    /* Negative entries are bounded too. */
    for (int i=0;i<TEXTURE_PACK_SLOTS+22;++i) { d.texelKey=2000+i; CHECK(!texturePackSample(&d,d.request,0,&s)); }
    texturePackStats(&stats); CHECK(stats.entries==TEXTURE_PACK_SLOTS);
    textureDumpSetRoot(argv[1]); CHECK(textureDumpEnabled());
    textureDumpShutdown(); texturePackShutdown(); textureSampleReset();
#ifdef XG_TEST_PACK_DIR
    int result=defaultPackReload();
    /* Restore the override and saved root for the readback pass even if a check failed. */
    CHECK(testSetEnv("XG_TEXTURE_PACK","none")==0);
    texturePackSetRoot(argv[1]); texturePackShutdown();
    if (result) return result;
#endif
    CHECK(!failures);
    printf("CPU texture packs: %d checks passed\n",checks); SDL_Quit(); return 0;
}
