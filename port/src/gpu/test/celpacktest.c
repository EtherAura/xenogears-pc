/* Cel HUD libraries without a GPU: sprites.txt as other systems save it
 * (xg-j85.14), sprites whose artwork fails or exceeds the budget (xg-j85.20)
 * and the last frame's outcome counts in the status (xg-j85.40). */
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <stdio.h>
#include <string.h>
#include "test/env.h"
#include "gpu/pack_text.h"
#include "gpu/texture.h"
static int checks;
#define CHECK_DETAIL SDL_GetError()
#include "test/check.h"
void gp0VramChanging(VRect r) { (void)r; }
/* No GPU-side draw is queued by this CPU fixture. */
void gvkUpload(VRect r,const uint16_t* src,int pitch) { (void)r;(void)src;(void)pitch; }
void gvkReadback(VRect r,uint16_t* dst,int pitch) {
    for(int y=r.y0;y<=r.y1;++y) memcpy(dst+(y-r.y0)*pitch,&vramShadow[y][r.x0],(size_t)(r.x1-r.x0+1)*2);
}
void gpuLog(const char* fmt,...) { (void)fmt; }
/* The game's vblank count, which the Cel counters follow. */
static uint32_t vblank;
uint32_t hwVSyncCount(void) { return vblank; }

static int writeFile(const char* dir,const char* text) {
    char path[3600]; snprintf(path,sizeof(path),"%s/sprites.txt",dir);
    SDL_IOStream* io=SDL_IOFromFile(path,"wb"); if(!io) return 0;
    int ok=SDL_WriteIO(io,text,strlen(text))==strlen(text); return SDL_CloseIO(io) && ok;
}
static int grey(const char* dir,const char* name,int w,int h,int index) {
    char path[3600]; snprintf(path,sizeof(path),"%s/%s",dir,name);
    SDL_Surface* s=SDL_CreateSurface(w,h,SDL_PIXELFORMAT_RGBA32); if(!s) return 0;
    for(int y=0;y<h;++y) for(int x=0;x<w;++x) {
        uint8_t* p=(uint8_t*)s->pixels+(size_t)y*s->pitch+x*4; p[0]=p[1]=p[2]=(uint8_t)index; p[3]=255;
    }
    int ok=SDL_SavePNG(s,path); SDL_DestroySurface(s); return ok;
}
static int set(const char* root,int scale,char* dir,size_t size) {
    snprintf(dir,size,"%s/cel-%dx/%s",root,scale,texturePackVersion()); return SDL_CreateDirectory(dir);
}
/* A 4-bit decode of `w` x `h` texels of one index at page `tpage`, u v. */
static DecodedTexture texture(uint8_t* texels,int tpage,int u,int v,int w,int h,int index) {
    memset(texels,index,(size_t)w*h);
    DecodedTexture d={0}; d.request=(TextureRequest){(uint16_t)tpage,0,0,u,v,w,h,0,0};
    d.depth=4; d.paletteSize=16; d.texels=texels; return d;
}
static int descending;
static bool SDLCALL orderedLanguages(const char* dir,SDL_EnumerateDirectoryCallback visit,void* data) {
    for(int i=0;i<16;++i) {
        char name[16]; snprintf(name,sizeof(name),"l%02d",descending?15-i:i);
        if(visit(data,dir,name)!=SDL_ENUM_CONTINUE) return false;
    }
    return true;
}
static int label(const char* dir,int native,int art) {
    return writeFile(dir,"4 2560 256 4 4 label\n") &&
           grey(dir,"label.native.png",4,4,native) && grey(dir,"label.indices.png",8,8,art);
}
static int cappedLanguages(const char* root) {
    char path[3200],dir[3400],sub[3600]; snprintf(path,sizeof(path),"%s/capped",root);
    CHECK(set(path,2,dir,sizeof(dir)));
    for(int i=0;i<16;++i) {
        snprintf(sub,sizeof(sub),"%s/l%02d",dir,i);
        CHECK(SDL_CreateDirectory(sub) && label(sub,i,(i+1)&15));
    }
    int failures=0;
    for(descending=0;descending<=1;++descending) {
        PackLanguages sets=packLanguages(dir,orderedLanguages);
        CHECK(sets.count==15);
        for(int i=0;i<sets.count;++i) {
            char expected[16]; snprintf(expected,sizeof(expected),"l%02d",i);
            EXPECTF(!strcmp(sets.names[i],expected),"%s slot %d: got %s, expected %s",
                    descending?"descending":"ascending",i,sets.names[i],expected);
            SDL_free(sets.names[i]);
        }
    }
    /* All 16 native indices occupy the same rectangle. Only l15 should miss. */
    textureCelSetRoot(path);
    CHECK(!strncmp(textureCelStatus(),"15 cel sprite variants ready",28));
    uint8_t texels[16]; TextureSample s;
    for(int i=0;i<15;++i) {
        DecodedTexture d=texture(texels,26,0,0,4,4,i);
        EXPECTF(textureCelSample(&d,d.request,2,&s) && s.indices && s.indices[0]==i+1,"l%02d",i);
    }
    DecodedTexture d=texture(texels,26,0,0,4,4,15);
    EXPECT(!textureCelSample(&d,d.request,2,&s));
    /* The base set now matches l00's native sprite, but replaces it with 12 instead of 1. */
    CHECK(label(dir,0,12));
    textureCelReload();
    CHECK(!strncmp(textureCelStatus(),"16 cel sprite variants ready",28));
    d=texture(texels,26,0,0,4,4,0);
    EXPECT(textureCelSample(&d,d.request,2,&s) && s.indices && s.indices[0]==12);
    CHECK(!failures);
    return 0;
}
int main(int argc,char** argv) {
    CHECK(argc==2); CHECK(testSetEnv("XG_SETTINGS","none")==0); CHECK(SDL_Init(0));
    char a[3200],b[3200],dir[3400];
    snprintf(a,sizeof(a),"%s/crlf",argv[1]); snprintf(b,sizeof(b),"%s/budget",argv[1]);
    /* CRLF with a UTF-8 BOM before the first sprite, comments and a blank
     * line (2x); CR-only lines (4x). One unsafe name and one line with an
     * extra field are counted, not loaded. */
    CHECK(set(a,2,dir,sizeof(dir)));
    CHECK(writeFile(dir,
        "\xEF\xBB\xBF" "4 2560 256 4 4 test\r\n# depth x y w h name\r\n\r\n4 2560 256 4 4 ../../invalid\r\n"
        "4 2564 256 4 4 noart   # its artwork is missing\r\n"));
    CHECK(grey(dir,"test.native.png",4,4,1) && grey(dir,"test.indices.png",8,8,2) && grey(dir,"noart.native.png",4,4,1));
    CHECK(set(a,4,dir,sizeof(dir)));
    CHECK(writeFile(dir,"4 2560 256 4 4 test\r4 2560 256 4 4 test extra\r"));
    CHECK(grey(dir,"test.native.png",4,4,1) && grey(dir,"test.indices.png",16,16,3));
    vblank=1; textureCelSetRoot(a);
    const char* status=textureCelStatus();
    CHECK(!strcmp(status,"3 cel sprite variants ready; unmatched graphics keep native pixels. 2 sprites.txt lines ignored"));
    CHECK(textureCelCount(0)==3 && textureCelCount(2)==2 && textureCelCount(4)==1 && textureCelCount(8)==0);
    uint8_t texels[256*256]; TextureSample s;
    DecodedTexture d=texture(texels,26,0,0,4,4,1); /* x 2560, y 256 */
    CHECK(textureCelSample(&d,d.request,2,&s) && s.indices && s.scale==2 && s.keep);
    int pitch=0;
    uint64_t before=textureCelGeneration();
    CHECK(textureMenuCel(4,2561,257,2,2,texels,2,&pitch)==s.indices+18 && pitch==8);
    texels[2]=3;
    CHECK(!textureMenuCel(4,2561,257,2,2,texels,2,&pitch));
    texels[2]=1;
    textureReplacementsShow(0);
    CHECK(!textureMenuCel(4,2561,257,2,2,texels,2,&pitch));
    textureReplacementsShow(1);
    CHECK(textureCelSample(&d,d.request,4,&s) && s.indices && s.scale==4 && s.indices[0]==3);
    d=texture(texels,26,4,0,4,4,1); CHECK(!textureCelSample(&d,d.request,2,&s)); /* noart */
    d=texture(texels,26,0,0,4,4,2); CHECK(!textureCelSample(&d,d.request,2,&s)); /* changed pixels */
    d=texture(texels,27,0,0,4,4,1); CHECK(!textureCelSample(&d,d.request,2,&s)); /* no sprite there */
    CHECK(!strstr(textureCelStatus(),"Last frame")); /* this frame is still being drawn */
    vblank=2;
    status=textureCelStatus();
    CHECK(strstr(status,". 1 sprite unreadable"));
    CHECK(strstr(status,"Last frame: 2 cel draws, 1 without cel art, 1 changed from the native sprite, 1 unavailable"));
    /* A sprite that cannot fit leaves nothing allocated or counted: forty
     * 1 MiB index maps at 4x reach the 32 MiB budget after thirty, and a
     * small sprite listed after them still loads. */
    CHECK(set(b,4,dir,sizeof(dir)));
    char list[4096]=""; for(int i=0;i<40;++i) strcat(list,"4 0 0 256 256 big\n");
    strcat(list,"4 0 0 16 16 small\n");
    CHECK(writeFile(dir,list));
    CHECK(grey(dir,"big.native.png",256,256,1) && grey(dir,"big.indices.png",1024,1024,1));
    CHECK(grey(dir,"small.native.png",16,16,3) && grey(dir,"small.indices.png",64,64,4));
    textureCelSetRoot(b);
    CHECK(textureCelGeneration()!=before);
    d=texture(texels,0,0,0,16,16,3);
    CHECK(textureCelSample(&d,d.request,4,&s) && s.w==16 && s.indices[0]==4);
    status=textureCelStatus();
    CHECK(!strncmp(status,"41 cel sprite variants ready",28));
    CHECK(strstr(status,". 10 sprites over the 32 MiB artwork limit keep native pixels"));
    CHECK(!strstr(status,"unreadable"));
    /* A translation's set (xg-g0ra.4): cel-2x/<version>/fr holds a label where the version's set has the
     * original's; each is drawn only when the game uploaded its own native indices, whichever set lists it. */
    char c[3200],fr[3600]; snprintf(c,sizeof(c),"%s/languages",argv[1]);
    CHECK(set(c,2,dir,sizeof(dir)));
    CHECK(writeFile(dir,"4 2560 256 4 4 attack\n"));
    CHECK(grey(dir,"attack.native.png",4,4,1) && grey(dir,"attack.indices.png",8,8,2));
    snprintf(fr,sizeof(fr),"%s/fr",dir); CHECK(SDL_CreateDirectory(fr));
    CHECK(writeFile(fr,"4 2560 256 4 4 attaque\n"));
    CHECK(grey(fr,"attaque.native.png",4,4,3) && grey(fr,"attaque.indices.png",8,8,4));
    textureCelSetRoot(c);
    CHECK(!strncmp(textureCelStatus(),"2 cel sprite variants ready",27));
    d=texture(texels,26,0,0,4,4,1); CHECK(textureCelSample(&d,d.request,2,&s) && s.indices[0]==2);  /* English */
    d=texture(texels,26,0,0,4,4,3); CHECK(textureCelSample(&d,d.request,2,&s) && s.indices[0]==4);  /* French */
    d=texture(texels,26,0,0,4,4,5); CHECK(!textureCelSample(&d,d.request,2,&s));                    /* neither */
    /* Folder names can be translated. The sprite basename inside each list still has its own rules. */
    static const struct { const char* folder; int native,art; } languages[]={
        {"My Set",6,7}, {"[HD]",8,9}, {"\xC3\x89" "t" "\xC3\xA9",10,11}, {"Test_01 (HD)",12,13}
    };
    char sub[3600];
    for(size_t i=0;i<SDL_arraysize(languages);++i) {
        snprintf(sub,sizeof(sub),"%s/%s",dir,languages[i].folder);
        CHECK(SDL_CreateDirectory(sub));
        CHECK(writeFile(sub,"4 2560 256 4 4 label\n4 2560 256 4 4 [HD]\n"));
        CHECK(grey(sub,"label.native.png",4,4,languages[i].native));
        CHECK(grey(sub,"label.indices.png",8,8,languages[i].art));
    }
    snprintf(sub,sizeof(sub),"%s/v1.0",dir);
    CHECK(SDL_CreateDirectory(sub) && writeFile(sub,"4 2560 256 4 4 dotted\n"));
    textureCelReload();
    int failures=0;
    for(size_t i=0;i<SDL_arraysize(languages);++i) {
        d=texture(texels,26,0,0,4,4,languages[i].native);
        EXPECTF(textureCelSample(&d,d.request,2,&s) && s.indices && s.indices[0]==languages[i].art,
                "folder '%s'",languages[i].folder);
    }
    CHECK(!failures);
    CHECK(!strcmp(textureCelStatus(),"6 cel sprite variants ready; unmatched graphics keep native pixels. 4 sprites.txt lines ignored"));
    /* Texture-windowed sprites (field dialog borders and cursors): tiled
     * 8x16 border drawn across 256px and 12x8 cursor in a 16x8 window. */
    char wdir[3200]; snprintf(wdir,sizeof(wdir),"%s/windowed",argv[1]);
    CHECK(set(wdir,2,dir,sizeof(dir)));
    CHECK(writeFile(dir,"4 2560 496 8 16 border\n4 2656 448 12 8 wait\n"));
    CHECK(grey(dir,"border.native.png",8,16,5) && grey(dir,"border.indices.png",16,32,6));
    CHECK(grey(dir,"wait.native.png",12,8,7) && grey(dir,"wait.indices.png",24,16,8));
    textureCelSetRoot(wdir);
    /* Border: tpage=26 (x=2560,y=256), tw=(0,240,8,16) -> mx=31,my=30,ox=0,oy=30 */
    uint32_t borderTw = (30u << 15) | (0u << 10) | (30u << 5) | 31u;
    d=texture(texels,26,0,192,256,16,5); d.request.window=borderTw;
    CHECK(textureCelSample(&d,d.request,2,&s) && s.window && s.u==0 && s.v==240 && s.w==8 && s.h==16 && s.indices[0]==6);
    /* Wait cursor: tpage=26 (x=2560,y=256), tw=(96,192,12,8) -> mx=30,my=31,ox=12,oy=24 */
    uint32_t waitTw = (24u << 15) | (12u << 10) | (31u << 5) | 30u;
    d=texture(texels,26,128,192,12,8,7); d.request.window=waitTw;
    CHECK(textureCelSample(&d,d.request,2,&s) && s.window && s.u==96 && s.v==192 && s.w==12 && s.h==8 && s.indices[0]==8);
    d=texture(texels,26,128,192,12,8,9); d.request.window=waitTw;
    CHECK(!textureCelSample(&d,d.request,2,&s)); /* changed pixels rejected */
    /* Both maps use the extension as saved on a case-insensitive volume. */
    CHECK(set(wdir,4,dir,sizeof(dir)));
    CHECK(writeFile(dir,"4 2560 256 4 4 Label\n"));
    CHECK(grey(dir,"Label.native.PNG",4,4,1) && grey(dir,"Label.indices.PNG",16,16,3));
    textureCelReload();
    d=texture(texels,26,0,0,4,4,1);
    int matched=textureCelSample(&d,d.request,4,&s);
    CHECK(!strstr(textureCelStatus(),"unreadable"));
    CHECK(matched && s.indices && s.scale==4 && s.indices[0]==3);
    CHECK(cappedLanguages(argv[1])==0);
    textureCelShutdown(); texturePackShutdown(); SDL_Quit();
    printf("celpacktest: %d checks\n",checks); return 0;
}
