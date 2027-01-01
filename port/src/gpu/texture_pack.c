/* Content-keyed user PNGs. No game data is written or patched here. The
 * decoder has already excluded rendered direct-colour tiles. */
#define _GNU_SOURCE 1 /* posix_fadvise, syscall (the pack warm-up's I/O priority) */
#include <SDL3/SDL.h>
#include "system/engine.h"
#include <ctype.h>
#include <inttypes.h>
#ifdef __linux__
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif
#ifndef _WIN32
#include <sys/mman.h>
#endif
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pack_png.h"
#include "pack_text.h"
#include "pngfast.h"
#include "texture.h"
#include "pose_key.h"
#include "texture_beetle_find.h"
#include "pose_motion.h"
#include "system/settings.h"
#include "system/cputime.h"
#include "system/cores.h"
#include "system/env.h"

#define PACK_SLOTS TEXTURE_PACK_SLOTS /* images and known misses (a field meets thousands of keys) */
#define PACK_HASH 16384
#define PACK_BYTES (128u * 1024u * 1024u)
#define PNG_BYTES (16u * 1024u * 1024u)
#define PNG_PIXELS (2048u * 2048u) /* a 256x256 field page at 8x */
#define PATH_BYTES 3072
typedef struct {
    uint64_t texel, palette, touched, revision, loaded;
    union {
        uint64_t livePalette; /* index maps */
        struct { uint32_t first, last; } native; /* an upload's RGBA picture */
    };
    int indexed, w, h, scale, limit;
    int pending;      /* its file is being decoded on the loader thread; drawn as the original until then */
    uint64_t serial;  /* this use of the slot: a finished load for an earlier one is dropped */
    unsigned room;    /* a page: the room (roomSerial) whose preload queued it, 0 none */
    int nativeSeen;   /* a page: drawn as the original while loading (counted once) */
    int ahead;        /* a Beetle pack's image whose upload has come, not drawn yet (aheadQueue) */
    uint32_t at;      /* the vblank it was last asked for */
    size_t bytes;
    size_t mapped;    /* rgba is pixelsNew's: its size there, 0 from malloc */
    uint8_t *rgba, *indices;
} Entry;
static Entry entries[PACK_SLOTS];
/* The entries by key: chains through `chain` from `bucket` (index + 1, 0 end). */
static int32_t bucket[PACK_HASH], chain[PACK_SLOTS];
/* vk.c keeps images on the GPU and colours index maps there (texturePackSetGpu). */
static int gpuKeeps;
/* Big replacements (a field texture page at 2x or 4x) go to the GPU as the
 * patch a primitive samples, coloured with its live palette, not as the
 * whole image: the renderer copies every sample it gets into each frame,
 * and a page drawn with a dozen palettes would be recoloured a dozen times
 * a frame. Crops are kept by image, palette and patch. */
#define CROP_FROM (256u * 256u) /* replacement pixels above which patches are cropped */
#define CROP_SLOTS 1024
#define CROP_BYTES (96u * 1024u * 1024u) /* default; pack.ini crop_mb */
typedef struct {
    uint64_t loaded, palette, revision, touched;
    int u, v, w, h;
    size_t bytes;
    uint8_t* rgba;
} Crop;
static Crop crops[CROP_SLOTS];
static size_t cropBytes, cropLimit = CROP_BYTES;
static uint64_t cropClock;
static void cropsReset(void) {
    for (int i=0;i<CROP_SLOTS;++i) free(crops[i].rgba);
    memset(crops,0,sizeof(crops)); cropBytes=0;
}
static TexturePackStats stats;
static uint64_t useClock, revision, generation; /* Never reset: pending GPU snapshots may survive a reload. */
static int loaded;
/* The A/B comparison (textureReplacementsShow): every replacement lookup still runs (the same
 * loads, the same caches) and its answer is withheld, so showing them again gives exactly the
 * picture a run that never hid them has. */
static int replacementsHidden;
/* Optional local HD lettering, independent of the general texture pack. */
static char glyphDir[PATH_BYTES+40];
static char spriteDir[PATH_BYTES+40]; /* Sprites -> Cel 8x: index maps per sampled sheet rectangle (tools/field_sprite_pack.py) */
/* The sprite pack's room preload (xg-hbc.23): parts.tsv ("<part> <texel key> <w> <h> <depth>" a cel) and
 * npcs.tsv ("<disc> <field> <npc> <part>" a field NPC slot showing the part's sheet) beside its pack.ini
 * (tools/field_sprite_index.py). As a field uploads its NPC sheets (initFieldData, pcSpritePackPreload)
 * every cel of the slot's part is queued for the loader thread, so none is decoded on the game thread
 * at its first draw (2.6-8.5 ms vblanks in crowds); a cel drawn before its decode finishes is decoded
 * there and then, as before, so the picture never shows the native pose first. sprite_preload=0 (or
 * XG_SPRITE_PRELOAD=0) keeps the first-draw decodes. */
#define SPRITE_PART_NAME 48
#define SPRITE_PARTS 1024
#define SPRITE_CEL_SCALE 8 /* the packs' cel scale, for the cache budget estimate (the decoder accepts any) */
typedef struct { uint64_t texel; int part, w, h, limit; } SpriteCel;
typedef struct { int disc, field, npc, part; } SpriteNpc;
static SpriteCel* spriteCels; static int spriteCelCount; static int* spriteCelByKey;
static SpriteNpc* spriteNpcs; static int spriteNpcCount;
static char (*spritePartNames)[SPRITE_PART_NAME]; static int spritePartCount;
typedef struct { uint32_t* colors; uint64_t hash; uint16_t size; } OwnedPalette;
static OwnedPalette* ownedPalettes; static int ownedPaletteCount, ownedPaletteCap;
static const uint32_t** partPalettes; static uint16_t* partPaletteSize; static int partPaletteCount;
static uint64_t ownedPaletteHash(const uint32_t* c, int size) {
    uint64_t h = UINT64_C(0xcbf29ce484222325) ^ (uint64_t)size;
    for (int i = 0; i < size; ++i) h = (h ^ c[i]) * UINT64_C(0x100000001b3);
    return h;
}
static const uint32_t* ownedPaletteIntern(const uint32_t* colors, int size) {
    if (!colors || size < 16 || size > 256) return NULL;
    uint64_t h = ownedPaletteHash(colors, size);
    for (int i = 0; i < ownedPaletteCount; ++i)
        if (ownedPalettes[i].size == (uint16_t)size && ownedPalettes[i].hash == h &&
            !memcmp(ownedPalettes[i].colors, colors, (size_t)size * sizeof(uint32_t)))
            return ownedPalettes[i].colors;
    if (ownedPaletteCount == ownedPaletteCap) {
        int more = ownedPaletteCap ? ownedPaletteCap * 2 : 16;
        OwnedPalette* grown = realloc(ownedPalettes, (size_t)more * sizeof(*grown));
        if (!grown) return NULL;
        ownedPalettes = grown; ownedPaletteCap = more;
    }
    uint32_t* copy = malloc((size_t)size * sizeof(uint32_t));
    if (!copy) return NULL;
    memcpy(copy, colors, (size_t)size * sizeof(uint32_t));
    ownedPalettes[ownedPaletteCount++] = (OwnedPalette){copy, h, (uint16_t)size};
    return copy;
}
static void ownedPalettesFree(void) {
    for (int i = 0; i < ownedPaletteCount; ++i) free(ownedPalettes[i].colors);
    free(ownedPalettes); ownedPalettes = NULL; ownedPaletteCount = ownedPaletteCap = 0;
}
static char spriteRoot[PATH_BYTES]; /* the folder holding pack.ini and the version directory */
static size_t preloadPending;       /* bytes of queued preloads not installed yet (estimated at SPRITE_CEL_SCALE) */
static int spritePreloadOn=1, spriteReportArmed;
/* The room's poses (xg-hbc.26): poses.tsv ("<part> <key> <w> <h> <scale> <member>" a pose of the part,
 * member the party character the part is the field doll of, -1 none; tools/field_sprite_index.py) beside
 * pack.ini. As a field loads (pcSpritePackPreload) every pose of its NPC slots' parts and of the current
 * party's dolls (pcSpritePackParty) is queued for the pose loader threads, and once a pose of another part
 * is drawn (a scene's actor, a doll with no slot) the rest of that part's; a pose drawn before its decode
 * finished is decoded there and then, as before, so the picture never shows the native sprite first. */
typedef struct { uint64_t key; int part, w, h, scale, member; } SpritePoseRow;
static SpritePoseRow* spritePoses; static int spritePoseCount;
static int* spritePoseByKey;                        /* spritePoses' indices by key (a drawn pose's parts) */
static int partPoseFirst[SPRITE_PARTS], partPoseCount[SPRITE_PARTS]; /* spritePoses is in part order */
static unsigned partPoseRoom[SPRITE_PARTS];         /* the room (poseRoom) a part's poses were last queued for */
static int partyIds[3]={-1,-1,-1};                  /* pcSpritePackParty: the current party's character ids */
static void spriteIndexRead(void);
static void spriteIndexFree(void);
static void texturePackReport(void);
static int spriteLogOn(void); /* XG_TEXTURE_LOG, below */
/* With XG_CPU_TIMING: the game thread's pack loads by kind (sprite cels, other images, sprite poses):
 * their time, the slowest, and those over a millisecond, for the exit report. */
static struct { double ms, worst; unsigned slow; } loadKinds[3];
static void loadTimed(int kind, uint64_t ns) {
    double ms=(double)ns*1e-6;
    loadKinds[kind].ms+=ms; loadKinds[kind].slow+=ms>1.0;
    if (ms>loadKinds[kind].worst) loadKinds[kind].worst=ms;
}
/* pack.ini rect_keys=no: the pack was made from a discovery with stable
 * regions, so a region's patches need no second look-up by their own keys
 * (how packs made before stable regions name them). */
static int rectKeys = 1;
/* pack.ini cache_mb=N (32..1024): pixel storage for packs with big images.
 * Stable regions make a field texture page one image: at 4x up to 1024x1024
 * replacement pixels, 5 MiB as an index map, and at 8x 20 MiB, so a field may
 * need more than the default 128 MiB. A screen whose images do not fit it
 * together decodes and uploads them again for every picture (xg-tyhga: the
 * title's four 15-bit images at 8x are 34.5 MiB, and the default was 32). */
static size_t packBytes = PACK_BYTES;
static size_t beetleBytes; /* with a Beetle pack: the cache's budget at least (beetle_pack_cache_mb) */
static size_t cacheBudget(void) { return packBytes>beetleBytes?packBytes:beetleBytes; }
static void loaderStop(void); /* the background loader and the room lists, below */
static void posesClear(void); /* the sprite pose cache and its loaders, below */
static void roomsRead(void);
static void roomsPreloadField(int field);
static void animatedRead(void); /* pages with an animated region (animated.txt), below */
static void animatedFree(void);
/* rooms.txt: each field's pages, asked for as the field changes (roomsPreload) */
#define ROOM_PAGES 4096
static struct { int field, w, h, limit; uint64_t texel; } roomPages[ROOM_PAGES];
static int roomCount, roomField=-2;
/* texture_pack_sync=1 (XG_TEXTURE_PACK_SYNC): every page decodes on the game thread as it is asked for
 * (a debug switch: the picture the background loads must give, frame for frame) */
static int pageSyncAlways;
static int roomPreloadAtLoad=1; /* texture_pack_room_preload=0 (XG_TEXTURE_PACK_ROOM_PRELOAD, debug): only at the room's first draw */
#define ROOM_WAIT_NS (50ull * 1000000ull) /* the most a room's first frames wait for its pages, in all */
static uint64_t roomWaitLimitNs=ROOM_WAIT_NS; /* ROOM_WAIT_NS; texture_pack_room_wait_ms (XG_TEXTURE_PACK_ROOM_WAIT_MS, 0..1000, tests) */
/* the room: roomsPreloadField's count, its first texture pack draw's vblank, its waits so far */
static unsigned roomSerial; static int roomDrawn, roomOver; static uint32_t roomDrawVblank; static uint64_t roomWaitNs;
static char root[PATH_BYTES], dir[PATH_BYTES + 32];
static int rootChosen; /* root from texture_pack (the user's own pack), not the default texture-packs library */
/* A Beetle PSX HW replacement pack (beetle_pack; texture_beetle.c names what a draw needs): its folder,
 * read once per reload into an index of the names it holds ('<upload>-<palette>.png', hex either case
 * as on the core's Windows builds, no leading zeros as the core asks for them, top level only), so a
 * miss costs no file system call. Its images are entries of kind 5 (RGBA, alpha 0 clear, 255 opaque,
 * anything between STP). */
#define BEETLE_KIND 5
#define WIDE_L_KIND 6 /* <texel>-<pal>.wideL.png (RGBA wide-wing variant) */
#define WIDE_R_KIND 7 /* <texel>-<pal>.wideR.png (RGBA wide-wing variant) */
static int isIndexMap(int kind) { return kind >= 1 && kind <= 4; }
static int packVariant; /* 0 normal, 1 wideL, 2 wideR (set per packet by gp0SetPacket) */
void texturePackSetVariant(int variant) { packVariant = (variant == 1 || variant == 2) ? variant : 0; }
#ifdef __ANDROID__
#define BEETLE_CACHE_MB 512 /* the pack cache's budget at least, with a Beetle pack (beetle_pack_cache_mb) */
#else
#define BEETLE_CACHE_MB 768 /* the pack cache's budget at least, with a Beetle pack (beetle_pack_cache_mb) */
#endif
static char beetleDir[PATH_BYTES];
static struct { uint32_t upload, palette; char* name; }* beetleNames;
static size_t beetleCap, beetleCount;
static uint8_t* beetleMet; /* beside beetleNames: decoded once already */
static uint32_t* beetleUploads;
static size_t beetleUploadCap, beetleUploadCount;
static int beetleUploadHasZero;
/* beside beetleNames, by its indices: each picture's width << 16 | height once its file's header has been
 * read (beetleSize; 0 not yet, 1 no usable file), and the indices ordered by upload */
static SDL_AtomicInt* beetleSizes;
static int* beetleOrder;
static struct { uint32_t palette, came; }* beetlePalettes; /* the pack's palettes, and when VRAM last got one (beetlePaletteClock) */
static size_t beetlePaletteCap, beetlePaletteCount;
static uint32_t beetlePaletteClock;
static int beetleFirstSetting; /* beetle_pack_order=beetle: its images before ours */
static BeetlePackStats bstats;
static uint64_t beetleGeneration;
/* What became of its pictures since the log's last line about them (beetleTell). */
static struct { int loaded, again, native, out; uint32_t first, last; } beetleBurst;

const char* texturePackVersion(void) {
#if defined(VERSION_JP)
    return "SLPS-01160";
#else
    return "SLUS-00664";
#endif
}
static int isDirectory(const char* path) { SDL_PathInfo info; return SDL_GetPathInfo(path,&info) && info.type==SDL_PATHTYPE_DIRECTORY; }
int texturePackVersionDir(const char* root, char* out, size_t size) {
    int n=snprintf(out,size,"%s/%s",root,texturePackVersion());
    if (n<0 || (size_t)n>=size) return 0;
    if (isDirectory(out)) return 1;
    char other[PATH_BYTES+180]; /* also fit the version path of a named portrait set */
    n=snprintf(other,sizeof(other),"%s/%s",root,strcmp(texturePackVersion(),"SLUS-00664")?"SLUS-00664":"SLPS-01160");
    if (n<0 || (size_t)n>=sizeof(other) || (size_t)n>=size) return 0;
    if (!isDirectory(other)) return 0;
    memcpy(out,other,(size_t)n+1); return 1;
}
static FILE* auditFile; static int auditState; /* XG_PACK_MISSES: 0 not read yet, 1 open, -1 off */
int texturePackAuditing(void) {
    if (!auditState) {
        const char* p=envText("XG_PACK_MISSES");
        auditFile=p ? fopen(p,"a") : NULL;
        if (auditFile) setvbuf(auditFile,NULL,_IOLBF,0); else if (p) fprintf(stderr,"pack misses: %s: not writable\n",p);
        auditState=auditFile?1:-1;
    }
    return auditState>0;
}
void texturePackAudit(const char* fmt, ...) {
    if (!texturePackAuditing()) return;
    va_list args; va_start(args,fmt); vfprintf(auditFile,fmt,args); va_end(args); fputc('\n',auditFile);
}
int gpuTextureField(void);
static uint32_t keyHash(uint64_t texel, uint64_t palette, int indexed, int w, int h) {
    uint64_t k = texel ^ (palette * 0x9E3779B97F4A7C15ull) ^ ((uint64_t)indexed << 61) ^ ((uint64_t)w << 20) ^ (uint64_t)h;
    k ^= k >> 29; k *= 0xBF58476D1CE4E5B9ull; k ^= k >> 32;
    return (uint32_t)k & (PACK_HASH - 1);
}
static void unchain(Entry* e) {
    int32_t idx = (int32_t)(e - entries) + 1;
    int32_t* at = &bucket[keyHash(e->texel, e->palette, e->indexed, e->w, e->h)];
    while (*at && *at != idx) at = &chain[*at - 1];
    if (*at == idx) *at = chain[idx - 1];
}
/* A Beetle pack's picture: zeroed memory of which only the pages that are written to take room. Most of a
 * battle sheet is empty (a fight's, 550 MB of pixels, hold 110 MB that show something). */
#ifdef _WIN32
#define PIXELS_MAPPED (1024u * 1024u) /* from this size on (Windows' heap gives such a block pages of its own) */
#else
#define PIXELS_MAPPED (256u * 1024u)
#endif
static uint8_t* pixelsNew(size_t bytes, size_t* mapped) {
    *mapped=0;
    if (bytes<PIXELS_MAPPED) return calloc(1,bytes);
#ifdef _WIN32
    void* p=calloc(1,bytes);
    if (!p) return NULL;
#else
    void* p=mmap(NULL,bytes,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    if (p==MAP_FAILED) return NULL;
#ifdef MADV_NOHUGEPAGE
    madvise(p,bytes,MADV_NOHUGEPAGE); /* (a huge page would hold many empty rows) */
#endif
#endif
    *mapped=bytes; return p;
}
static void pixelsFree(uint8_t* p, size_t mapped) {
#ifndef _WIN32
    if (p && mapped) { munmap(p,mapped); return; }
#endif
    (void)mapped; free(p);
}
/* No slot below freeHint is free (touched 0, not pending: what drop leaves). */
static int freeHint;
static void drop(Entry* e) {
    if (e->touched) { unchain(e); --stats.entries; }
    stats.bytes -= e->bytes;
    pixelsFree(e->rgba,e->mapped); free(e->indices); memset(e,0,sizeof(*e));
    if (e - entries < freeHint) freeHint = (int)(e - entries);
}
void texturePackSetGpu(int on) { gpuKeeps = on != 0; }
static uint64_t newRevision(void) { return UINT64_C(0x8000000000000000) | ++revision; }
static char* trim(char* s) {
    while (isspace((unsigned char)*s)) ++s;
    char* end = s + strlen(s);
    while (end > s && isspace((unsigned char)end[-1])) --end;
    *end = 0; return s;
}
/* Stream the indexes and pose files in blocks. Keep a CR's pending LF across
 * blocks and consume the rest of a long line before starting another record. */
typedef struct {
    FILE* file;
    char data[4096], *next, *end;
    int skipLF;
} PackReader;
static int packReaderOpen(PackReader* r, const char* path) {
    r->file=fopen(path,"rb");
    r->next=r->end=NULL; r->skipLF=0;
    return r->file!=NULL;
}
static int packReadLine(PackReader* r, char* line, size_t size) {
    size_t n=0;
    for (;;) {
        if (r->next==r->end) {
            size_t bytes=fread(r->data,1,sizeof(r->data),r->file);
            if (!bytes) {
                if (!n || ferror(r->file)) return 0;
                break;
            }
            r->next=r->end ? r->data : packTextStart(r->data,bytes);
            r->end=r->data+bytes;
            continue;
        }
        char c=*r->next++;
        if (r->skipLF) { r->skipLF=0; if (c=='\n') continue; }
        if (c=='\r' || c=='\n') { r->skipLF=c=='\r'; break; }
        if (n+1<size) line[n++]=c;
    }
    line[n]=0;
    return 1;
}
/* Strict line reader for palette records: reports truncation and embedded NUL bytes. */
static int packReadLineStrict(PackReader* r, char* line, size_t size, int* truncated, int* hasNul) {
    size_t n=0;
    if (truncated) *truncated=0;
    if (hasNul) *hasNul=0;
    for (;;) {
        if (r->next==r->end) {
            size_t bytes=fread(r->data,1,sizeof(r->data),r->file);
            if (!bytes) {
                if (!n || ferror(r->file)) return 0;
                break;
            }
            r->next=r->end ? r->data : packTextStart(r->data,bytes);
            r->end=r->data+bytes;
            continue;
        }
        char c=*r->next++;
        if (r->skipLF) { r->skipLF=0; if (c=='\n') continue; }
        if (c=='\r' || c=='\n') { r->skipLF=c=='\r'; break; }
        if (c=='\0') { if (hasNul) *hasNul=1; continue; }
        if (n+1<size) line[n++]=c;
        else if (truncated) *truncated=1;
    }
    line[n]=0;
    return 1;
}
static void metadata(void) {
    char path[sizeof(dir)+32], data[8193];
    snprintf(path,sizeof(path),"%s/pack.ini",dir);
    SDL_IOStream* io = SDL_IOFromFile(path,"rb");
    if (!io) return; /* Optional; PNG keys are sufficient. */
    Sint64 size = SDL_GetIOSize(io);
    if (size < 0 || size > 8192 || SDL_ReadIO(io,data,(size_t)size) != (size_t)size) {
        snprintf(stats.message,sizeof(stats.message),"Ignoring unreadable or oversized pack.ini");
        SDL_CloseIO(io); return;
    }
    SDL_CloseIO(io); data[size] = 0;
    char* cursor = packTextStart(data,(size_t)size), *line;
    while ((line=packTextLine(&cursor))) {
        char* s = trim(line), *eq = strchr(s,'=');
        if (*s != '#' && *s != ';' && eq) {
            *eq++ = 0;
            if (!strcmp(trim(s),"name")) snprintf(stats.name,sizeof(stats.name),"%s",trim(eq));
            else if (!strcmp(s,"author")) snprintf(stats.author,sizeof(stats.author),"%s",trim(eq));
            else if (!strcmp(s,"rect_keys")) rectKeys = SDL_strcasecmp(trim(eq),"no") != 0;
            else if (!strcmp(s,"cache_mb")) {
                long mb = strtol(trim(eq), NULL, 10);
                packBytes = (size_t)(mb < 32 ? 32 : mb > 1024 ? 1024 : mb) * 1024u * 1024u;
            }
            else if (!strcmp(s,"crop_mb")) {   /* 8x field pages crop to 64x the patch pixels */
                long mb = strtol(trim(eq), NULL, 10);
                cropLimit = (size_t)(mb < 96 ? 96 : mb > 1024 ? 1024 : mb) * 1024u * 1024u;
            }
        }
    }
}
static void beetleNamesFree(void);
static void beetleTell(int now);
void texturePackShutdown(void) {
    texturePackReport();   /* the counters go with the entries (libgpu.c's quit) */
    beetleTell(1);
    loaderStop();
    if (bstats.enabled && (cpuTimingFromEnv() || settingsGet("beetle_pack_log"))) {
        BeetleStats b; beetleStats(&b);
        fprintf(stderr,"beetle pack: %llu images loaded (%llu again), %llu missing, %llu invalid; %llu uploads named, %d owning texels; "
                "%llu request walks (%.1f ms in all): %llu one image, %llu composites made, %llu kept (%llu evicted, %zu MB now), %llu without a palette name; %llu draws; "
                "%llu images decoded as their uploads came, %llu of them before their first draw, %llu during it, %llu at first without room (cache budget); "
                "VRAM looked through %llu times (%.1f ms in all), %llu uploads found\n",
                (unsigned long long)bstats.loads,(unsigned long long)bstats.again,(unsigned long long)bstats.misses,(unsigned long long)bstats.invalid,
                (unsigned long long)b.uploads,b.slots,(unsigned long long)b.walks,b.walkNs*1e-6,(unsigned long long)b.singles,
                (unsigned long long)b.composites,(unsigned long long)b.compositeReuses,(unsigned long long)b.compositeEvictions,b.compositeBytes>>20,
                (unsigned long long)b.paletteMissing,(unsigned long long)b.draws,
                (unsigned long long)bstats.ahead,(unsigned long long)bstats.aheadReady,(unsigned long long)bstats.aheadLate,(unsigned long long)bstats.aheadLeft,
                (unsigned long long)b.searches,b.searchNs*1e-6,(unsigned long long)b.found);
    }
    beetleFindStop();
    beetleNamesFree(); beetleDir[0]=0; memset(&bstats,0,sizeof(bstats)); beetleBytes=0;
    beetleTrackEnable(0); beetleNameLogOpen(NULL);
    posesClear();
    spriteIndexFree();
    cropsReset();
    animatedFree();
    for (int i=0;i<PACK_SLOTS;++i) drop(&entries[i]);
    memset(&stats,0,sizeof(stats)); loaded=0; root[0]=dir[0]=0;
}
#define CELL_MEMO 4096
static struct { uint64_t key; uint8_t found, valid; } cellMemo[CELL_MEMO];
static struct { uint64_t key; uint8_t valid, found, a, b, c, e; } probeMemo[CELL_MEMO];
/* ---- field sprite poses (texturePoseGet) ---------------------------------------------------
 * <spriteDir>/poses/<key>.pose ("size W H", "quad a0 b0 a1 b1 a2 b2") and <key>.indices.png beside
 * it: decoded on the pose loader threads (the room preload, above: poses.tsv) or, for a pose not
 * queued or not decoded yet, on the game thread at its first draw. Kept by key, missing ones too,
 * within the sprite pack's pack.ini cache_mb (the poses' index maps): the least recently drawn of
 * the earlier rooms' make way for a room's; a pose drawn in this or the last ordering table
 * (widePoseSerial) is never dropped, as gp0.c keeps the pointer for the table's passes. */
#define POSE_SLOTS 8192                       /* poses and known misses (a Lahan room ~1200, a party doll up to 1700) */
#define POSE_HASH 8192
#define POSE_BYTES (512u * 1024u * 1024u)     /* default; the sprite pack's pack.ini cache_mb */
#define POSE_THREADS 4                        /* at most; a quarter of the logical cores (a Lahan room's 1900 poses in ~25 vblanks) */
typedef struct { int status; SpritePose pose; uint8_t* indices; uint32_t* ownPalette; } PoseRead; /* status 1 loaded, 0 no .pose, -1 invalid */
/* Each directed pair owns one motion field, or two when there is a real
 * middle drawing. Only materialise fractions the game has actually drawn. */
typedef struct PosePhase {
    struct PosePhase* next;
    unsigned step, ticks;
    SpritePose pose;
    uint8_t pixels[];
} PosePhase;
typedef struct { PoseGrid grid; PosePhase* phases; } PoseFlow;
typedef struct MotionJob {
    struct MotionJob* next;
    int slot, leg, w, h;
    uint64_t serial;
    SDL_AtomicInt cancel;
    SpritePose a, b;
    uint8_t *aIndices, *bIndices;
    uint32_t aPal[256], bPal[256];
    PoseGrid grid;
    int ok;
} MotionJob;
typedef struct PoseJob { struct PoseJob* next; int slot; uint64_t serial, key; size_t estimate; SDL_AtomicInt cancel; PoseRead r; } PoseJob;
typedef struct {
    uint64_t key, touched, serial;
    unsigned used;     /* widePoseSerial() at its last draw */
    int state;         /* 0 empty, 1 loaded, 2 missing, 3 queued for a pose loader */
    size_t bytes;
    SpritePose pose, nativeCells;
    PoseJob* job;      /* state 3 */
    PoseFlow* flow[2];
    MotionJob* motionJob[2];
    int motion;        /* 0 unchecked, -1 cut, 1 direct, 2 through a drawing */
    int noCells;       /* missing pose that cannot be assembled for motion */
} PoseSlot;
static PoseSlot poses[POSE_SLOTS];
static int32_t poseBucket[POSE_HASH], poseChain[POSE_SLOTS], poseFree[POSE_SLOTS]; /* chains: index + 1, 0 end */
static int poseFreeCount=-1;                  /* -1: the free list not made yet */
static size_t poseBytes, posePendingBytes, posePeak, poseLimit=POSE_BYTES, motionBytes;
static uint64_t poseClock, poseSerials, poseRoomMark;
static unsigned poseRoom;                     /* rooms preloaded so far (partPoseRoom) */
static SDL_Mutex* poseLock; static SDL_Condition* poseWake; static SDL_Thread* poseThreads[POSE_THREADS];
static PoseJob *poseTodo, **poseTodoTail=&poseTodo, *poseDone; static SDL_AtomicInt poseReady; static int poseQuit;
static MotionJob *motionTodo, **motionTodoTail=&motionTodo, *motionDone;
static SDL_AtomicInt motionReady, motionInFlight;
unsigned widePoseSerial(void) __attribute__((weak)); /* wide.c; standalone GPU tests have none */
static unsigned poseNow(void) { return widePoseSerial ? widePoseSerial() : 0; }
static int poseHeld(const PoseSlot* s, unsigned now) { return s->bytes && now-s->used<2; }
static uint32_t poseHash(uint64_t key) { return (uint32_t)((key^(key>>33))*UINT64_C(0xFF51AFD7ED558CCD)>>40)&(POSE_HASH-1); }
static PoseSlot* poseFind(uint64_t key) {
    for (int32_t i=poseBucket[poseHash(key)];i;i=poseChain[i-1]) if (poses[i-1].key==key) return &poses[i-1];
    return NULL;
}
static void poseFreeMotion(PoseSlot* s) {
    size_t bytes=0;
    for (int i=0; i<2; ++i) {
        if (s->motionJob[i]) {
            SDL_SetAtomicInt(&s->motionJob[i]->cancel,1);
            s->motionJob[i]=NULL;
        }
        if (s->flow[i]) {
            PosePhase* phase=s->flow[i]->phases;
            while (phase) {
                PosePhase* next=phase->next;
                bytes+=sizeof(*phase)+(size_t)phase->pose.w*phase->pose.h*MOTION_SCALE*MOTION_SCALE;
                free(phase);
                phase=next;
            }
            bytes+=sizeof(PoseFlow);
            free(s->flow[i]);
            s->flow[i]=NULL;
        }
    }
    s->bytes-=bytes;
    poseBytes-=bytes;
    motionBytes-=bytes;
}

static void poseDrop(PoseSlot* s) {
    int32_t idx=(int32_t)(s-poses)+1, *at=&poseBucket[poseHash(s->key)];
    while (*at && *at!=idx) at=&poseChain[*at-1];
    if (*at==idx) *at=poseChain[idx-1];
    if (s->job) SDL_SetAtomicInt(&s->job->cancel,1);
    poseFreeMotion(s);
    if (s->state==1) ++stats.poseEvictions;
    poseBytes-=s->bytes;
    free((void*)s->pose.indices); memset(s,0,sizeof(*s));
    poseFree[poseFreeCount++]=idx-1;
}
/* Pose pixels down by `need` bytes: the earlier rooms' (touched before this room's preload), least
 * recently used first, never one held (poseHeld). The freed bytes. */
static int touchedOrder(const void* x, const void* y) {
    uint64_t a=poses[*(const int32_t*)x].touched, b=poses[*(const int32_t*)y].touched;
    return a<b ? -1 : a>b;
}
/* Discard recomputable phases before dropping any original drawings,
 * even when the phases were built in this room. */
static size_t motionEvict(size_t need) {
    if (!motionBytes || !need) return 0;
    static int32_t order[POSE_SLOTS];
    unsigned now=poseNow(); int n=0; size_t before=motionBytes;
    for (int i=0; i<POSE_SLOTS; ++i) {
        PoseSlot* s=&poses[i];
        if ((s->flow[0] || s->flow[1]) && !poseHeld(s,now)) order[n++]=i;
    }
    qsort(order,(size_t)n,sizeof(order[0]),touchedOrder);
    for (int i=0; i<n && before-motionBytes<need; ++i) poseFreeMotion(&poses[order[i]]);
    return before-motionBytes;
}

static size_t poseEvict(size_t need) {
    static int32_t order[POSE_SLOTS];
    unsigned now=poseNow(); int n=0; size_t freed=motionEvict(need);
    if (freed>=need) return freed;
    for (int i=0;i<POSE_SLOTS;++i)
        if (poses[i].bytes && poses[i].touched<poseRoomMark && !poseHeld(&poses[i],now)) order[n++]=i;
    qsort(order,(size_t)n,sizeof(order[0]),touchedOrder);
    for (int i=0;i<n && freed<need;++i) { freed+=poses[order[i]].bytes; poseDrop(&poses[order[i]]); }
    return freed;
}
static PoseSlot* poseNew(uint64_t key) {
    if (poseFreeCount<0) { poseFreeCount=0; for (int i=POSE_SLOTS-1;i>=0;--i) poseFree[poseFreeCount++]=i; }
    if (!poseFreeCount) {   /* every slot used: the least recently used one not held */
        unsigned now=poseNow(); PoseSlot* victim=NULL;
        for (int i=0;i<POSE_SLOTS;++i) if ((poses[i].state==1 || poses[i].state==2) && !poseHeld(&poses[i],now) &&
                                             (!victim || poses[i].touched<victim->touched)) victim=&poses[i];
        if (!victim) return NULL;
        poseDrop(victim);
    }
    PoseSlot* s=&poses[poseFree[--poseFreeCount]];
    memset(s,0,sizeof(*s));
    s->key=key; s->touched=++poseClock; s->used=poseNow()-2; s->serial=++poseSerials;
    uint32_t h=poseHash(key); poseChain[s-poses]=poseBucket[h]; poseBucket[h]=(int32_t)(s-poses)+1;
    return s;
}
/* The corners a pose can have: a figure of at most 256 texels, seen from a reference part whose at most
 * 256 texels are drawn at least a pixel wide. Past that, or not finite, the quad's positions can leave
 * the range of int, which the picture recorder converts them to (gp0InterpolationSpans). */
#define POSE_CORNER 65536.0f
static int poseCornersValid(const SpritePose* p) {
    for (int i=0;i<3;++i)
        if (!(p->a[i]>=-POSE_CORNER && p->a[i]<=POSE_CORNER && p->b[i]>=-POSE_CORNER && p->b[i]<=POSE_CORNER)) return 0;   /* a NaN too */
    return 1;
}
/* Parse 15..255 six-digit hex RGB entries for indices 1..N (index 0 stays transparent). */
static int parseHexPalette(const char* s, uint32_t out[256], int* outSize) {
    out[0] = 0;
    int n = 0;
    for (;;) {
        while (*s && isspace((unsigned char)*s)) ++s;
        if (!*s) break;
        if (n >= 255) return 0;
        if (*s == '#') ++s;
        uint32_t rgb = 0;
        for (int k = 0; k < 6; ++k) {
            unsigned char c = (unsigned char)s[k];
            uint32_t d;
            if (c >= '0' && c <= '9') d = (uint32_t)(c - '0');
            else if (c >= 'a' && c <= 'f') d = (uint32_t)(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') d = (uint32_t)(c - 'A' + 10);
            else return 0;
            rgb = (rgb << 4) | d;
        }
        s += 6;
        if (*s && !isspace((unsigned char)*s)) return 0;
        uint32_t r = (rgb >> 16) & 255u, g = (rgb >> 8) & 255u, b = rgb & 255u;
        out[++n] = r | (g << 8) | (b << 16) | (255u << 24);
    }
    if (n < 15) return 0;
    *outSize = n + 1;
    return 1;
}
static int celKeyOrder(const void* x, const void* y) {
    uint64_t a = spriteCels[*(const int*)x].texel, b = spriteCels[*(const int*)y].texel;
    return a < b ? -1 : a > b;
}
/* Resolve an owned cel palette across all parts owning `texel`. Require full
 * agreement when multiple actors share a cel key; reject ambiguous overrides. */
static const uint32_t* spriteCelPalette(uint64_t texel, int* outSize) {
    if (outSize) *outSize = 0;
    if (!spriteCelByKey || !spriteCelCount || !partPalettes) return NULL;
    int lo = 0, hi = spriteCelCount;
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (spriteCels[spriteCelByKey[mid]].texel < texel) lo = mid + 1;
        else hi = mid;
    }
    if (lo >= spriteCelCount || spriteCels[spriteCelByKey[lo]].texel != texel) return NULL;
    const uint32_t* found = NULL;
    int foundSz = 0, missing = 0;
    for (int i = lo; i < spriteCelCount && spriteCels[spriteCelByKey[i]].texel == texel; ++i) {
        int p = spriteCels[spriteCelByKey[i]].part;
        const uint32_t* pal = (p >= 0 && p < SPRITE_PARTS && partPaletteSize[p]) ? partPalettes[p] : NULL;
        int sz = pal ? (int)partPaletteSize[p] : 0;
        if (!pal) { missing = 1; continue; }
        if (!found) { found = pal; foundSz = sz; }
        else if (found != pal || foundSz != sz) return NULL; /* conflicting owners */
    }
    if (!found || missing) return NULL;
    if (outSize) *outSize = foundSz;
    return found;
}
static const uint32_t* spritePosePartPalette(uint64_t key, int* outSize) {
    if (outSize) *outSize = 0;
    if (!spritePoseByKey || !spritePoseCount || !partPalettes) return NULL;
    int lo = 0, hi = spritePoseCount;
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (spritePoses[spritePoseByKey[mid]].key < key) lo = mid + 1;
        else hi = mid;
    }
    if (lo >= spritePoseCount || spritePoses[spritePoseByKey[lo]].key != key) return NULL;
    const uint32_t* found = NULL;
    int foundSz = 0, missing = 0;
    for (int i = lo; i < spritePoseCount && spritePoses[spritePoseByKey[i]].key == key; ++i) {
        int p = spritePoses[spritePoseByKey[i]].part;
        const uint32_t* pal = (p >= 0 && p < SPRITE_PARTS && partPaletteSize[p]) ? partPalettes[p] : NULL;
        int sz = pal ? (int)partPaletteSize[p] : 0;
        if (!pal) { missing = 1; continue; }
        if (!found) { found = pal; foundSz = sz; }
        else if (found != pal || foundSz != sz) return NULL;
    }
    if (!found || missing) return NULL;
    if (outSize) *outSize = foundSz;
    return found;
}
/* One pose's files (any thread: spriteDir is fixed while the loaders run). */
static void poseRead(uint64_t key, PoseRead* r) {
    memset(r,0,sizeof(*r));
    char path[sizeof(spriteDir)+64], line[4096], name[17];
    snprintf(name,sizeof(name),"%016" PRIx64,key);
    snprintf(path,sizeof(path),"%s/poses/%s.pose",spriteDir,name);
    PackReader in;
    if (!packReaderOpen(&in,path)) return;
    SpritePose p={0}; int got=0, badPal=0, seenPal=0, lineNo=0;
    uint32_t palBuf[256]; int palSz=0;
    int truncated=0, hasNul=0;
    while (packReadLineStrict(&in,line,sizeof(line),&truncated,&hasNul)) {
        ++lineNo;
        if (truncated || hasNul) {
            fprintf(stderr,"sprite pose: %s:%d: %s line\n",path,lineNo,hasNul?"NUL byte in":"truncated");
            badPal=1; break;
        }
        if (sscanf(line,"size %d %d",&p.w,&p.h)==2) got|=1;
        else if (sscanf(line,"quad %f %f %f %f %f %f",&p.a[0],&p.b[0],&p.a[1],&p.b[1],&p.a[2],&p.b[2])==6) got|=2;
        else if (!strncmp(line,"palette",7) && (line[7]==' ' || line[7]=='\t')) {
            if (seenPal || !parseHexPalette(line+8,palBuf,&palSz)) {
                fprintf(stderr,"sprite pose: %s:%d: %s palette\n",path,lineNo,seenPal?"duplicate":"invalid");
                badPal=1;
            }
            seenPal=1;
        }
    }
    fclose(in.file);
    r->status=-1;
    if (got!=3 || badPal || p.w<1 || p.h<1 || p.w>256 || p.h>256 || !poseCornersValid(&p)) { fprintf(stderr,"sprite pose: invalid %s\n",path); return; }
    if (seenPal && palSz > 0) {
        r->ownPalette = malloc((size_t)palSz * sizeof(uint32_t));
        if (!r->ownPalette) return;
        memcpy(r->ownPalette, palBuf, (size_t)palSz * sizeof(uint32_t));
        p.paletteSize = palSz;
    } else {
        int partSz = 0;
        const uint32_t* partPal = spritePosePartPalette(key, &partSz);
        if (partPal && partSz > 0) { p.palette = partPal; p.paletteSize = partSz; }
    }
    SDL_PathInfo info;
    int found=packPngFile(path,sizeof(path),spriteDir,"/poses/",name,".indices",&info);
    SDL_Surface* image=found>0?texturePackDecodePng(path,&info,p.w,p.h,&p.scale):NULL;
    if (!image) { free(r->ownPalette); r->ownPalette=NULL; fprintf(stderr,"sprite pose: %s %s\n",found?"invalid":"missing",path); return; }
    size_t count=(size_t)image->w*image->h;
    uint8_t* idx=malloc(count); int ok=idx!=NULL;
    int maxIdx = p.paletteSize > 0 ? p.paletteSize : 16;
    for (int y=0;ok && y<image->h;++y) for (int x=0;x<image->w;++x) {
        uint8_t* q=(uint8_t*)image->pixels+(size_t)y*image->pitch+x*4;
        if (q[0]!=q[1] || q[0]!=q[2] || q[3]!=255 || q[0]>=maxIdx) { ok=0; break; }
        idx[(size_t)y*image->w+x]=q[0];
    }
    SDL_DestroySurface(image);
    if (!ok) { free(idx); free(r->ownPalette); r->ownPalette=NULL; fprintf(stderr,"sprite pose: invalid indices in %s\n",path); return; }
    p.indices=idx; r->pose=p; r->indices=idx; r->status=1;
}
static void poseInstall(PoseSlot* s, PoseRead* r) {
    s->job=NULL;
    if (r->status!=1) { free(r->ownPalette); r->ownPalette=NULL; s->state=2; return; }
    if (r->ownPalette) {
        const uint32_t* interned = ownedPaletteIntern(r->ownPalette, r->pose.paletteSize);
        free(r->ownPalette); r->ownPalette=NULL;
        if (!interned) { free(r->indices); r->indices=NULL; s->state=2; return; }
        r->pose.palette = interned;
    }
    s->pose=r->pose; s->pose.revision=newRevision(); r->indices=NULL;
    s->bytes=(size_t)s->pose.w*s->pose.h*s->pose.scale*s->pose.scale;
    poseBytes+=s->bytes; s->state=1; ++stats.poseLoads;
    if (poseBytes+posePendingBytes>poseLimit) poseEvict(poseBytes+posePendingBytes-poseLimit);
    if (poseBytes>posePeak) posePeak=poseBytes;
}
static int motionRoom(size_t need);
static int SDLCALL poseLoaderMain(void* unused) {
    (void)unused;
    MotionScratch* scratch=NULL;
    SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
    SDL_LockMutex(poseLock);
    for (;;) {
        while (!poseTodo && !motionTodo && !poseQuit) SDL_WaitCondition(poseWake,poseLock);
        if (poseQuit) break;
        if (poseTodo) {
            PoseJob* j=poseTodo; poseTodo=j->next; if (!poseTodo) poseTodoTail=&poseTodo;
            SDL_UnlockMutex(poseLock);
            if (!SDL_GetAtomicInt(&j->cancel)) poseRead(j->key,&j->r);   /* drawn meanwhile: decoded on the game thread */
            SDL_LockMutex(poseLock);
            j->next=poseDone; poseDone=j; SDL_AddAtomicInt(&poseReady,1);
        } else if (motionTodo) {
            MotionJob* mj=motionTodo; motionTodo=mj->next; if (!motionTodo) motionTodoTail=&motionTodo;
            SDL_UnlockMutex(poseLock);
            if (!SDL_GetAtomicInt(&mj->cancel)) {
                if (!scratch) scratch=malloc(sizeof(*scratch));
                if (scratch) {
                    motionTrack(mj->grid,&mj->a,&mj->b,mj->w,mj->h,scratch);
                    mj->ok=1;
                }
            }
            SDL_LockMutex(poseLock);
            mj->next=motionDone; motionDone=mj; SDL_AddAtomicInt(&motionReady,1);
        }
    }
    SDL_UnlockMutex(poseLock);
    free(scratch);
    return 0;
}
static void posesStop(void) {
    if (!poseLock) return;
    SDL_LockMutex(poseLock); poseQuit=1; SDL_BroadcastCondition(poseWake); SDL_UnlockMutex(poseLock);
    for (int i=0;i<POSE_THREADS;++i) if (poseThreads[i]) { SDL_WaitThread(poseThreads[i],NULL); poseThreads[i]=NULL; }
    poseQuit=0;
    for (PoseJob* l[2]={poseTodo,poseDone}, **p=l; p<l+2; ++p) while (*p) { PoseJob* j=*p; *p=j->next; free(j->r.indices); free(j->r.ownPalette); free(j); }
    poseTodo=poseDone=NULL; poseTodoTail=&poseTodo; SDL_SetAtomicInt(&poseReady,0); posePendingBytes=0;
    for (MotionJob* ml[2]={motionTodo,motionDone}, **mp=ml; mp<ml+2; ++mp) while (*mp) { MotionJob* mj=*mp; *mp=mj->next; free(mj->aIndices); free(mj->bIndices); free(mj); }
    motionTodo=motionDone=NULL; motionTodoTail=&motionTodo; SDL_SetAtomicInt(&motionReady,0); SDL_SetAtomicInt(&motionInFlight,0);
}
/* The finished decodes and motion fields, installed (game thread). */
static void posePoll(void) {
    if (!poseLock) return;
    if (SDL_GetAtomicInt(&poseReady)) {
        SDL_LockMutex(poseLock); PoseJob* done=poseDone; poseDone=NULL; SDL_SetAtomicInt(&poseReady,0); SDL_UnlockMutex(poseLock);
        while (done) {
            PoseJob* j=done; done=j->next;
            posePendingBytes-=j->estimate<=posePendingBytes?j->estimate:posePendingBytes;
            PoseSlot* s=&poses[j->slot];
            if (s->state==3 && s->job==j && s->serial==j->serial) { poseInstall(s,&j->r); if (s->state==1) ++stats.poseLoader; }
            free(j->r.indices); free(j->r.ownPalette); free(j);
        }
    }
    if (SDL_GetAtomicInt(&motionReady)) {
        SDL_LockMutex(poseLock); MotionJob* mdone=motionDone; motionDone=NULL; SDL_SetAtomicInt(&motionReady,0); SDL_UnlockMutex(poseLock);
        while (mdone) {
            MotionJob* mj=mdone; mdone=mj->next;
            SDL_AddAtomicInt(&motionInFlight,-1);
            PoseSlot* s=&poses[mj->slot];
            if (s->serial==mj->serial && s->motionJob[mj->leg]==mj) {
                s->motionJob[mj->leg]=NULL;
                if (mj->ok && !s->flow[mj->leg] && motionRoom(sizeof(PoseFlow))) {
                    PoseFlow* flow=malloc(sizeof(*flow));
                    if (flow) {
                        memcpy(flow->grid,mj->grid,sizeof(flow->grid));
                        flow->phases=NULL;
                        s->flow[mj->leg]=flow;
                        s->bytes+=sizeof(PoseFlow); poseBytes+=sizeof(PoseFlow); motionBytes+=sizeof(PoseFlow);
                        if (poseBytes>posePeak) posePeak=poseBytes;
                    }
                }
            }
            free(mj->aIndices); free(mj->bIndices); free(mj);
        }
    }
}
/* The pose loaders, started with the first poses queued; the number running. */
static int posesStart(void) {
    if (!poseLock) { poseLock=SDL_CreateMutex(); poseWake=SDL_CreateCondition(); }
    if (!poseLock || !poseWake) return 0;
    int running=0, want=SDL_GetNumLogicalCPUCores()/4;
    want=want<1?1:want>POSE_THREADS?POSE_THREADS:want;
    for (int i=0;i<want;++i) {
        if (!poseThreads[i]) poseThreads[i]=hostThreadCreate(poseLoaderMain,"sprite-pose-loader",NULL);
        running+=poseThreads[i]!=NULL;
    }
    return running;
}
/* Queued poses go to the loaders in one hand-over (the list from head, its last next at *tail). */
static void posesQueue(PoseJob* head, PoseJob** tail) {
    if (!head) return;
    SDL_LockMutex(poseLock);
    *poseTodoTail=head; poseTodoTail=tail;
    SDL_BroadcastCondition(poseWake); SDL_UnlockMutex(poseLock);
}
/* Derived images share the pose budget, but never displace an original
 * drawing. Reclaim idle transitions first, including in the current room. */
static int motionRoom(size_t need) {
    size_t cap=poseLimit/8;
    if (need>cap || poseBytes-motionBytes+posePendingBytes+need>poseLimit) return 0;
    size_t available=SDL_min(cap,poseLimit-(poseBytes-motionBytes)-posePendingBytes);
    if (motionBytes+need<=available) return 1;
    size_t excess=motionBytes+need-available;
    return motionEvict(excess)>=excess;
}

/* Every pose of these parts (indices into spritePartNames) queued for the loaders, a pose of each part
 * in turn (each actor's first poses come first); the ones already here are touched (this room keeps
 * them). Earlier rooms' poses make way within the budget; what still does not fit is left out (its
 * first draw decodes it). */
static void posesQueueParts(const int* parts, int n) {
    if (!n || !posesStart()) return;
    size_t need=0;
    for (int i=0;i<n;++i) for (int k=0;k<partPoseCount[parts[i]];++k) {
        const SpritePoseRow* r=&spritePoses[partPoseFirst[parts[i]]+k];
        PoseSlot* s=poseFind(r->key);
        if (s) s->touched=++poseClock;
        else need+=(size_t)r->w*r->h*r->scale*r->scale;
    }
    if (poseBytes+posePendingBytes+need>poseLimit) poseEvict(poseBytes+posePendingBytes+need-poseLimit);
    PoseJob *head=NULL, **tail=&head;
    for (int k=0,more=1; more; ++k) {
        more=0;
        for (int i=0;i<n;++i) {
            if (k>=partPoseCount[parts[i]]) continue;
            more=1;
            const SpritePoseRow* r=&spritePoses[partPoseFirst[parts[i]]+k];
            if (poseFind(r->key)) continue;   /* here, queued, a known miss, or in two parts */
            size_t estimate=(size_t)r->w*r->h*r->scale*r->scale;
            if (poseBytes+posePendingBytes+estimate>poseLimit) { ++stats.poseSkipped; continue; }
            PoseJob* j=calloc(1,sizeof(*j)); PoseSlot* s=j?poseNew(r->key):NULL;
            if (!s) { free(j); ++stats.poseSkipped; continue; }
            s->state=3; s->job=j;
            j->slot=(int)(s-poses); j->serial=s->serial; j->key=r->key; j->estimate=estimate;
            posePendingBytes+=estimate; ++stats.posePreloads;
            *tail=j; tail=&j->next;
        }
    }
    posesQueue(head,tail);
}
static int poseRow(uint64_t key) {
    int lo=0, hi=spritePoseCount;
    while (lo<hi) { int mid=(lo+hi)/2; if (spritePoses[spritePoseByKey[mid]].key<key) lo=mid+1; else hi=mid; }
    return lo;
}

/* A key may belong to several actors. An unlinked pair needs a common
 * owner in an indexed pack, even if two lookalikes use the same CLUT. */
static int poseSamePart(uint64_t from, uint64_t to) {
    if (!spritePoseCount) return 1;
    int first=poseRow(to);
    for (int i=poseRow(from); i<spritePoseCount && spritePoses[spritePoseByKey[i]].key==from; ++i)
        for (int j=first; j<spritePoseCount && spritePoses[spritePoseByKey[j]].key==to; ++j)
            if (spritePoses[spritePoseByKey[i]].part==spritePoses[spritePoseByKey[j]].part) return 1;
    return 0;
}

/* A pose drawn that no preload asked for: the rest of its parts' poses (a scene's actor, a doll with
 * no NPC slot), once a room. */
static void poseFirstSight(uint64_t key) {
    if (!spritePreloadOn || !spritePoseCount) return;
    int parts[8], n=0;
    for (int i=poseRow(key);i<spritePoseCount && n<8 && spritePoses[spritePoseByKey[i]].key==key;++i) {
        int part=spritePoses[spritePoseByKey[i]].part;
        if (partPoseRoom[part]==poseRoom+1) continue;
        partPoseRoom[part]=poseRoom+1; parts[n++]=part;
        ++stats.posePartsSeen;
    }
    posesQueueParts(parts,n);
}
static void posesClear(void) {
    posesStop();
    for (int i=0;i<POSE_SLOTS;++i) {
        poseFreeMotion(&poses[i]);
        free((void*)poses[i].pose.indices);
    }
    memset(poses,0,sizeof(poses)); memset(poseBucket,0,sizeof(poseBucket));
    poseFreeCount=-1; poseBytes=posePendingBytes=motionBytes=0;
}
/* The pack files into the page cache, in the background, as the packs are chosen: sprite
 * poses, glyphs, Cel UI and portraits are read on the game thread at their first draw, and a
 * file the system no longer holds in memory there was a disk read in the middle of a frame
 * (a battle's first poses after a while away: 40-100 ms stalls, the sound starved;).
 * The kernel reads ahead (posix_fadvise WILLNEED), at idle I/O priority. The field pages are
 * not warmed: they load on their own thread, and their 0.5 GB read at start competed with the
 * disc image's reads (XA music stalled). Linux only; elsewhere a no-op. */
typedef struct { int count; char paths[6][PATH_BYTES+64]; } WarmList;
#ifdef __linux__
static SDL_EnumerationResult SDLCALL warmEntry(void* user, const char* dirname, const char* name) {
    (void)user;
    char path[PATH_BYTES*2+64];
    snprintf(path,sizeof(path),"%s%s",dirname,name);
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(path,&info)) return SDL_ENUM_CONTINUE;
    if (info.type==SDL_PATHTYPE_DIRECTORY) SDL_EnumerateDirectory(path,warmEntry,NULL);
    else if (info.type==SDL_PATHTYPE_FILE) {
        int fd=open(path,O_RDONLY|O_CLOEXEC);
        if (fd>=0) { posix_fadvise(fd,0,0,POSIX_FADV_WILLNEED); close(fd); }
    }
    return SDL_ENUM_CONTINUE;
}
static int SDLCALL warmMain(void* data) {
    WarmList* list=data;
    /* out of the game's way: idle I/O class (the disc image's reads come first) and the lowest
     * CPU priority */
    syscall(SYS_ioprio_set, 1 /* IOPRIO_WHO_PROCESS: this thread */, 0, (3 << 13) /* IOPRIO_CLASS_IDLE */);
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 19);
    for (int i=0;i<list->count;++i) SDL_EnumerateDirectory(list->paths[i],warmEntry,NULL);
    free(list);
    return 0;
}
#endif
static void warmPacks(const char* const* dirs, int count) {
#ifdef __linux__
    static char last[sizeof(((WarmList*)0)->paths)];
    WarmList* list=calloc(1,sizeof(*list)); if (!list) return;
    for (int i=0;i<count && list->count<6;++i)
        if (dirs[i] && dirs[i][0]) snprintf(list->paths[list->count++],sizeof(list->paths[0]),"%s",dirs[i]);
    if (!memcmp(last,list->paths,sizeof(last))) { free(list); return; }   /* already warmed */
    memcpy(last,list->paths,sizeof(last));
    SDL_Thread* t=hostThreadCreate(warmMain,"pack-warmup",list);
    if (t) SDL_DetachThread(t); else free(list);
#else
    (void)dirs; (void)count;
#endif
}

/* The sprite pack's pack.ini: cache_mb=N (64..4096), the pose cache's budget (the index maps of the
 * poses kept; default 512: a room's NPCs and a party of three, at 8x). */
static void spriteMetadata(void) {
    char path[sizeof(spriteRoot)+16], line[256];
    snprintf(path,sizeof(path),"%s/pack.ini",spriteRoot);
    PackReader in;
    if (!packReaderOpen(&in,path)) return;
    while (packReadLine(&in,line,sizeof(line))) {
        char* s=trim(line), *eq=strchr(s,'=');
        if (*s=='#' || *s==';' || !eq) continue;
        *eq++=0;
        if (!strcmp(trim(s),"cache_mb")) {
            long mb=strtol(trim(eq),NULL,10);
            poseLimit=(size_t)(mb<64?64:mb>4096?4096:mb)*1024u*1024u;
        }
    }
    fclose(in.file);
}
static void beetleReload(void);
void texturePackReload(void) {
    memset(cellMemo,0,sizeof(cellMemo)); memset(probeMemo,0,sizeof(probeMemo)); posesClear(); /* another library root: probe again */
    ++generation;
    {   /* read again too, as the libraries' folders below are: another folder, or a pack put there since */
        loaded=1; root[0]=0;
        settingsDescribe("texture_pack","PNG pack root (contains SLUS-00664 or SLPS-01160); default texture-packs beside the executable (3D textures -> Cel 8x: the field texture library); none disables; enhanced display only");
        const char* s=settingsGet("texture_pack");
        rootChosen=s!=NULL;
        if (s && strlen(s) < sizeof(root)) snprintf(root,sizeof(root),"%s",s);
        else if (s) fprintf(stderr,"texture pack: root path too long\n");
    }
    beetleTell(1);
    loaderStop();   /* its finished loads would name entries dropped here */
    cropsReset();
    animatedFree();
    for (int i=0;i<PACK_SLOTS;++i) drop(&entries[i]);
    memset(&stats,0,sizeof(stats)); dir[0]=0; rectKeys=1; packBytes=PACK_BYTES; cropLimit=CROP_BYTES; roomCount=0; roomField=-2;
    roomSerial=0; roomDrawn=roomOver=0; roomWaitNs=0;
    {
        const char* sync=settingsGet("texture_pack_sync");   /* XG_TEXTURE_PACK_SYNC=1: a debug switch, no menu row */
        pageSyncAlways=sync && !strcmp(sync,"1");
        const char* early=settingsGet("texture_pack_room_preload");
        roomPreloadAtLoad=!(early && !strcmp(early,"0"));
        const char* wait=settingsGet("texture_pack_room_wait_ms");
        long ms=wait?strtol(wait,NULL,10):-1;
        roomWaitLimitNs=ms<0?ROOM_WAIT_NS:(uint64_t)(ms>1000?1000:ms)*1000000u;
    }
    settingsDescribe("glyph_packs","HD lettering library; default glyph-packs beside the executable; none keeps native glyphs");
    const char* glyphRoot=settingsGet("glyph_packs");
    glyphDir[0]=0;
    if(!glyphRoot){char glyphRootDir[PATH_BYTES];enginePackDir("glyph-packs",glyphRootDir,sizeof(glyphRootDir));texturePackVersionDir(glyphRootDir,glyphDir,sizeof(glyphDir));}
    if(glyphDir[0])fprintf(stderr,"glyph packs: %s\n",glyphDir);
    else if(strlen(glyphRoot)<PATH_BYTES && SDL_strcasecmp(glyphRoot,"none"))texturePackVersionDir(glyphRoot,glyphDir,sizeof(glyphDir));
    if(glyphDir[0] && !isDirectory(glyphDir))glyphDir[0]=0;
    settingsDescribe("sprite_packs","Field sprite cel library (Sprites -> Cel 8x); default sprite-packs beside the executable; none keeps native sprites");
    const char* spriteSetting=settingsGet("sprite_packs");
    spriteDir[0]=spriteRoot[0]=0; spriteIndexFree();
    if(!spriteSetting)enginePackDir("sprite-packs",spriteRoot,sizeof(spriteRoot));
    else if(strlen(spriteSetting)<PATH_BYTES && SDL_strcasecmp(spriteSetting,"none"))snprintf(spriteRoot,sizeof(spriteRoot),"%s",spriteSetting);
    if(spriteRoot[0] && !texturePackVersionDir(spriteRoot,spriteDir,sizeof(spriteDir)))spriteDir[0]=spriteRoot[0]=0;
    settingsDescribe("sprite_preload","Sprite pack room preload: a field's NPC cels and poses and the party's poses decode in the background as it loads (1, default) or at their first draw (0)");
    const char* preload=settingsGet("sprite_preload");
    spritePreloadOn=!(preload && !strcmp(preload,"0"));
    poseLimit=POSE_BYTES;
    if(spriteDir[0]){spriteIndexRead();spriteMetadata();}
    if(spriteDir[0])fprintf(stderr,"sprite packs: %s%s\n",spriteDir,spriteNpcCount||spritePoseCount?" (room preload)":"");
    if((spriteCelCount||spritePoseCount) && !spriteReportArmed){spriteReportArmed=1;atexit(texturePackReport);}
    {
        char ui[PATH_BYTES], portraits[PATH_BYTES];
        enginePackDir("ui-packs",ui,sizeof(ui));
        enginePackDir("portrait-packs",portraits,sizeof(portraits));
        const char* warm[]={spriteDir,glyphDir,ui,portraits};
        warmPacks(warm,4);
    }
    beetleReload();
    /* A default library may have been installed beside either engine since the last reload. */
    if (!rootChosen) {
        enginePackDir("texture-packs",root,sizeof(root));
        if (!texturePackVersionDir(root,dir,sizeof(dir))) root[0]=dir[0]=0;
    }
    if (!root[0] || !SDL_strcasecmp(root,"none")) {
        snprintf(stats.message,sizeof(stats.message),"Disabled"); return;
    }
    if (rootChosen && !texturePackVersionDir(root,dir,sizeof(dir))) {
        snprintf(stats.message,sizeof(stats.message),"Version directory unavailable; using original textures");
        fprintf(stderr,"texture pack: %s: %s\n",dir,stats.message); return;
    }
#if SDL_VERSION_ATLEAST(3,4,0)
    stats.enabled=1;
    snprintf(stats.message,sizeof(stats.message),"Ready; PNGs load when their textures are drawn");
    metadata();
    roomsRead();
    animatedRead();
    char sub[PATH_BYTES+64]; snprintf(sub,sizeof(sub),"%s/glyphs",dir); stats.glyphs=isDirectory(sub);
    snprintf(sub,sizeof(sub),"%s/%s/movies",root,texturePackVersion()); stats.movies=isDirectory(sub); /* (moviepack.c: its own disc's) */
    fprintf(stderr,"texture pack: %s%s%s%s\n",dir,stats.name[0]?" - ":"",stats.name,roomCount?" (room preload)":"");
#else
    snprintf(stats.message,sizeof(stats.message),"PNG packs require SDL 3.4");
#endif
}
static void load(void) { if (!loaded) texturePackReload(); }
/* The libraries' indexes read before the game starts (main.c), not at the first textured draw:
 * that is the boot logo's, with the sound already playing (about 70 ms: xg-2fy.2). */
void texturePackPrepare(void) { load(); }
/* Whether a library is in use whose images go through the GPU's resident
 * pack cache (main.c: gpuPackPrepare). Glyph packs upload through per-frame
 * spans (keep = 0) and never allocate the resident cache or staging buffers. */
int texturePackLibraries(void) { return dir[0] || spriteDir[0] || beetleDir[0]; }
const char* texturePackRoot(void) { load(); return root; }
int texturePackEnabled(void) { load(); return stats.enabled; }
/* A pack the user chose (texture_pack): the legacy appearance applies it to every category; the
 * default texture-packs library applies only where a category picks it (3D textures -> Cel 8x). */
int texturePackChosen(void) { load(); return stats.enabled && rootChosen; }
uint64_t texturePackGeneration(void) { load(); return generation; }
void textureReplacementsShow(int on) { replacementsHidden = !on; }
int textureReplacementsShown(void) { return !replacementsHidden; }
const char* textureSpritePackRoot(void) { load(); return spriteRoot; }
const char* textureGlyphPackDir(void) { load(); return glyphDir; }
void texturePackStats(TexturePackStats* out) { load(); *out=stats; }
void texturePackSetRoot(const char* s) {
    load(); if (!s) s="";
    if (strlen(s) >= sizeof(root)) {
        snprintf(stats.message,sizeof(stats.message),"Root path too long; previous selection kept"); return;
    }
    settingsSet("texture_pack",s[0]?s:"none"); settingsSave(); texturePackReload();
}
static uint32_t be32(const uint8_t* p) {
    return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3];
}
/* A chunk's head from an open file, for pngChunksFit (pngfast.h: SDL_LoadPNG_IO allocates a chunk's
 * declared length before reading it, xg-jr5). */
static int ioChunkHead(void* src, uint64_t at, uint8_t head[8]) {
    return SDL_SeekIO(src,(Sint64)at,SDL_IO_SEEK_SET)>=0 && SDL_ReadIO(src,head,8)==8;
}
/* Reject unreasonable sizes before the PNG decoder allocates anything. A
 * replacement has the same aspect ratio and an integer 1..8 scale. */
SDL_Surface* texturePackReadPng(const char* path, int w, int h, int* scale, int* found) {
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(path,&info)) return NULL;
    *found=1;
    return texturePackDecodePng(path,&info,w,h,scale);
}
SDL_Surface* texturePackDecodePng(const char* path, const SDL_PathInfo* info, int w, int h, int* scale) {
    if (info->type != SDL_PATHTYPE_FILE || info->size > PNG_BYTES) return NULL;
    SDL_IOStream* io=SDL_IOFromFile(path,"rb"); if (!io) return NULL;
    uint8_t head[33];
    int ok=SDL_ReadIO(io,head,sizeof(head))==sizeof(head) &&
        !memcmp(head,"\x89PNG\r\n\x1a\n",8) && be32(head+8)==13 && !memcmp(head+12,"IHDR",4);
    uint32_t pw=ok?be32(head+16):0, ph=ok?be32(head+20):0;
    ok=ok && pw && ph && pw<=2048 && ph<=2048 && (uint64_t)pw*ph<=PNG_PIXELS &&
        pw%(unsigned)w==0 && ph%(unsigned)h==0 && pw/(unsigned)w==ph/(unsigned)h && pw/(unsigned)w<=8;
    if (!ok || SDL_SeekIO(io,0,SDL_IO_SEEK_SET)<0) { SDL_CloseIO(io); return NULL; }
    {
        /* an uncompressed PNG (stored deflate blocks): read without inflating (pngfast.c) */
        size_t n=0; uint8_t* file=SDL_LoadFile_IO(io,&n,false);
        int other=0, sw=0, sh=0;
        uint8_t* px=file?pngDecodeStored(file,n,&sw,&sh,2048,PNG_PIXELS,&other):NULL;
        int fits=pngBytesChunksFit(file,n);
        SDL_free(file);
        if (!px && !fits) { SDL_CloseIO(io); return NULL; }
        if (px) {
            SDL_CloseIO(io);
            if (sw!=(int)pw || sh!=(int)ph) { free(px); return NULL; }
            SDL_Surface* s=SDL_CreateSurface(sw,sh,SDL_PIXELFORMAT_RGBA32);
            if (s) for (int y=0;y<sh;++y) memcpy((uint8_t*)s->pixels+(size_t)y*s->pitch,px+(size_t)y*sw*4,(size_t)sw*4);
            free(px);
            *scale=(int)pw/w; return s;
        }
        if (SDL_SeekIO(io,0,SDL_IO_SEEK_SET)<0) { SDL_CloseIO(io); return NULL; }
    }
#if SDL_VERSION_ATLEAST(3,4,0)
    SDL_Surface* source=SDL_LoadPNG_IO(io,true); if (!source) return NULL;
    if (source->w!=(int)pw || source->h!=(int)ph) { SDL_DestroySurface(source); return NULL; }
    SDL_Surface* out=SDL_ConvertSurface(source,SDL_PIXELFORMAT_RGBA32); SDL_DestroySurface(source);
    *scale=(int)pw/w; return out;
#else
    SDL_CloseIO(io); return NULL;
#endif
}
/* The least recently used slot (an empty one first); one whose load is still running only when every
 * other is (a room's pages queued at its field load are older than the cels queued after them). */
static Entry* oldest(Entry* keep) {
    /* A free slot first, from freeHint up: the scan below would pick the same one (touched 0 is
     * the oldest, the lowest index wins), but it reads the whole table, and a room's preload asks
     * hundreds of times (about 47 ms on the game thread at a room change: xg-2fy.2). */
    for (; !keep && freeHint<PACK_SLOTS; ++freeHint)
        if (!entries[freeHint].touched && !entries[freeHint].pending) return &entries[freeHint];
    Entry *out=NULL, *busy=NULL;
    for (int i=0;i<PACK_SLOTS;++i) {
        Entry* e=&entries[i];
        if (e==keep) continue;
        if (e->pending) { if (!busy || e->touched<busy->touched) busy=e; }
        else if (!out || e->touched<out->touched) out=e;
    }
    return out?out:busy;
}
/* A decoded replacement: RGBA, or an index map (its RGBA buffer is made later, entryRgba). mapped: pixelsNew's;
 * kept: the bytes its rows with something in them take (a Beetle pack's; 0: all). */
typedef struct { uint8_t *rgba, *indices; int scale; size_t mapped, kept; } Decoded;
static void decodedFree(Decoded* d) { pixelsFree(d->rgba,d->mapped); free(d->indices); }
/* Decode one replacement file for a w x h texture (any thread: no shared state). An index
 * map stored uncompressed as 8-bit grey (pngfast) is read straight into indices; anything
 * else goes through texturePackReadPng. 1 when usable; *found 0 when the file is absent. */
static int decodeBeetle(const char* path, int w, int h, Decoded* out, int* found);
static int decodeImage(const char* path, int w, int h, int indexed, int limit, Decoded* out, int* found) {
    memset(out,0,sizeof(*out)); *found=0;
    if (indexed==BEETLE_KIND) return decodeBeetle(path,w,h,out,found);
    int idx=isIndexMap(indexed);
    if (idx) {
        size_t n=0; uint8_t* file=NULL; SDL_PathInfo info;
        if (SDL_GetPathInfo(path,&info) && info.type==SDL_PATHTYPE_FILE && info.size<=PNG_BYTES) file=SDL_LoadFile(path,&n);
        if (file) {
            int sw=0, sh=0, other=0; *found=1;
            uint8_t* px=pngDecodeStoredGray(file,n,&sw,&sh,2048,PNG_PIXELS,&other);
            SDL_free(file);
            if (px) {
                int ok=sw%w==0 && sh%h==0 && sw/w==sh/h && sw/w>=1 && sw/w<=8;
                size_t count=(size_t)sw*sh;
                for (size_t i=0;ok && i<count;++i) if (px[i]>=limit) ok=0;
                if (!ok) { free(px); return 0; }
                out->indices=px; out->scale=sw/w; return 1;
            }
        }
    }
    SDL_Surface* image=texturePackReadPng(path,w,h,&out->scale,found);
    if (!image) return 0;
    size_t count=(size_t)image->w*image->h;
    if (idx) out->indices=malloc(count); else out->rgba=malloc(count*4);
    int ok=idx?out->indices!=NULL:out->rgba!=NULL;
    for (int y=0;ok && y<image->h;++y) for (int x=0;x<image->w;++x) {
        uint8_t* p=(uint8_t*)image->pixels+(size_t)y*image->pitch+x*4;
        size_t at=(size_t)y*image->w+x;
        if (idx) {
            if (p[0]!=p[1] || p[0]!=p[2] || p[3]!=255 || p[0]>=limit) { ok=0; break; }
            out->indices[at]=p[0];
        } else {
            memcpy(out->rgba+at*4,p,4);
            out->rgba[at*4+3]=p[3]<64?0:p[3]<192?128:255;
        }
    }
    SDL_DestroySurface(image);
    if (!ok) { free(out->rgba); free(out->indices); memset(out,0,sizeof(*out)); }
    return ok;
}
/* A Beetle pack's replacement for an upload of w x h texels (any thread). As the core takes them
 * (measured, docs/BEETLE_PACKS.md): a PNG of 8-bit channels (RGB, RGBA, grey, grey and alpha,
 * palette; 16-bit ones are refused), the upload's size times 1, 2, 4, 8 or 16 on both axes; alpha 0
 * clear, 255 opaque, anything between the STP flag. Here at most 8x and 4096 x 4096, 4M pixels:
 * bigger ones are halved until they fit (every other pixel; alpha classes stay crisp). */
#define BEETLE_PNG_BYTES (64u * 1024u * 1024u)
static int decodeBeetle(const char* path, int w, int h, Decoded* out, int* found) {
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(path,&info)) return 0;
    *found=1;
    if (info.type!=SDL_PATHTYPE_FILE || info.size>BEETLE_PNG_BYTES || w<1 || h<1) return 0;
    SDL_IOStream* io=SDL_IOFromFile(path,"rb"); if (!io) return 0;
    uint8_t head[26];
    int ok=SDL_ReadIO(io,head,sizeof(head))==sizeof(head) && !memcmp(head,"\x89PNG\r\n\x1a\n",8) &&
           be32(head+8)==13 && !memcmp(head+12,"IHDR",4);
    uint32_t pw=ok?be32(head+16):0, ph=ok?be32(head+20):0;
    int bits=ok?head[24]:0;
    int scale=w>0 && pw%(unsigned)w==0 ? (int)(pw/(unsigned)w) : 0;
    ok=ok && bits<=8 && scale>=1 && scale<=16 && !(scale&(scale-1)) && ph==(uint32_t)h*(uint32_t)scale;
    Sint64 bytes=ok?SDL_GetIOSize(io):-1;
    int fits=bytes>=0 && pngChunksFit(ioChunkHead,io,(uint64_t)bytes);
    if (!ok || !fits || SDL_SeekIO(io,0,SDL_IO_SEEK_SET)<0) {
        SDL_CloseIO(io);
        if (ok==0 && pw) fprintf(stderr,"beetle pack: %s: %ux%u is not the upload's %dx%d times 1, 2, 4, 8 or 16 (or not 8 bits)\n",path,pw,ph,w,h);
        return 0;
    }
#if SDL_VERSION_ATLEAST(3,4,0)
    SDL_Surface* source=SDL_LoadPNG_IO(io,true); if (!source) return 0;
    SDL_Surface* image=source->format==SDL_PIXELFORMAT_RGBA32?source:SDL_ConvertSurface(source,SDL_PIXELFORMAT_RGBA32);
    if (image!=source) SDL_DestroySurface(source);
    if (!image) return 0;
    if (image->w!=(int)pw || image->h!=(int)ph) { SDL_DestroySurface(image); return 0; }
    int step=1;
    while (scale/step>8 || (uint64_t)w*(scale/step)>4096 || (uint64_t)h*(scale/step)>4096 ||
           (uint64_t)w*h*(scale/step)*(scale/step)>4096u*1024u) {
        if (scale/step==1) { SDL_DestroySurface(image); return 0; }
        step*=2;
    }
    int s2=scale/step, ow=w*s2, oh=h*s2;
    out->rgba=pixelsNew((size_t)ow*oh*4,&out->mapped);
    if (!out->rgba) { SDL_DestroySurface(image); return 0; }
    for (int y=0;y<oh;++y) {
        const uint8_t* row=(const uint8_t*)image->pixels+(size_t)y*step*image->pitch;
        uint8_t* dst=out->rgba+(size_t)y*ow*4;
        uint8_t shown=0;
        for (int x=0;x<ow;++x) shown|=row[(size_t)x*step*4+3];
        if (!shown) continue; /* clear all along: nothing looks at a clear pixel's colour, the row stays unwritten */
        out->kept+=(size_t)ow*4;
        if (step==1) {
            memcpy(dst,row,(size_t)ow*4);
            for (int x=0;x<ow;++x) {
                uint8_t a=dst[x*4+3];
                if (a!=0 && a!=255) dst[x*4+3]=128;
            }
        } else {
            for (int x=0;x<ow;++x) {
                memcpy(dst+x*4,row+(size_t)x*step*4,4);
                uint8_t a=dst[x*4+3];
                dst[x*4+3]=a==0?0:a==255?255:128;
            }
        }
    }
    SDL_DestroySurface(image);
    out->scale=s2;
    if (!out->mapped || !out->kept) out->kept=out->mapped?4096:(size_t)ow*oh*4;
    return 1;
#else
    SDL_CloseIO(io); return 0;
#endif
}
/* Loaded: an RGBA image, or an index map (with or without its RGBA buffer yet). */
static int entryLoaded(const Entry* e) { return e->rgba || e->indices; }
/* The least recently used other entries dropped until bytes more fit the cache. */
static void cacheRoom(Entry* keep, size_t bytes) {
    while (stats.bytes+bytes>cacheBudget()) {
        Entry* victim=NULL;
        for (int i=0;i<PACK_SLOTS;++i) if (&entries[i]!=keep && entries[i].bytes &&
            (!victim || entries[i].touched<victim->touched)) victim=&entries[i];
        if (!victim) break;
        ++stats.evictions; beetleBurst.out+=victim->indexed==BEETLE_KIND; drop(victim);
    }
}
static size_t beetleIndex(uint32_t upload, uint32_t palette);
static uint32_t vblankNow(void);
/* A picture is in: counted for the log, and whether it had been decoded before. */
static void beetleCame(const Entry* e) {
    size_t at=beetleIndex((uint32_t)e->texel,(uint32_t)e->palette);
    if (!beetleBurst.loaded++) beetleBurst.first=vblankNow();
    beetleBurst.last=vblankNow();
    if (at>=beetleCap) return;
    beetleBurst.again+=beetleMet[at]; bstats.again+=beetleMet[at]; beetleMet[at]=1;
}
/* One line once no more have come for a second, or after ten: a pack whose pictures are read again and again shows. */
static void beetleTell(int now) {
    if (!beetleBurst.loaded || (!now && vblankNow()-beetleBurst.last<60 && vblankNow()-beetleBurst.first<600)) return;
    fprintf(stderr,"beetle pack: %d pictures read at vblanks %u-%u (room %d), %d of them again; %d drawn as the original until then; %d thrown out; %zu of %zu MB used\n",
            beetleBurst.loaded,beetleBurst.first,beetleBurst.last,gpuTextureField(),beetleBurst.again,beetleBurst.native,beetleBurst.out,
            stats.bytes>>20,cacheBudget()>>20);
    memset(&beetleBurst,0,sizeof(beetleBurst));
}
static void install(Entry* e, Decoded* dec) {
    size_t count=(size_t)e->w*e->h*dec->scale*dec->scale, bytes=dec->kept?dec->kept:count*(isIndexMap(e->indexed)?1:4);
    if (e->indexed==BEETLE_KIND) {
        ++bstats.loads; beetleGeneration+=!e->ahead; /* (one not drawn yet changes no picture) */
        beetleCame(e);
    }
    cacheRoom(e,bytes);
    e->rgba=dec->rgba; e->mapped=dec->mapped; e->indices=dec->indices; e->scale=dec->scale;
    e->bytes=bytes; stats.bytes+=bytes; ++stats.loads;
    e->revision=e->loaded=newRevision();
}
/* An index map's RGBA buffer, made lazily at its first CPU-path recolour (the game thread; never on the GPU path). */
static int entryRgba(Entry* e) {
    if (e->rgba) return 1;
    size_t bytes=(size_t)e->w*e->h*e->scale*e->scale*4;
    cacheRoom(e,bytes);
    if (!(e->rgba=malloc(bytes))) return 0;
    e->bytes+=bytes; stats.bytes+=bytes; e->livePalette=0;   /* recoloured next (sampleEntry) */
    return 1;
}
static void invalid(const char* path, uint64_t key) {
    ++stats.invalid;
    snprintf(stats.message,sizeof(stats.message),"Invalid PNG for %016" PRIx64 "; using original or index fallback",key);
    fprintf(stderr,"texture pack: invalid PNG %s\n",path);
}

/* The loader threads: big replacements (a field texture page at 8x is 4M pixels) decode
 * there, so a room's first frames do not wait for them; each is installed by the game
 * thread at its next look-up (poll). Pages go before sprite cels (a room's pages are queued
 * at its field load, its cels with them). A page drawn while still loading is drawn as the
 * original, except in a room's first frames (roomFirstFrames): there its draw waits for the
 * loader, or decodes it there and then when no loader has started it (pageWait), within
 * ROOM_WAIT_NS a room, so a room entered does not show its native textures first (xg-hbc.27).
 * Last of all go a Beetle pack's images whose uploads have come and which nothing has drawn yet
 * (aheadQueue): a fight's screens are uploaded seconds before they are first drawn. */
#define ASYNC_FROM (1024 * 1024)       /* file bytes above which a replacement loads in the background */
#define BEETLE_ASYNC_PIXELS (1024u * 1024u) /* decoded pixels above which a Beetle PNG loads in the background */
#define LOADER_THREADS 2         /* a room's dozen 4 MB pages in half the time; the decodes are I/O and copies */
#define AHEAD_THREADS 2          /* more, at most, once a Beetle pack's images are queued (three of eight cores in all) */
enum { QUEUE_CELS, QUEUE_PAGES, QUEUE_AHEAD }; /* Job.page */
#define ROOM_FIRST_VBLANKS 60    /* a room's first frames: this many vblanks from its first page draw */
typedef struct Job {
    struct Job* next; int slot, page, state; /* state 0 queued, 1 decoding, 2 done (jobLock) */
    int sizes; uint32_t palette; /* a Beetle pack: only the sizes of upload key's files, no image; or the image's palette */
    uint64_t serial; uint64_t key; int w, h, indexed, limit, ok, found; size_t estimate; Decoded dec; char path[PATH_BYTES+32+80];
} Job;
static SDL_Mutex* jobLock; static SDL_Condition *jobWake, *jobFinished; static SDL_Thread* loaders[LOADER_THREADS+AHEAD_THREADS];
static Job *pagesTodo, *celsTodo, *aheadTodo, *jobsDone; static SDL_AtomicInt jobsReady; static int loaderQuit;
static uint64_t serials;
static int pageLoading, drewLoading;
int texturePackDrewLoading(void) {
    int missing = drewLoading;
    drewLoading = 0;
    return missing;
}

static int lookupDraw; /* texturePackSample's look-ups: a page drawn now (pageDrawnLoading) */
uint32_t hwVSyncCount(void) __attribute__((weak)); /* port/src/system/hw.c; standalone tests have none */
int pcPhotoDrawing(void) __attribute__((weak)); /* port/src/system/photo.c */
static void beetleSizesRead(uint32_t upload);
static int loaderMain(void* unused) {
    (void)unused;
    SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
    SDL_LockMutex(jobLock);
    for (;;) {
        while (!pagesTodo && !celsTodo && !aheadTodo && !loaderQuit) SDL_WaitCondition(jobWake,jobLock);
        if (loaderQuit) break;
        Job** from=pagesTodo?&pagesTodo:celsTodo?&celsTodo:&aheadTodo;
        Job* j=*from; *from=j->next; j->state=1;
        SDL_UnlockMutex(jobLock);
        if (j->sizes) beetleSizesRead((uint32_t)j->key);
        else j->ok=decodeImage(j->path,j->w,j->h,j->indexed,j->limit,&j->dec,&j->found);
        SDL_LockMutex(jobLock);
        j->state=2; j->next=jobsDone; jobsDone=j; SDL_AddAtomicInt(&jobsReady,1);
        SDL_BroadcastCondition(jobFinished);
    }
    SDL_UnlockMutex(jobLock);
    return 0;
}
static int loadersStart(int want) {
    if (!jobLock) { jobLock=SDL_CreateMutex(); jobWake=SDL_CreateCondition(); jobFinished=SDL_CreateCondition(); }
    if (!jobLock || !jobWake || !jobFinished) return 0;
    int running=0;
    for (int i=0;i<want;++i) {
        if (!loaders[i]) loaders[i]=hostThreadCreate(loaderMain,"texture-pack-loader",NULL);
        running+=loaders[i]!=NULL;
    }
    return running;
}
/* estimate: the bytes a preloaded cel will take, counted against the cache budget until the job is back;
 * page: its queue (the pages' goes first, then the cels', then what nothing has drawn yet) */
static int enqueue(Entry* e, const char* path, size_t estimate, int page) {
    if (!loadersStart(LOADER_THREADS)) return 0;
    Job* j=calloc(1,sizeof(*j)); if (!j) return 0;
    int decLimit = e->limit;
    if (e->indexed == 4) { int ps = 0; if (spriteCelPalette(e->texel, &ps) && ps > 0) decLimit = ps; }
    j->slot=(int)(e-entries); j->serial=e->serial; j->key=e->texel; j->w=e->w; j->h=e->h; j->indexed=e->indexed; j->limit=decLimit;
    j->estimate=estimate; j->page=page; preloadPending+=estimate; j->palette=(uint32_t)e->palette;
    snprintf(j->path,sizeof(j->path),"%s",path);
    SDL_LockMutex(jobLock);
    Job** tail=page==QUEUE_AHEAD?&aheadTodo:page?&pagesTodo:&celsTodo; while (*tail) tail=&(*tail)->next; *tail=j;   /* in order: a room's pages as asked */
    SDL_SignalCondition(jobWake); SDL_UnlockMutex(jobLock);
    e->pending=1; return 1;
}
static void jobInstall(Entry* e, Job* j, int gameThread) {
    e->pending=0;
    if (j->ok) {
        install(e,&j->dec); memset(&j->dec,0,sizeof(j->dec));
        if (j->page==QUEUE_AHEAD) ++bstats.ahead;
        else if (j->page) { ++stats.pageLoads; if (gameThread) ++stats.pageSync; else ++stats.pageLoader; }
        if (gameThread) ++stats.gameThreadLoads;
    }
    else if (j->found) { invalid(j->path,j->key); if (j->indexed==BEETLE_KIND) { ++bstats.invalid; ++beetleGeneration; } }
    else ++stats.misses;
}
/* The game thread can block on a loader both before checking the queue
 * and when collecting the finished jobs. */
static void lockJobsForLoad(void) {
    cpuTimeBlocked(1);
    SDL_LockMutex(jobLock);
    cpuTimeBlocked(0);
}
static void aheadQueue(uint32_t upload, int w, int h);
static void aheadRetry(void);
static int sizesPending; /* jobs that only read files' sizes */
static void poll(void) {
    beetleTell(0);
    if (!SDL_GetAtomicInt(&jobsReady)) return;
    lockJobsForLoad(); Job* done=jobsDone; jobsDone=NULL; SDL_SetAtomicInt(&jobsReady,0); SDL_UnlockMutex(jobLock);
    while (done) {
        Job* j=done; done=j->next;
        if (j->sizes) { --sizesPending; aheadQueue((uint32_t)j->key,j->w,j->h); free(j); continue; }
        Entry* e=&entries[j->slot];
        preloadPending-=j->estimate<=preloadPending?j->estimate:preloadPending;
        if (e->pending && e->serial==j->serial) jobInstall(e,j,0);
        decodedFree(&j->dec); free(j);
    }
    aheadRetry();
}
static void loaderStop(void) {
    if (!jobLock) return;
    SDL_LockMutex(jobLock); loaderQuit=1; SDL_BroadcastCondition(jobWake); SDL_UnlockMutex(jobLock);
    for (int i=0;i<LOADER_THREADS+AHEAD_THREADS;++i) if (loaders[i]) { SDL_WaitThread(loaders[i],NULL); loaders[i]=NULL; }
    loaderQuit=0;
    for (Job* l[4]={pagesTodo,celsTodo,aheadTodo,jobsDone}, **p=l; p<l+4; ++p) while (*p) { Job* j=*p; *p=j->next; decodedFree(&j->dec); free(j); }
    pagesTodo=celsTodo=aheadTodo=jobsDone=NULL; SDL_SetAtomicInt(&jobsReady,0); preloadPending=0; sizesPending=0;
}
/* A room's first frames (pages drawn while loading are waited for): ROOM_FIRST_VBLANKS from its first
 * texture pack draw (roomDrawnNow), while its waits stay within ROOM_WAIT_NS. */
static void roomDrawnNow(void) {
    if (roomSerial && !roomDrawn) { roomDrawn=1; roomDrawVblank=hwVSyncCount?hwVSyncCount():0; }
}
static int roomFirstFrames(void) {
    if (!hwVSyncCount || !roomSerial || !roomDrawn || roomWaitNs>=roomWaitLimitNs) return 0;   /* no frame clock: no first frames */
    return hwVSyncCount()-roomDrawVblank<ROOM_FIRST_VBLANKS;
}
static void roomWaited(uint64_t ns) {
    roomWaitNs+=ns; stats.pageWaitUs+=ns/1000; ++stats.pageWaits;
    if (roomWaitNs/1000>stats.pageWaitWorstUs) stats.pageWaitWorstUs=roomWaitNs/1000;
    if (roomWaitNs>=roomWaitLimitNs && !roomOver) { roomOver=1; ++stats.roomsOverBudget; }
    if (cpuTimingOn) loadTimed(1,ns);
}
/* A page drawn while its load runs, in a room's first frames: a job no loader has started is taken
 * from the queue and decoded here; one decoding is waited for (until the room's bound). */
static void pageWait(Entry* e) {
    Job* found=NULL;
    uint64_t t0=SDL_GetTicksNS(), deadline=t0+(roomWaitLimitNs-roomWaitNs);
    CPU_TIME_BEGIN(CPU_LOAD);
    lockJobsForLoad();
    for (Job** at=&pagesTodo; *at; at=&(*at)->next)
        if ((*at)->slot==(int)(e-entries) && (*at)->serial==e->serial) { found=*at; *at=found->next; break; }
    if (found) {
        SDL_UnlockMutex(jobLock);
        found->ok=decodeImage(found->path,found->w,found->h,found->indexed,found->limit,&found->dec,&found->found);
        preloadPending-=found->estimate<=preloadPending?found->estimate:preloadPending;
        jobInstall(e,found,1);
        decodedFree(&found->dec); free(found);
    } else {
        /* decoding on a loader (or done, not installed yet): until it is back, or the room's bound */
        for (;;) {
            int back=0;
            for (Job* j=jobsDone; j; j=j->next) back|=j->slot==(int)(e-entries) && j->serial==e->serial;
            uint64_t now=SDL_GetTicksNS();
            if (back || now>=deadline) break;
            cpuTimeBlocked(1);
            SDL_WaitConditionTimeout(jobFinished,jobLock,(Sint32)((deadline-now)/1000000u+1));
            cpuTimeBlocked(0);
        }
        SDL_UnlockMutex(jobLock);
        poll();
    }
    CPU_TIME_END(CPU_LOAD);
    uint64_t ns=SDL_GetTicksNS()-t0;
    roomWaited(ns);
    if (spriteLogOn()) fprintf(stderr,"texture pack: page %016" PRIx64 " drawn while loading at vblank %u: %s, %.2f ms (room %.2f ms)\n",e->texel,
                               hwVSyncCount?hwVSyncCount():0,found?"decoded here":e->pending?"waited, still loading":"waited for the loader",ns*1e-6,roomWaitNs*1e-6);
}
static void pageDrawnLoading(Entry* e) {
    if (roomFirstFrames()) { pageWait(e); if (!e->pending) return; }
    if (e->indexed==BEETLE_KIND && pcPhotoDrawing && pcPhotoDrawing()) {
        /* Even a partial replacement needs a redraw. A photo must not
         * start a run of original frames in play. */
        if (!replacementsHidden) drewLoading = 1;
        return;
    }
    pageLoading = 1;
    if (!e->nativeSeen) {
        e->nativeSeen=1; ++stats.pageNative; beetleBurst.native+=e->indexed==BEETLE_KIND;
        if (e->indexed==BEETLE_KIND && hwVSyncCount) e->native.first=e->native.last=hwVSyncCount();
        if (spriteLogOn()) fprintf(stderr,"texture pack: page %016" PRIx64 " drawn as the original while loading at vblank %u\n",e->texel,hwVSyncCount?hwVSyncCount():0);
    }
}

static Entry* entryFind(uint64_t texel, uint64_t palette, int indexed, int w, int h, int limit) {
    uint32_t hash=keyHash(texel,palette,indexed,w,h);
    for (int32_t i=bucket[hash];i;i=chain[i-1]) {
        Entry* e=&entries[i-1];
        if (e->touched && e->texel==texel && e->palette==palette && e->indexed==indexed &&
            e->w==w && e->h==h && (!isIndexMap(indexed) || e->limit==limit)) return e;
    }
    return NULL;
}
static Entry* entryNew(uint64_t texel, uint64_t palette, int indexed, int w, int h, int limit) {
    uint32_t hash=keyHash(texel,palette,indexed,w,h);
    Entry* e=oldest(NULL);
    if (e->touched) {   /* the table was full (no free slot: oldest found none), and is again once e is used */
        int full=freeHint;
        ++stats.evictions; drop(e); freeHint=full;
    }
    e->texel=texel; e->palette=palette; e->indexed=indexed;
    e->w=w; e->h=h; e->touched=++useClock; e->serial=++serials; ++stats.entries;
    chain[e-entries]=bucket[hash]; bucket[hash]=(int32_t)(e-entries)+1;
    e->limit=limit;
    return e;
}
/* The pack file of a key, 1 when it is there (*info its stat). */
static size_t beetleIndex(uint32_t upload, uint32_t palette);
static const char* beetleName(uint32_t upload, uint32_t palette);
static int packFile(char* path, size_t size, uint64_t texel, uint64_t palette, int indexed, SDL_PathInfo* info) {
    if (indexed==BEETLE_KIND) {
        const char* name=beetleName((uint32_t)texel,(uint32_t)palette);
        if (!name) return 0;
        snprintf(path,size,"%s/%s",beetleDir,name);
        return SDL_GetPathInfo(path,info) && info->type==SDL_PATHTYPE_FILE;
    }
    if (!isIndexMap(indexed)) {
        const char* tag=indexed==WIDE_L_KIND?".wideL":indexed==WIDE_R_KIND?".wideR":"";
        return packPngPair(path,size,dir,texel,palette,tag,info)>0;
    }
    const char* base=indexed==4?spriteDir:indexed==3?glyphDir:dir;
    const char* sub=indexed==2 || indexed==3?"/glyphs/":"/";
    char key[17]; snprintf(key,sizeof(key),"%016" PRIx64,texel);
    /* Every spelling of the dumped name precedes the short name. */
    return packPngFile(path,size,base,sub,key,".indices",info)>0 ||
           packPngFile(path,size,base,sub,key,"",info)>0;
}
/* A Beetle pack's picture's pixels, from its file's header, read once (any thread; the names change only while no
 * loader runs): large battle sheets compress well below ASYNC_FROM on disk yet decode to 6-13 MB of RGBA and would
 * hitch the game thread. Width << 16 | height, 0 when the file is no such picture. */
static uint32_t beetleSize(size_t at) {
    uint32_t size=(uint32_t)SDL_GetAtomicInt(&beetleSizes[at]);
    if (size) return size==1?0:size;
    char path[PATH_BYTES+300];
    snprintf(path,sizeof(path),"%s/%s",beetleDir,beetleNames[at].name);
    SDL_IOStream* io=SDL_IOFromFile(path,"rb");
    uint8_t head[24];
    size=1;
    if (io && SDL_ReadIO(io,head,sizeof(head))==sizeof(head) && !memcmp(head,"\x89PNG\r\n\x1a\n",8) &&
        be32(head+8)==13 && !memcmp(head+12,"IHDR",4)) {
        uint32_t w=be32(head+16), h=be32(head+20);
        if (w && h && w<=0xFFFF && h<=0xFFFF) size=w<<16|h;
    }
    if (io) SDL_CloseIO(io);
    SDL_SetAtomicInt(&beetleSizes[at],(int)size);
    return size==1?0:size;
}
static uint64_t beetlePixels(uint32_t size) { return (uint64_t)(size>>16)*(size&0xFFFF); }
/* The first of an upload's files in beetleOrder (they lie side by side). */
static size_t beetleFirst(uint32_t upload) {
    size_t low=0, high=beetleOrder?beetleCount:0;
    while (low<high) {
        size_t mid=(low+high)/2;
        if (beetleNames[beetleOrder[mid]].upload<upload) low=mid+1; else high=mid;
    }
    return low;
}
static int beetleOf(size_t at, uint32_t upload) { return beetleOrder && at<beetleCount && beetleNames[beetleOrder[at]].upload==upload; }
static void beetleSizesRead(uint32_t upload) {
    for (size_t i=beetleFirst(upload);beetleOf(i,upload);++i) beetleSize((size_t)beetleOrder[i]);
}
/* What a picture of pw x ph pixels makes of an upload of w x h halfwords: its texels a halfword (4 or 2 with a
 * palette, 1 at 15 bits; 0: it is none of that upload) and its scale. */
static int beetleDepth(uint32_t size, uint32_t palette, int w, int h, int* scale) {
    int pw=(int)(size>>16), ph=(int)(size&0xFFFF);
    *scale=h>0 && ph%h==0?ph/h:0;
    if (*scale<1 || *scale>16 || (*scale&(*scale-1))) return 0;
    for (int texels=palette?4:1;texels>=(palette?2:1);texels/=2) if (pw==w*texels**scale) return texels;
    return 0;
}
/* The scale a picture of w x h texels is kept at (decodeBeetle): at most 8x, 4096 a side and 4M pixels; 0: too big at 1x. */
static int beetleKept(int w, int h, int scale) {
    for (;scale>8 || (uint64_t)w*scale>4096 || (uint64_t)h*scale>4096 || (uint64_t)w*h*scale*scale>4096u*1024u;scale/=2)
        if (scale==1) return 0;
    return scale;
}

/* ---- a Beetle pack's images before their first draw ----
 * An upload the pack has pictures for has come: they are decoded on the loader threads, so that the
 * first draw finds them (a fight's sheets come about four seconds before their first draw; the ring
 * of a Gear fight alone turns through fifty pictures of 7 MB). Which of them the game will draw shows
 * in the palettes it sends, so a picture whose palette has come goes before the others, the latest
 * palette first. Nothing drawn or sent lately makes way for them. */
#define AHEAD_FILES 1024  /* of one upload */
#define AHEAD_LATELY 600  /* vblanks */
#define AHEAD_RESTS 16
static int aheadOn=1;     /* beetle_pack_ahead=0 (XG_BEETLE_PACK_AHEAD, debug): only at the first draw */
/* The last uploads that had pictures without room. Until one is decoded it counts with all its pixels, most of which
 * take none (pixelsNew): once those before them are in, there is room for more (aheadRetry). */
static struct { uint32_t upload, came; int w, h; } aheadRest[AHEAD_RESTS];
static int aheadRests;
static uint32_t vblankNow(void) { return hwVSyncCount?hwVSyncCount():0; }
static size_t beetlePaletteSlot(uint32_t palette) {
    size_t k=(size_t)((palette*0x9E3779B97F4A7C15ull)>>32)&(beetlePaletteCap-1);
    while (beetlePalettes[k].palette && beetlePalettes[k].palette!=palette) k=(k+1)&(beetlePaletteCap-1);
    return k;
}
static size_t aheadRoom(uint32_t now) {
    size_t most=(size_t)SDL_GetSystemRAM()*1024u*1024u/12, limit=cacheBudget(), used=preloadPending;
    if (most && most<limit) limit=most;
    for (int i=0;i<PACK_SLOTS;++i) if (entries[i].bytes && now-entries[i].at<AHEAD_LATELY) used+=entries[i].bytes;
    return used<limit?limit-used:0;
}
typedef struct { int name, w, scale; uint32_t came; size_t bytes; } AheadFile;
static int aheadLatest(const void* a, const void* b) {
    const AheadFile *p=a, *q=b;
    return p->came!=q->came?(p->came>q->came?-1:1):p->name-q->name;
}
static int aheadQueueFrom(uint32_t upload, int w, int h, int again) { /* 1: some had no room */
    static AheadFile want[AHEAD_FILES];
    int count=0, left=0; uint32_t now=vblankNow();
    for (size_t i=beetleFirst(upload);beetleOf(i,upload) && count<AHEAD_FILES;++i) {
        int at=beetleOrder[i], scale; uint32_t palette=beetleNames[at].palette, size=beetleSize((size_t)at);
        int texels=beetleDepth(size,palette,w,h,&scale);
        if (texels) scale=beetleKept(w*texels,h,scale);
        if (!texels || !scale) continue; /* (its draw says what is wrong with the file) */
        Entry* e=entryFind(upload,palette,BEETLE_KIND,w*texels,h,0);
        if (e) { if (!again) { e->touched=++useClock; e->at=now; } continue; }
        want[count++]=(AheadFile){at,w*texels,scale,palette && beetlePaletteCap?beetlePalettes[beetlePaletteSlot(palette)].came:UINT32_MAX,
                                  (size_t)w*texels*h*scale*scale*4};
    }
    if (!count) return 0;
    qsort(want,(size_t)count,sizeof(want[0]),aheadLatest);
    size_t room=aheadRoom(now);
    loadersStart(SDL_clamp(SDL_GetNumLogicalCPUCores()*3/8,LOADER_THREADS,LOADER_THREADS+AHEAD_THREADS));
    for (int i=0;i<count;++i) {
        if (want[i].bytes>room) { left=1; bstats.aheadLeft+=!again; continue; }
        char path[PATH_BYTES+300];
        snprintf(path,sizeof(path),"%s/%s",beetleDir,beetleNames[want[i].name].name);
        Entry* e=entryNew(upload,beetleNames[want[i].name].palette,BEETLE_KIND,want[i].w,h,0);
        e->at=now;
        if (!enqueue(e,path,want[i].bytes,QUEUE_AHEAD)) { drop(e); return 0; }
        e->ahead=1; room-=want[i].bytes;
    }
    return left;
}
static void aheadQueue(uint32_t upload, int w, int h) {
    int n=0;
    for (int i=0;i<aheadRests;++i) if (aheadRest[i].upload!=upload) aheadRest[n++]=aheadRest[i];
    aheadRests=n;
    if (!aheadQueueFrom(upload,w,h,0)) return;
    if (aheadRests==AHEAD_RESTS) memmove(aheadRest,aheadRest+1,(size_t)--aheadRests*sizeof(aheadRest[0]));
    aheadRest[aheadRests].upload=upload; aheadRest[aheadRests].came=vblankNow();
    aheadRest[aheadRests].w=w; aheadRest[aheadRests++].h=h;
}
/* All that was queued is in: the rest of what came lately, the latest upload first. */
static void aheadRetry(void) {
    if (!aheadRests || preloadPending) return;
    int n=0; uint32_t now=vblankNow();
    for (int i=0;i<aheadRests;++i) if (now-aheadRest[i].came<AHEAD_LATELY) aheadRest[n++]=aheadRest[i];
    aheadRests=n;
    for (int i=n;i--;)
        if (!aheadQueueFrom(aheadRest[i].upload,aheadRest[i].w,aheadRest[i].h,1)) {
            --aheadRests; memmove(aheadRest+i,aheadRest+i+1,(size_t)(aheadRests-i)*sizeof(aheadRest[0]));
        }
}
void texturePackBeetleArrived(uint32_t upload, int w, int h) {
    if (!aheadOn || !texturePackBeetleHasUpload(upload)) return;
    poll();
    int known=1;
    for (size_t i=beetleFirst(upload);beetleOf(i,upload);++i) known&=SDL_GetAtomicInt(&beetleSizes[beetleOrder[i]])!=0;
    if (known) { aheadQueue(upload,w,h); return; }
    Job* j=loadersStart(LOADER_THREADS)?calloc(1,sizeof(*j)):NULL;
    if (!j) return;
    j->slot=-1; j->sizes=1; j->page=QUEUE_AHEAD; j->key=upload; j->w=w; j->h=h; ++sizesPending;
    SDL_LockMutex(jobLock); j->next=aheadTodo; aheadTodo=j; SDL_SignalCondition(jobWake); SDL_UnlockMutex(jobLock);
}
void texturePackBeetlePalette(uint32_t palette) {
    if (!palette || !beetlePaletteCap) return;
    size_t k=beetlePaletteSlot(palette);
    if (!beetlePalettes[k].palette) return;
    beetlePalettes[k].came=++beetlePaletteClock;
    if (!preloadPending) return;
    SDL_LockMutex(jobLock);
    Job *first=NULL, **last=&first;
    for (Job** at=&aheadTodo;*at;) {
        Job* j=*at;
        if (j->sizes || j->palette!=palette) { at=&j->next; continue; }
        *at=j->next; *last=j; last=&j->next;
    }
    *last=aheadTodo; aheadTodo=first;
    SDL_UnlockMutex(jobLock);
}
/* The first draw of an image queued as its upload came. When no loader has finished it, one the draw would have
 * decoded there and then without the queue is decoded so now (1), and a big one goes before all that nothing draws. */
static int aheadDrawn(Entry* e) {
    e->ahead=0;
    if (!e->pending) { bstats.aheadReady+=entryLoaded(e); return 0; }
    ++bstats.aheadLate;
    size_t k=beetleFirst((uint32_t)e->texel);
    while (beetleOf(k,(uint32_t)e->texel) && beetleNames[beetleOrder[k]].palette!=(uint32_t)e->palette) ++k;
    int small=!beetleOf(k,(uint32_t)e->texel) || beetlePixels(beetleSize((size_t)beetleOrder[k]))<=BEETLE_ASYNC_PIXELS;
    lockJobsForLoad();
    Job *j=NULL;
    for (Job** at=&aheadTodo;*at;at=&(*at)->next) if ((*at)->slot==(int)(e-entries) && (*at)->serial==e->serial) { j=*at; *at=j->next; break; }
    if (j && !small) {
        Job** tail=&pagesTodo; while (*tail) tail=&(*tail)->next;
        j->next=NULL; j->page=QUEUE_PAGES; *tail=j;
    }
    SDL_UnlockMutex(jobLock);
    if (!small) return 0;
    if (j) { preloadPending-=j->estimate<=preloadPending?j->estimate:preloadPending; free(j); }
    e->pending=0; e->serial=++serials; /* (a loader's result, if it was at it, is dropped) */
    return 1;
}
static Entry* lookupKey(uint64_t texel, uint64_t palette, int indexed, int w, int h, int limit) {
    poll();
    int isPage=indexed<=1 || indexed==BEETLE_KIND || indexed==WIDE_L_KIND || indexed==WIDE_R_KIND;
    /* Field 490 draws the direct-colour title strips only after the opening movie, long
     * after the room's first frames. Have them ready for the very first crossfade draw. */
    int title=lookupDraw && roomField==490 && indexed==0 && limit==0;
    Entry* e=entryFind(texel,palette,indexed,w,h,limit);
    if (e) {
        e->touched=++useClock; e->at=vblankNow();
        if (!e->ahead || !aheadDrawn(e)) {
            if (e->pending && isPage && lookupDraw && !title) pageDrawnLoading(e);
            if (!e->pending || (indexed!=4 && !title)) return e;
            /* A cel or title strip already queued but not ready: decode here and drop the loader's result. */
            if (indexed==4) ++stats.celLate;
            e->pending=0; e->serial=++serials;
        }
    } else { e=entryNew(texel,palette,indexed,w,h,limit); e->at=vblankNow(); }
    char path[sizeof(dir)+80]; SDL_PathInfo info;
    if (!packFile(path,sizeof(path),texel,palette,indexed,&info)) { /* Negative cache; explicit reload retries. */
        ++stats.misses; if (indexed==BEETLE_KIND) ++bstats.misses;
        if (texturePackAuditing()) {
            static const char* const kinds[]={"texture","texture-index","texture-glyph","glyph","sprite-cel","beetle","wide-left","wide-right"};
            texturePackAudit("%s %016" PRIx64 " %016" PRIx64 " %dx%d field %d",indexed>=0 && indexed<=WIDE_R_KIND?kinds[indexed]:"other",
                             texel,palette,w,h,gpuTextureField());
        }
        return e;
    }
    int page=isPage && (info.size>ASYNC_FROM ||
                        (indexed==BEETLE_KIND && beetlePixels(beetleSize(beetleIndex((uint32_t)texel,(uint32_t)palette)))>BEETLE_ASYNC_PIXELS));
    /* a page drawn first in a room's first frames is decoded here (its draw would show the original) */
    int here=page && (pageSyncAlways || title || (lookupDraw && roomFirstFrames()));
    if (page && !here && enqueue(e,path,0,1)) { if (lookupDraw) pageDrawnLoading(e); return e; }
    Decoded dec; int found=0;
    uint64_t t0=cpuTimingOn||here?SDL_GetTicksNS():0;
    CPU_TIME_BEGIN(CPU_LOAD);
    int decLimit = limit;
    if (indexed == 4) { int ps = 0; if (spriteCelPalette(texel, &ps) && ps > 0) decLimit = ps; }
    int decoded=decodeImage(path,w,h,indexed,decLimit,&dec,&found);
    CPU_TIME_END(CPU_LOAD);
    uint64_t ns=t0?SDL_GetTicksNS()-t0:0;
    if (here && !pageSyncAlways && !title) roomWaited(ns);   /* counted as a room wait (and its load time) */
    else if (cpuTimingOn) loadTimed(indexed==4?0:1,ns);
    if (!decoded) {
        if (found) invalid(path,texel); else ++stats.misses;
        if (indexed==BEETLE_KIND) { if (found) ++bstats.invalid; else ++bstats.misses; }
        return e;
    }
    install(e,&dec); ++stats.gameThreadLoads; if (indexed==4) ++stats.celSync;
    if (page) { ++stats.pageLoads; ++stats.pageSync; }
    return e;
}
static Entry* lookup(const DecodedTexture* d, int indexed) {
    return lookupKey(d->texelKey,isIndexMap(indexed)?0:d->paletteKey,indexed,d->request.w,d->request.h,d->paletteSize);
}

/* The sprite pack's room preload index (above): parts.tsv and npcs.tsv beside pack.ini. */
static int spritePartIndex(const char* name, int add) {
    for (int i=0;i<spritePartCount;++i) if (!strcmp(spritePartNames[i],name)) return i;
    if (!add || spritePartCount>=SPRITE_PARTS) return -1;
    if (!spritePartNames && !(spritePartNames=calloc(SPRITE_PARTS,sizeof(*spritePartNames)))) return -1;
    snprintf(spritePartNames[spritePartCount],SPRITE_PART_NAME,"%s",name);
    return spritePartCount++;
}
static void spriteIndexFree(void) {
    free(spriteCels); free(spriteCelByKey); free(spriteNpcs); free(spritePartNames); free(spritePoses); free(spritePoseByKey);
    free(partPalettes); free(partPaletteSize);
    spriteCels=NULL; spriteCelByKey=NULL; spriteNpcs=NULL; spritePartNames=NULL; spritePoses=NULL; spritePoseByKey=NULL;
    partPalettes=NULL; partPaletteSize=NULL; partPaletteCount=0;
    spriteCelCount=spriteNpcCount=spritePartCount=spritePoseCount=0;
    memset(partPoseFirst,0,sizeof(partPoseFirst)); memset(partPoseCount,0,sizeof(partPoseCount)); memset(partPoseRoom,0,sizeof(partPoseRoom));
    ownedPalettesFree();
}
static int poseKeyOrder(const void* x, const void* y) {
    uint64_t a=spritePoses[*(const int*)x].key, b=spritePoses[*(const int*)y].key;
    return a<b ? -1 : a>b;
}
/* poses.tsv (above): the rows in part order (as written), each part's run, and an index by key. */
static int spritePosesRead(void) {
    char path[sizeof(spriteRoot)+16], line[256], name[SPRITE_PART_NAME];
    snprintf(path,sizeof(path),"%s/poses.tsv",spriteRoot);
    PackReader in;
    if (!packReaderOpen(&in,path)) return 0;
    int cap=0, bad=0;
    SpritePoseRow* rows=NULL; int n=0;
    while (packReadLine(&in,line,sizeof(line))) {
        unsigned long long key; int w,h,scale,member;
        if (line[0]=='#' || !line[0]) continue;
        if (sscanf(line,"%47s %llx %d %d %d %d",name,&key,&w,&h,&scale,&member)!=6 || !key || w<1 || h<1 || w>256 || h>256 || scale<1 || scale>8) { ++bad; continue; }
        int part=spritePartIndex(name,1); if (part<0) { ++bad; continue; }
        if (n==cap) {
            int more=cap?cap*2:4096; SpritePoseRow* grown=realloc(rows,(size_t)more*sizeof(*grown));
            if (!grown) break;
            rows=grown; cap=more;
        }
        rows[n++]=(SpritePoseRow){(uint64_t)key,part,w,h,scale,member};
    }
    fclose(in.file);
    /* counting sort by part, keeping the file's order within a part */
    SpritePoseRow* sorted=n?malloc((size_t)n*sizeof(*sorted)):NULL;
    int* byKey=n?malloc((size_t)n*sizeof(*byKey)):NULL;
    if (n && (!sorted || !byKey)) { free(rows); free(sorted); free(byKey); return bad; }
    for (int i=0;i<n;++i) ++partPoseCount[rows[i].part];
    for (int p=0,at=0;p<SPRITE_PARTS;++p) { partPoseFirst[p]=at; at+=partPoseCount[p]; }
    {
        int fill[SPRITE_PARTS]; memcpy(fill,partPoseFirst,sizeof(fill));
        for (int i=0;i<n;++i) sorted[fill[rows[i].part]++]=rows[i];
    }
    free(rows);
    spritePoses=sorted; spritePoseCount=n;
    for (int i=0;i<n;++i) byKey[i]=i;
    if (n) qsort(byKey,(size_t)n,sizeof(*byKey),poseKeyOrder);
    spritePoseByKey=byKey;
    return bad;
}
static void spriteIndexRead(void) {
    spriteIndexFree();
    char path[sizeof(spriteRoot)+16], line[256], name[SPRITE_PART_NAME];
    PackReader in;
    int cap=0, bad=0;
    snprintf(path,sizeof(path),"%s/parts.tsv",spriteRoot);
    packReaderOpen(&in,path);   /* absent: no cels listed, the poses and slots still may be */
    while (in.file && packReadLine(&in,line,sizeof(line))) {
        unsigned long long key; int w,h,depth;
        if (line[0]=='#' || !line[0]) continue;
        if (sscanf(line,"%47s %llx %d %d %d",name,&key,&w,&h,&depth)!=5 || !key || w<1 || h<1 || w>256 || h>256 || (depth!=4 && depth!=8)) { ++bad; continue; }
        int part=spritePartIndex(name,1); if (part<0) { ++bad; continue; }
        if (spriteCelCount==cap) {
            int more=cap?cap*2:4096; SpriteCel* grown=realloc(spriteCels,(size_t)more*sizeof(*grown));
            if (!grown) break;
            spriteCels=grown; cap=more;
        }
        spriteCels[spriteCelCount++]=(SpriteCel){(uint64_t)key,part,w,h,depth==4?16:256};
    }
    if (in.file) fclose(in.file);
    if (spriteCelCount) {
        spriteCelByKey = malloc((size_t)spriteCelCount * sizeof(*spriteCelByKey));
        if (spriteCelByKey) {
            for (int i = 0; i < spriteCelCount; ++i) spriteCelByKey[i] = i;
            qsort(spriteCelByKey, (size_t)spriteCelCount, sizeof(*spriteCelByKey), celKeyOrder);
        }
    }
    bad+=spritePosesRead();
    snprintf(path,sizeof(path),"%s/palettes.tsv",spriteRoot);
    if (packReaderOpen(&in,path)) {
        enum { PART_PALETTE_CONFLICT = 0xFFFFu };
        char pline[4096];
        int lineNo = 0, truncated = 0, hasNul = 0;
        while (packReadLineStrict(&in,pline,sizeof(pline),&truncated,&hasNul)) {
            ++lineNo;
            if (truncated || hasNul) {
                fprintf(stderr,"sprite packs: %s:%d: %s line ignored\n",path,lineNo,hasNul?"NUL byte in":"truncated");
                ++bad; continue;
            }
            const char* s = pline;
            while (*s && isspace((unsigned char)*s)) ++s;
            if (*s == '#' || !*s) continue;
            int nlen = 0;
            if (sscanf(s,"%47s%n",name,&nlen)!=1 || !nlen) {
                fprintf(stderr,"sprite packs: %s:%d: malformed part name\n",path,lineNo);
                ++bad; continue;
            }
            int part=spritePartIndex(name,0);
            if (part<0) continue;
            uint32_t pal[256]; int palSz = 0;
            if (!parseHexPalette(s+nlen,pal,&palSz)) {
                fprintf(stderr,"sprite packs: %s:%d: invalid palette for %s\n",path,lineNo,name);
                ++bad; continue;
            }
            if (!partPalettes) {
                partPalettes = calloc(SPRITE_PARTS, sizeof(*partPalettes));
                partPaletteSize = calloc(SPRITE_PARTS, sizeof(*partPaletteSize));
                if (!partPalettes || !partPaletteSize) { free(partPalettes); free(partPaletteSize); partPalettes=NULL; partPaletteSize=NULL; break; }
            }
            if (partPaletteSize[part] == PART_PALETTE_CONFLICT) {
                fprintf(stderr,"sprite packs: %s:%d: conflicting duplicate palette for %s\n",path,lineNo,name);
                ++bad; continue;
            }
            const uint32_t* interned = ownedPaletteIntern(pal, palSz);
            if (!interned) continue;
            if (partPaletteSize[part] && (partPalettes[part] != interned || partPaletteSize[part] != (uint16_t)palSz)) {
                fprintf(stderr,"sprite packs: %s:%d: conflicting duplicate palette for %s\n",path,lineNo,name);
                partPalettes[part] = NULL;
                partPaletteSize[part] = PART_PALETTE_CONFLICT;
                --partPaletteCount;
                ++bad; continue;
            }
            if (!partPaletteSize[part]) ++partPaletteCount;
            partPalettes[part] = interned;
            partPaletteSize[part] = (uint16_t)palSz;
        }
        fclose(in.file);
        if (partPaletteSize) {
            for (int i = 0; i < spritePartCount; ++i)
                if (partPaletteSize[i] == PART_PALETTE_CONFLICT) partPaletteSize[i] = 0;
        }
    }
    snprintf(path,sizeof(path),"%s/npcs.tsv",spriteRoot);
    cap=0;
    if (packReaderOpen(&in,path)) {
        while (packReadLine(&in,line,sizeof(line))) {
            int disc,field,npc;
            if (line[0]=='#' || !line[0]) continue;
            if (sscanf(line,"%d %d %d %47s",&disc,&field,&npc,name)!=4 || field<0 || npc<0) { ++bad; continue; }
            int part=spritePartIndex(name,0); if (part<0) { ++bad; continue; }   /* a part with no cels */
            if (spriteNpcCount==cap) {
                int more=cap?cap*2:512; SpriteNpc* grown=realloc(spriteNpcs,(size_t)more*sizeof(*grown));
                if (!grown) break;
                spriteNpcs=grown; cap=more;
            }
            spriteNpcs[spriteNpcCount++]=(SpriteNpc){disc,field,npc,part};
        }
        fclose(in.file);
    }
    if (bad) fprintf(stderr,"sprite packs: %d lines of parts.tsv/npcs.tsv/poses.tsv/palettes.tsv ignored\n",bad);
    if (!spriteNpcCount && !spritePoseCount && !partPaletteCount) spriteIndexFree();   /* nothing a field or owned cel could ask for */
}
/* The cel's entry as its first draw would make it (lookup(d,4): the texel key, palette 0, the cell's
 * rectangle, the sheet's colours), queued for the loader thread. */
#define CEL_SLOTS_FREE 2048 /* slots the preloads leave for the room's draws (its other keys, its misses) */
static void preloadCel(const SpriteCel* c) {
    if (entryFind(c->texel,0,4,c->w,c->h,c->limit)) return;   /* loaded, decoding, or a known miss */
    if (stats.entries>=PACK_SLOTS-CEL_SLOTS_FREE) { ++stats.celSkipped; return; }   /* would make the room's own entries make way */
    size_t estimate=(size_t)c->w*c->h*SPRITE_CEL_SCALE*SPRITE_CEL_SCALE*5;
    if (stats.bytes+preloadPending+estimate>cacheBudget()) { ++stats.celSkipped; return; }
    char path[sizeof(dir)+80]; SDL_PathInfo info;
    if (!packFile(path,sizeof(path),c->texel,0,4,&info)) return;   /* not in the pack after all: the draw keeps its own miss */
    Entry* e=entryNew(c->texel,0,4,c->w,c->h,c->limit);
    if (enqueue(e,path,estimate,0)) ++stats.celPreloads;
}
int cdBootDiscNumber(void) __attribute__((weak)); /* port/src/cd/boot.c (1, 2); standalone tests have none */
void pcSpritePackParty(int a, int b, int c) {
    int ids[3]={a,b,c};
    for (int i=0;i<3;++i) partyIds[i]=ids[i]>=0 && ids[i]<0xFF ? ids[i] : -1;
}
int textureUsePack(int kind) __attribute__((weak)); /* texture_filter.c; standalone tests have none */
void pcSpritePackPreload(int field, int npc) {
    load();
    /* the field load: the room's texture pages first (3D textures from the pack: PC_TEX_3D, 0) */
    if (npc<0 && roomPreloadAtLoad && texturePackEnabled() && (!textureUsePack || textureUsePack(0))) roomsPreloadField(field);
    if (!spriteDir[0]) return;
    posePoll();
    if (npc<0) { ++poseRoom; poseRoomMark=poseClock+1; }   /* a new room: the earlier rooms' poses may make way */
    if (!spritePreloadOn || (!spriteNpcCount && !spritePoseCount)) return;
    int disc=cdBootDiscNumber?cdBootDiscNumber():0, parts[64], n=0, party=0;
    uint64_t queued=stats.celPreloads, posesQueued=stats.posePreloads, posesLeft=stats.poseSkipped;
    /* the party's field dolls (every slot of the field: the party walks in with it) */
    for (int m=0; npc<0 && m<3; ++m) for (int p=0; partyIds[m]>=0 && p<spritePartCount; ++p) {
        if (!partPoseCount[p] || spritePoses[partPoseFirst[p]].member!=partyIds[m]) continue;
        int seen=0;
        for (int k=0;k<n;++k) seen|=parts[k]==p;
        if (seen || n==64) continue;
        parts[n++]=p; ++party;
    }
    for (int i=0;i<spriteNpcCount;++i) {
        const SpriteNpc* r=&spriteNpcs[i];
        if (r->field!=field || (npc>=0 && r->npc!=npc) || (disc && r->disc && r->disc!=disc)) continue;
        int seen=0;
        for (int k=0;k<n;++k) seen|=parts[k]==r->part;
        if (seen || n==64) continue;
        parts[n++]=r->part;
        for (int c=0;c<spriteCelCount;++c) if (spriteCels[c].part==r->part) preloadCel(&spriteCels[c]);
    }
    /* the party's dolls' cels after the NPCs' (parts.tsv: no NPC slot; xg-hbc.27): in Enhanced their poses
     * draw them nearly always, in Original every frame */
    for (int k=0;k<party;++k) for (int c=0;c<spriteCelCount;++c) if (spriteCels[c].part==parts[k]) preloadCel(&spriteCels[c]);
    for (int k=0;k<n;++k) partPoseRoom[parts[k]]=poseRoom+1;
    posesQueueParts(parts,n);
    if (spriteLogOn()) fprintf(stderr,"sprite preload: field %d npc %d (disc %d): %d parts (%d party dolls: %d %d %d), %llu cels queued, %llu poses queued, %llu left out (pose cache %zu of %zu MB)\n",
                               field,npc,disc,n,party,partyIds[0],partyIds[1],partyIds[2],(unsigned long long)(stats.celPreloads-queued),
                               (unsigned long long)(stats.posePreloads-posesQueued),(unsigned long long)(stats.poseSkipped-posesLeft),
                               (poseBytes+posePendingBytes)>>20,poseLimit>>20);
}
int texturePackPreloadPending(void) {
    poll(); posePoll();
    int n=beetleFindPending()+sizesPending; /* (first: what it finds is queued) */
    for (int i=0;i<PACK_SLOTS;++i) n+=entries[i].touched && entries[i].pending;   /* cels and pages */
    for (int i=0;i<POSE_SLOTS;++i) n+=poses[i].state==3;
    return n;
}
void texturePackPoseCache(size_t* bytes, size_t* peak, size_t* limit) { *bytes=poseBytes; *peak=posePeak; *limit=poseLimit; }
/* At exit, with XG_CPU_TIMING (cputime.c's summary): where the pack's loads ran. */
static void texturePackReport(void) {
    static int reported;
    if (!cpuTimingFromEnv() || reported) return;
    reported=1;
    fprintf(stderr,"texture pack: %llu loads, %llu on the game thread (%llu sprite cels), %llu sprite poses; room preload: %llu cels queued, "
            "%llu drawn before their decode finished (decoded there), %llu left out (cache budget)\n",
            (unsigned long long)stats.loads,(unsigned long long)stats.gameThreadLoads,(unsigned long long)stats.celSync,(unsigned long long)stats.poseLoads,
            (unsigned long long)stats.celPreloads,(unsigned long long)stats.celLate,(unsigned long long)stats.celSkipped);
    fprintf(stderr,"texture pack: sprite poses: %llu loaded, %llu on the pose loaders, %llu on the game thread (%llu drawn before their decode finished); "
            "%llu queued (%llu parts at their first drawn pose), %llu left out (cache budget), %llu evicted; cache %zu MB, peak %zu of %zu MB\n",
            (unsigned long long)stats.poseLoads,(unsigned long long)stats.poseLoader,(unsigned long long)stats.poseSync,(unsigned long long)stats.poseLate,
            (unsigned long long)stats.posePreloads,(unsigned long long)stats.posePartsSeen,(unsigned long long)stats.poseSkipped,(unsigned long long)stats.poseEvictions,
            poseBytes>>20,posePeak>>20,poseLimit>>20);
    fprintf(stderr,"texture pack: field pages: %llu loaded, %llu on the loader threads, %llu on the game thread; %llu queued by room preloads; "
            "%llu drawn while loading in a room's first frames and waited for (%.1f ms in all, worst room %.1f ms, %llu rooms at the %llu ms bound), "
            "%llu drawn as the original while loading; cache %d entries, %llu evicted\n",
            (unsigned long long)stats.pageLoads,(unsigned long long)stats.pageLoader,(unsigned long long)stats.pageSync,(unsigned long long)stats.pagePreloads,
            (unsigned long long)stats.pageWaits,stats.pageWaitUs*1e-3,stats.pageWaitWorstUs*1e-3,(unsigned long long)stats.roomsOverBudget,
            (unsigned long long)(roomWaitLimitNs/1000000u),(unsigned long long)stats.pageNative,stats.entries,(unsigned long long)stats.evictions);
    static const char* const kinds[3]={"sprite cels","other images","sprite poses"};
    for (int k=0;k<3;++k)
        fprintf(stderr,"texture pack: game thread %s: %.1f ms in all, worst %.2f ms, %u over 1 ms\n",kinds[k],loadKinds[k].ms,loadKinds[k].worst,loadKinds[k].slow);
}

/* A room's pages, from the pack's rooms.txt ("<field> <texel key> <w> <h> <colours>" a line,
 * tools/field_texture_redraw.py): asked for as the field changes, so they load behind its
 * fade-in rather than as each is first drawn. */
int gpuTextureField(void);
static void roomsRead(void) {
    roomCount=0; roomField=-2;
    char path[sizeof(dir)+16]; snprintf(path,sizeof(path),"%s/rooms.txt",dir);
    PackReader in;
    if (!packReaderOpen(&in,path)) return;
    char line[160];
    while (roomCount<ROOM_PAGES && packReadLine(&in,line,sizeof(line))) {
        int field,w,h,limit; unsigned long long key;
        if (sscanf(line,"%d %llx %d %d %d",&field,&key,&w,&h,&limit)==5 && w>0 && h>0 && w<=256 && h<=256 && limit>0 && limit<=256)
            roomPages[roomCount++]=(__typeof__(roomPages[0])){field,w,h,limit,(uint64_t)key};
    }
    fclose(in.file);
}
/* include/pc_wide.h (the screen kind: 3 the world map); weak, standalone GPU tests have none */
int pcWideGetMode(void) __attribute__((weak));
/* A room: its pages (rooms.txt) queued for the loader threads, decoded by its first frame as a rule; a
 * page still loading when its first frames draw it is waited for (pageDrawnLoading). From the field load
 * (pcSpritePackPreload(field, -1)) or, failing that (the world map), the room's first page draw. */
static void roomsPreloadField(int field) {
    if (field==roomField) return;
    roomField=field; ++roomSerial; roomDrawn=roomOver=0; roomWaitNs=0;
    uint64_t queued=stats.pagePreloads;
    for (int i=0;i<roomCount;++i) if (roomPages[i].field==field) {
        Entry* e=lookupKey(roomPages[i].texel,0,1,roomPages[i].w,roomPages[i].h,roomPages[i].limit);
        if (e->pending && e->room!=roomSerial) { e->room=roomSerial; ++stats.pagePreloads; }
    }
    if (spriteLogOn()) fprintf(stderr,"texture pack: room %u: field %d at vblank %u: %llu pages queued\n",roomSerial,field,
                               hwVSyncCount?hwVSyncCount():0,(unsigned long long)(stats.pagePreloads-queued));
}
static void roomsPreload(void) {
    /* On the world map the field id is the script's world map command argument (0x400 plus an
     * entry spot, which varies by exit): its pages are keyed 1024 (the world map) in rooms.txt. */
    roomsPreloadField(pcWideGetMode && pcWideGetMode()==3 ? 0x400 : gpuTextureField());
}
/* ---- pages with an animated region (animated.txt, xg-3hyf.4) ----
 * A page of which a small part animates (blinking console lights, a scrolling strip: the game puts
 * a new frame of that part into VRAM every few vblanks) has a texel key per frame, so a redraw named
 * by one frame's key matches that frame only. animated.txt in the version folder names such pages
 * ("<key> <w> <h> <depth> <x>,<y>,<w>,<h> ..." a page, the region's rectangles in the page image's
 * texels, '#' comments; tools/field_texture_redraw.py writes it) by their still key: the texel key
 * with every texel of the region taken as 0, as a stable region's texels outside its load are, so
 * every frame has the same one. The page's image (<key>.indices.png, or <key>-<palette>.png) shows
 * outside the region; inside it the game's own texels do, VRAM as it is now with the live palette,
 * so the animation goes on: a patch inside one rectangle is drawn as the original (nearest), one
 * outside every rectangle from the image as any page, and one across the edge from a composite of
 * the two at the image's scale. Only pages listed in rooms.txt for the current room (or listed for
 * no room) are tried, so a draw of any other page costs nothing; an answer is kept per texel key. */
#define ANIM_RECTS 64
#define ANIM_MEMO 1024
#define ANIM_SLOTS 256
#define ANIM_BYTES (64u * 1024u * 1024u)
typedef struct { int w, h, depth, n; uint16_t r[ANIM_RECTS][4]; } AnimShape;
static struct { uint64_t key; AnimShape shape; int rooms; }* animPages; /* rooms: rooms.txt lines naming the key */
static int animPageCount, animField=-3;
static int* animCandidates; static int animCandidateCount; /* animPages of the room animField */
static struct { uint64_t texel, still; int page; } animMemo[ANIM_MEMO]; /* page: index + 1, -1 none, 0 empty */
typedef struct {
    uint64_t loaded, native, palette, revision, touched;
    int u, v, w, h, indexed;
    size_t bytes;
    uint8_t* pixels;
} AnimComposite;
static AnimComposite animComposites[ANIM_SLOTS];
static size_t animBytes;
static uint64_t animClock;
static void animatedFree(void) {
    free(animPages); animPages=NULL; animPageCount=0;
    free(animCandidates); animCandidates=NULL; animCandidateCount=0; animField=-3;
    memset(animMemo,0,sizeof(animMemo));
    for (int i=0;i<ANIM_SLOTS;++i) free(animComposites[i].pixels);
    memset(animComposites,0,sizeof(animComposites)); animBytes=0;
}
/* After roomsRead (the rooms each page is listed for). */
static void animatedRead(void) {
    animatedFree();
    char path[sizeof(dir)+16]; snprintf(path,sizeof(path),"%s/animated.txt",dir);
    PackReader in;
    if (!packReaderOpen(&in,path)) return;
    char line[4096]; int cap=0, bad=0;
    while (packReadLine(&in,line,sizeof(line))) {
        char* s=trim(line);
        if (!*s || *s=='#') continue;
        unsigned long long key; int used=0;
        AnimShape sh; memset(&sh,0,sizeof(sh));
        int ok=sscanf(s,"%llx %d %d %d%n",&key,&sh.w,&sh.h,&sh.depth,&used)==4 && sh.w>0 && sh.h>0 && sh.w<=256 && sh.h<=256 &&
               (sh.depth==4 || sh.depth==8 || sh.depth==15);
        for (char* p=s+used; ok; ) {
            int x,y,w,h,n=0;
            while (isspace((unsigned char)*p)) ++p;
            if (!*p) break;
            if (sscanf(p,"%d,%d,%d,%d%n",&x,&y,&w,&h,&n)!=4 || sh.n==ANIM_RECTS || x<0 || y<0 || w<1 || h<1 || w>sh.w-x || h>sh.h-y) ok=0;   /* no x+w: it can pass INT_MAX */
            else { sh.r[sh.n][0]=(uint16_t)x; sh.r[sh.n][1]=(uint16_t)y; sh.r[sh.n][2]=(uint16_t)w; sh.r[sh.n][3]=(uint16_t)h; ++sh.n; p+=n; }
        }
        if (!ok || !sh.n) { ++bad; continue; }
        if (animPageCount==cap) {
            int n=cap?cap*2:64; __typeof__(animPages) t=realloc(animPages,(size_t)n*sizeof(*t));
            if (!t) break;
            animPages=t; cap=n;
        }
        animPages[animPageCount].key=(uint64_t)key; animPages[animPageCount].shape=sh; animPages[animPageCount].rooms=0;
        for (int i=0;i<roomCount;++i) animPages[animPageCount].rooms+=roomPages[i].texel==(uint64_t)key;
        ++animPageCount;
    }
    fclose(in.file);
    if (animPageCount || bad) fprintf(stderr,"texture pack: animated.txt: %d pages with an animated region%s\n",animPageCount,bad?" (some lines unreadable, skipped)":"");
}
/* The pages to try in the room the pack preloads now (roomField): those rooms.txt lists for it, and
 * those it lists for no room; the answers kept for the last room go. */
static void animatedRoom(void) {
    if (animField==roomField) return;
    animField=roomField; animCandidateCount=0; memset(animMemo,0,sizeof(animMemo));
    if (!animCandidates && !(animCandidates=malloc((size_t)animPageCount*sizeof(int)))) return;
    for (int i=0;i<animPageCount;++i) {
        int here=!animPages[i].rooms;
        for (int j=0;j<roomCount && !here;++j) here=roomPages[j].field==roomField && roomPages[j].texel==animPages[i].key;
        if (here) animCandidates[animCandidateCount++]=i;
    }
}
static uint64_t animByte(uint64_t h, uint8_t b) { return (h ^ b) * UINT64_C(1099511628211); }
/* texture.c's texel key (xgtex1, depth, size, the texels) with the shape's region read as 0. */
static uint64_t animStillKey(const DecodedTexture* d, const AnimShape* s) {
    uint64_t k=UINT64_C(14695981039346656037);
    for (const char* t="xgtex1"; *t; ++t) k=animByte(k,(uint8_t)*t);
    k=animByte(k,(uint8_t)s->depth);
    k=animByte(animByte(k,(uint8_t)s->w),(uint8_t)(s->w>>8)); k=animByte(animByte(k,(uint8_t)s->h),(uint8_t)(s->h>>8));
    uint8_t row[256];
    for (int y=0;y<s->h;++y) {
        memset(row,0,sizeof(row));
        for (int i=0;i<s->n;++i) if (y>=s->r[i][1] && y<s->r[i][1]+s->r[i][3]) memset(row+s->r[i][0],1,s->r[i][2]);
        if (s->depth==15) {
            const uint8_t* t=d->texels+(size_t)y*s->w*2;
            for (int x=0;x<s->w;++x) { k=animByte(k,row[x]?0:t[x*2]); k=animByte(k,row[x]?0:t[x*2+1]); }
        } else {
            const uint8_t* t=d->texels+(size_t)y*s->w;
            for (int x=0;x<s->w;++x) k=animByte(k,row[x]?0:t[x]);
        }
    }
    return k;
}
/* The animated page a decoded texture is (animPages index), -1 none; *still its still key. */
static int animatedPage(const DecodedTexture* d, uint64_t* still) {
    animatedRoom();
    if (!animCandidateCount || !d->texels) return -1;
    int sized=0;   /* a texture of no candidate's size and depth is none: no memo slot for it */
    for (int i=0;i<animCandidateCount && !sized;++i) {
        const AnimShape* s=&animPages[animCandidates[i]].shape;
        sized=s->w==d->request.w && s->h==d->request.h && s->depth==d->depth;
    }
    if (!sized) return -1;
    uint64_t t=d->texelKey;
    unsigned slot=(unsigned)((t^(t>>29))*UINT64_C(0x9E3779B97F4A7C15)>>40)&(ANIM_MEMO-1);
    if (animMemo[slot].page && animMemo[slot].texel==t) { *still=animMemo[slot].still; return animMemo[slot].page>0?animMemo[slot].page-1:-1; }
    int found=-1; uint64_t key=0;
    for (int i=0;i<animCandidateCount && found<0;++i) {
        const AnimShape* s=&animPages[animCandidates[i]].shape;
        if (s->w!=d->request.w || s->h!=d->request.h || s->depth!=d->depth) continue;
        int again=0;   /* a shape an earlier candidate had: its key is known already */
        for (int j=0;j<i && !again;++j) again=!memcmp(s,&animPages[animCandidates[j]].shape,sizeof(*s));
        if (again) continue;
        uint64_t k=animStillKey(d,s);
        for (int j=i;j<animCandidateCount;++j)
            if (animPages[animCandidates[j]].key==k && !memcmp(s,&animPages[animCandidates[j]].shape,sizeof(*s))) { found=animCandidates[j]; key=k; break; }
    }
    animMemo[slot].texel=t; animMemo[slot].still=key; animMemo[slot].page=found>=0?found+1:-1;
    if (found>=0 && spriteLogOn()) fprintf(stderr,"texture pack: page %016" PRIx64 " is animated page %016" PRIx64 " (its region as the game draws it)\n",t,key);
    *still=key; return found;
}
/* A patch across the region's edge: the image's pixels outside, the game's texels (nat, the patch
 * decoded from VRAM as it is) inside, at the image's scale; an index map when the GPU colours them
 * (as the page's own image), else RGBA. Kept by image, native content, palette and patch. */
static int animatedComposite(const DecodedTexture* d, Entry* e, const AnimShape* s, const DecodedTexture* nat, TextureRequest patch, TextureSample* out) {
    int indexed=isIndexMap(e->indexed) && gpuKeeps, sc=e->scale, cw=patch.w*sc, ch=patch.h*sc;
    size_t bytes=(size_t)cw*ch*(indexed?1:4);
    if (bytes>(4u<<20)) return 0;   /* the renderer copies it into each frame: drawn as the original instead */
    uint64_t palette=indexed?0:d->paletteKey;
    AnimComposite* c=NULL; AnimComposite* victim=&animComposites[0];
    for (int i=0;i<ANIM_SLOTS;++i) {
        AnimComposite* k=&animComposites[i];
        if (k->pixels && k->loaded==e->loaded && k->native==nat->texelKey && k->palette==palette && k->indexed==indexed &&
            k->u==patch.u && k->v==patch.v && k->w==patch.w && k->h==patch.h) { c=k; break; }
        if (!k->pixels ? victim->pixels!=NULL : (victim->pixels && k->touched<victim->touched)) victim=k;
    }
    if (!c) {
        c=victim;
        if (c->pixels) { animBytes-=c->bytes; free(c->pixels); c->pixels=NULL; }
        while (animBytes+bytes>ANIM_BYTES) {
            AnimComposite* old=NULL;
            for (int i=0;i<ANIM_SLOTS;++i) if (animComposites[i].pixels && (!old || animComposites[i].touched<old->touched)) old=&animComposites[i];
            if (!old) break;
            animBytes-=old->bytes; free(old->pixels); old->pixels=NULL;
        }
        if (!(c->pixels=malloc(bytes))) return 0;
        int pu=patch.u-d->request.u, pv=patch.v-d->request.v, stride=e->w*sc;
        uint8_t inside[256];
        for (int ty=0;ty<patch.h;++ty) {
            memset(inside,0,sizeof(inside));
            for (int i=0;i<s->n;++i) {
                int x0=s->r[i][0]-pu, x1=x0+s->r[i][2];
                if (pv+ty<s->r[i][1] || pv+ty>=s->r[i][1]+s->r[i][3]) continue;
                if (x0<0) x0=0;
                if (x1>patch.w) x1=patch.w;
                if (x1>x0) memset(inside+x0,1,(size_t)(x1-x0));
            }
            for (int sy=0;sy<sc;++sy) {
                size_t at=(size_t)((pv+ty)*sc+sy)*stride+(size_t)pu*sc;
                uint8_t* dst=c->pixels+(size_t)(ty*sc+sy)*cw*(indexed?1:4);
                for (int x=0;x<cw;++x) {
                    int tx=x/sc;
                    if (indexed) { dst[x]=inside[tx]?nat->texels[(size_t)ty*patch.w+tx]:e->indices[at+x]; continue; }
                    uint8_t* p=dst+x*4;
                    if (inside[tx]) { memcpy(p,nat->rgba+((size_t)ty*patch.w+tx)*4,4); continue; }
                    if (!isIndexMap(e->indexed)) { memcpy(p,e->rgba+(at+x)*4,4); continue; }
                    uint16_t word=d->palette[e->indices[at+x]];
                    for (int k=0;k<3;++k) { int v=(word>>(k*5))&31; p[k]=(uint8_t)((v<<3)|(v>>2)); }
                    p[3]=word==0?0:word&0x8000?128:255;
                }
            }
        }
        c->loaded=e->loaded; c->native=nat->texelKey; c->palette=palette; c->indexed=indexed;
        c->u=patch.u; c->v=patch.v; c->w=patch.w; c->h=patch.h; c->bytes=bytes; animBytes+=bytes; c->revision=newRevision();
    }
    c->touched=++animClock;
    ++stats.draws;
    *out=(TextureSample){indexed?NULL:c->pixels,c->revision,c->u,c->v,c->w,c->h,sc,indexed?c->pixels:NULL,0};
    return 1;
}
static int sampleEntry(const DecodedTexture* d, Entry* e, TextureRequest patch, int filter, TextureSample* out);
/* packSample's first step: -1 not an animated page (the usual look-ups follow), 0 drawn as the
 * original, 1 *out set. */
static int animatedSample(const DecodedTexture* d, TextureRequest patch, int filter, TextureSample* out) {
    uint64_t still;
    int page=animPageCount?animatedPage(d,&still):-1;
    if (page<0) return -1;
    const AnimShape* s=&animPages[page].shape;
    Entry* e=lookupKey(still,d->paletteKey,0,d->request.w,d->request.h,d->paletteSize);
    if (!entryLoaded(e) && !e->pending && d->paletteSize) e=lookupKey(still,0,1,d->request.w,d->request.h,d->paletteSize);
    if (!entryLoaded(e)) return e->pending?0:-1;   /* still loading: the original meanwhile; no file: as any page */
    if (replacementsHidden) return 0;
    int pu=patch.u-d->request.u, pv=patch.v-d->request.v, within=0, across=0;
    for (int i=0;i<s->n;++i) {
        int x0=s->r[i][0], y0=s->r[i][1], x1=x0+s->r[i][2], y1=y0+s->r[i][3];
        if (pu>=x1 || pv>=y1 || pu+patch.w<=x0 || pv+patch.h<=y0) continue;
        across=1;
        if (pu>=x0 && pv>=y0 && pu+patch.w<=x1 && pv+patch.h<=y1) within=1;
    }
    if (!across) return sampleEntry(d,e,patch,filter,out);
    if (within && filter==TEXTURE_FILTER_NEAREST) return 0;
    TextureRequest plain=patch; plain.stableFrom=plain.stableTo=0;
    const DecodedTexture* nat=textureCacheGet(plain);
    if (!nat || !nat->texels || nat->request.w!=patch.w || nat->request.h!=patch.h) return 0;
    return animatedComposite(d,e,s,nat,patch,out);
}
/* ---- the Beetle PSX HW pack (beetle_pack) ---- */
static uint32_t beetleSlot(uint32_t upload, uint32_t palette) {
    uint64_t k=((uint64_t)upload<<32|palette)*0x9E3779B97F4A7C15ull;
    return (uint32_t)(k>>32)&(uint32_t)(beetleCap-1);
}
static void beetleAdd(uint32_t upload, uint32_t palette, const char* name) {
    if ((beetleCount+1)*2>beetleCap) {
        size_t cap=beetleCap?beetleCap*2:1024;
        __typeof__(beetleNames) t=calloc(cap,sizeof(*t)); if (!t) return;
        __typeof__(beetleNames) old=beetleNames; size_t oldCap=beetleCap;
        beetleNames=t; beetleCap=cap; beetleCount=0;
        for (size_t i=0;i<oldCap;++i) if (old[i].name) {
            uint32_t j=beetleSlot(old[i].upload,old[i].palette);
            while (beetleNames[j].name) j=(j+1)&(uint32_t)(beetleCap-1);
            beetleNames[j]=old[i]; ++beetleCount;
        }
        free(old);
    }
    uint32_t j=beetleSlot(upload,palette);
    while (beetleNames[j].name) {
        if (beetleNames[j].upload==upload && beetleNames[j].palette==palette) return; /* the first spelling met */
        j=(j+1)&(uint32_t)(beetleCap-1);
    }
    beetleNames[j].upload=upload; beetleNames[j].palette=palette; beetleNames[j].name=SDL_strdup(name);
    if (beetleNames[j].name) ++beetleCount;
    if (upload==0) { beetleUploadHasZero=1; return; }
    if ((beetleUploadCount+1)*2>beetleUploadCap) {
        size_t cap=beetleUploadCap?beetleUploadCap*2:256;
        uint32_t* t=calloc(cap,sizeof(*t));
        if (t) {
            uint32_t* old=beetleUploads; size_t oldCap=beetleUploadCap;
            beetleUploads=t; beetleUploadCap=cap; beetleUploadCount=0;
            for (size_t i=0;i<oldCap;++i) if (old[i]) {
                uint32_t k=(uint32_t)(((uint64_t)old[i]*0x9E3779B97F4A7C15ull)>>32)&(uint32_t)(beetleUploadCap-1);
                while (beetleUploads[k]) k=(k+1)&(uint32_t)(beetleUploadCap-1);
                beetleUploads[k]=old[i]; ++beetleUploadCount;
            }
            free(old);
        }
    }
    if (beetleUploadCap) {
        uint32_t k=(uint32_t)(((uint64_t)upload*0x9E3779B97F4A7C15ull)>>32)&(uint32_t)(beetleUploadCap-1);
        while (beetleUploads[k]) {
            if (beetleUploads[k]==upload) return;
            k=(k+1)&(uint32_t)(beetleUploadCap-1);
        }
        beetleUploads[k]=upload; ++beetleUploadCount;
    }
}
int texturePackBeetleHasUpload(uint32_t upload) {
    if (!bstats.enabled) return 0;
    if (upload==0) return beetleUploadHasZero;
    if (!beetleUploadCap) return 0;
    for (uint32_t k=(uint32_t)(((uint64_t)upload*0x9E3779B97F4A7C15ull)>>32)&(uint32_t)(beetleUploadCap-1);
         beetleUploads[k]; k=(k+1)&(uint32_t)(beetleUploadCap-1))
        if (beetleUploads[k]==upload) return 1;
    return 0;
}
/* The name's place in beetleNames; beetleCap: the pack has none. */
static size_t beetleIndex(uint32_t upload, uint32_t palette) {
    if (!beetleCount) return beetleCap;
    for (uint32_t j=beetleSlot(upload,palette); beetleNames[j].name; j=(j+1)&(uint32_t)(beetleCap-1))
        if (beetleNames[j].upload==upload && beetleNames[j].palette==palette) return j;
    return beetleCap;
}
static const char* beetleName(uint32_t upload, uint32_t palette) {
    size_t j=beetleIndex(upload,palette);
    return j<beetleCap?beetleNames[j].name:NULL;
}
static int byUpload(const void* a, const void* b) {
    const __typeof__(*beetleNames) *p=&beetleNames[*(const int*)a], *q=&beetleNames[*(const int*)b];
    if (p->upload!=q->upload) return p->upload<q->upload?-1:1;
    return p->palette<q->palette?-1:p->palette>q->palette;
}
/* The folder has been read: what is kept beside its names. */
static void beetleNamesRead(void) {
    if (!beetleCount) return;
    beetleSizes=calloc(beetleCap,sizeof(*beetleSizes));
    beetleMet=calloc(beetleCap,1);
    beetleOrder=malloc(beetleCount*sizeof(*beetleOrder));
    size_t cap=64; while (cap<beetleCount*2) cap*=2;
    beetlePalettes=calloc(cap,sizeof(*beetlePalettes));
    if (!beetleSizes || !beetleMet || !beetleOrder || !beetlePalettes) { beetleNamesFree(); return; }
    beetlePaletteCap=cap;
    size_t n=0;
    for (size_t i=0;i<beetleCap;++i) if (beetleNames[i].name) {
        beetleOrder[n++]=(int)i;
        uint32_t palette=beetleNames[i].palette;
        if (!palette) continue;
        size_t k=beetlePaletteSlot(palette);
        if (!beetlePalettes[k].palette) { beetlePalettes[k].palette=palette; ++beetlePaletteCount; }
    }
    qsort(beetleOrder,n,sizeof(*beetleOrder),byUpload);
}
/* The sizes an upload can have, in halfwords and rows, that a picture is a picture of. */
static int beetleShapes(uint32_t upload, uint32_t palette, uint32_t size, BeetleShape out[10]) {
    int n=0, pw=(int)(size>>16), ph=(int)(size&0xFFFF);
    for (int scale=1;size && scale<=16;scale*=2)
        for (int texels=palette?4:1;texels>=(palette?2:1);texels/=2) {
            int w=pw/(scale*texels), h=ph/scale;
            if (w*scale*texels==pw && h*scale==ph && w>=1 && w<=VRAM_W && h>=1 && h<=VRAM_H) out[n++]=(BeetleShape){upload,w,h};
        }
    return n;
}
int texturePackBeetleShapes(BeetleShape** uploads, int* uploadCount, BeetleShape** palettes, int* paletteCount, SDL_AtomicInt* stop) {
    *uploads=malloc((beetleCount+1)*10*sizeof(**uploads)); *uploadCount=0;
    *palettes=malloc((beetlePaletteCount+1)*2*sizeof(**palettes)); *paletteCount=0;
    if (!beetleOrder || !*uploads || !*palettes) return 0;
    for (size_t i=0;i<beetleCount;) {
        uint32_t upload=beetleNames[beetleOrder[i]].upload;
        BeetleShape shapes[10]; int count=-1;
        for (;beetleOf(i,upload);++i) { /* every picture of the upload has to fit it */
            if (SDL_GetAtomicInt(stop)) return 0;
            uint32_t size=beetleSize((size_t)beetleOrder[i]);
            BeetleShape own[10]; int n=beetleShapes(upload,beetleNames[beetleOrder[i]].palette,size,own), kept=0;
            if (!n) continue;
            if (count<0) { memcpy(shapes,own,sizeof(own)); count=n; continue; }
            for (int a=0;a<count;++a) for (int b=0;b<n;++b) if (shapes[a].w==own[b].w && shapes[a].h==own[b].h) { shapes[kept++]=shapes[a]; break; }
            count=kept;
        }
        for (int a=0;a<count;++a) (*uploads)[(*uploadCount)++]=shapes[a];
    }
    for (size_t k=0;k<beetlePaletteCap;++k) if (beetlePalettes[k].palette) {
        (*palettes)[(*paletteCount)++]=(BeetleShape){beetlePalettes[k].palette,16,1};
        (*palettes)[(*paletteCount)++]=(BeetleShape){beetlePalettes[k].palette,256,1};
    }
    return *uploadCount>0;
}
int texturePackBeetleAnyPalette(uint32_t upload, const uint32_t* palettes, int count) {
    for (size_t i=beetleFirst(upload);beetleOf(i,upload);++i) {
        uint32_t palette=beetleNames[beetleOrder[i]].palette;
        if (!palette) return 1;
        int low=0, high=count;
        while (low<high) { int mid=(low+high)/2; if (palettes[mid]<palette) low=mid+1; else high=mid; }
        if (low<count && palettes[low]==palette) return 1;
    }
    return 0;
}
static void beetleNamesFree(void) {
    for (size_t i=0;i<beetleCap;++i) SDL_free(beetleNames[i].name);
    free(beetleNames); beetleNames=NULL; beetleCap=beetleCount=0;
    free(beetleUploads); beetleUploads=NULL; beetleUploadCap=beetleUploadCount=0; beetleUploadHasZero=0;
    free(beetleSizes); beetleSizes=NULL; free(beetleMet); beetleMet=NULL; free(beetleOrder); beetleOrder=NULL; aheadRests=0;
    free(beetlePalettes); beetlePalettes=NULL; beetlePaletteCap=beetlePaletteCount=0;
}
/* A file name the core asks for: hex digits, no leading zero (0 is "0"), either case. */
static int beetleHex(const char* s, size_t n, uint32_t* out) {
    if (n<1 || n>8 || (n>1 && s[0]=='0')) return 0;
    uint32_t v=0;
    for (size_t i=0;i<n;++i) {
        int c=(unsigned char)s[i], d=c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:-1;
        if (d<0) return 0;
        v=v<<4|(uint32_t)d;
    }
    *out=v; return 1;
}
static int beetleNamed(const char* dirname, const char* name, uint32_t* upload, uint32_t* palette) {
    size_t n=strlen(name);
    const char* dash=strchr(name,'-');
    if (n<=4 || SDL_strcasecmp(name+n-4,".png") || !dash ||
        !beetleHex(name,(size_t)(dash-name),upload) || !beetleHex(dash+1,(size_t)(name+n-4-dash-1),palette)) return 0;
    char path[PATH_BYTES+300]; SDL_PathInfo info;
    snprintf(path,sizeof(path),"%s%s",dirname,name);
    return SDL_GetPathInfo(path,&info) && info.type==SDL_PATHTYPE_FILE;
}
static SDL_EnumerationResult SDLCALL beetleScan(void* user, const char* dirname, const char* name) {
    (void)user;
    uint32_t upload, palette;
    if (beetleNamed(dirname,name,&upload,&palette)) beetleAdd(upload,palette,name);
    return SDL_ENUM_CONTINUE;
}
/* A pack unpacks into a folder of its own, named after the game: chosen one folder too high, it is found in there. */
typedef struct { int files; char inner[PATH_BYTES]; } BeetleProbe;
static SDL_EnumerationResult SDLCALL beetleProbe(void* user, const char* dirname, const char* name) {
    uint32_t upload, palette;
    if (!beetleNamed(dirname,name,&upload,&palette)) return SDL_ENUM_CONTINUE;
    ((BeetleProbe*)user)->files=1; return SDL_ENUM_SUCCESS;
}
static SDL_EnumerationResult SDLCALL beetleProbeInner(void* user, const char* dirname, const char* name) {
    BeetleProbe *found=user, inner={0};
    char path[PATH_BYTES];
    int n=snprintf(path,sizeof(path),"%s%s",dirname,name);
    if (n<0 || (size_t)n>=sizeof(path) || !isDirectory(path)) return SDL_ENUM_CONTINUE;
    SDL_EnumerateDirectory(path,beetleProbe,&inner);
    if (inner.files && (!found->files || strcmp(path,found->inner)<0)) { found->files=1; memcpy(found->inner,path,(size_t)n+1); }
    return SDL_ENUM_CONTINUE;
}
int texturePackBeetleIn(const char* folder, char* out, size_t size) {
    BeetleProbe found={0};
    if (!folder || !*folder || strlen(folder)>=sizeof(found.inner)) return 0;
    SDL_EnumerateDirectory(folder,beetleProbe,&found);
    if (found.files) snprintf(found.inner,sizeof(found.inner),"%s",folder);
    else SDL_EnumerateDirectory(folder,beetleProbeInner,&found);
    if (!found.files || strlen(found.inner)>=size) return 0;
    snprintf(out,size,"%s",found.inner); return 1;
}
static void beetleReload(void) {
    static int described;
    if (!described) {
        described=1;
        settingsDescribe("beetle_pack","Beetle PSX HW replacement folder (<game>-texture-replacements: <upload>-<palette>.png files) drawn where a category uses the texture pack; none or empty: off");
        settingsDescribe("beetle_pack_order","ours (default: our texture pack's images win where both have one) or beetle");
        settingsDescribe("beetle_pack_cache_mb","With a Beetle pack: the pack images' memory in MB at least (64..4096, default 768, on Android 512)");
        settingsDescribe("beetle_pack_ahead","A Beetle pack's pictures are decoded as their uploads come (1, default) or at their first draw (0, debug)");
        settingsDescribe("beetle_pack_log","Debug: append each Beetle pack name the draws meet (as the core's dump names it) to this file");
    }
    beetleFindStop();
    beetleNamesFree();
    memset(&bstats,0,sizeof(bstats)); ++beetleGeneration;
    beetleBytes=0;
    const char* s=settingsGet("beetle_pack");
    beetleDir[0]=0;
    if (s && *s && SDL_strcasecmp(s,"none") && strlen(s)<sizeof(beetleDir)) snprintf(beetleDir,sizeof(beetleDir),"%s",s);
    const char* order=settingsGet("beetle_pack_order");
    beetleFirstSetting=order && !SDL_strcasecmp(order,"beetle");
    bstats.first=beetleFirstSetting;
    beetleNameLogOpen(settingsGet("beetle_pack_log"));
    const char* ahead=settingsGet("beetle_pack_ahead");
    aheadOn=!(ahead && !strcmp(ahead,"0"));
    if (!beetleDir[0]) {
        snprintf(bstats.message,sizeof(bstats.message),"Off");
        beetleTrackEnable(0); textureBeetleReset(); return;
    }
    size_t len=strlen(beetleDir);
    while (len>1 && (beetleDir[len-1]=='/' || beetleDir[len-1]=='\\')) beetleDir[--len]=0;
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(beetleDir,&info) || info.type!=SDL_PATHTYPE_DIRECTORY) {
        snprintf(bstats.message,sizeof(bstats.message),"Folder unavailable; using original textures");
        fprintf(stderr,"beetle pack: %s: %s\n",beetleDir,bstats.message);
        beetleDir[0]=0; beetleTrackEnable(0); textureBeetleReset(); return;
    }
    SDL_EnumerateDirectory(beetleDir,beetleScan,NULL);
    beetleNamesRead();
    bstats.files=(int)beetleCount;
    long mb=settingsInt("beetle_pack_cache_mb",BEETLE_CACHE_MB);
    beetleBytes=(size_t)(mb<64?64:mb>4096?4096:mb)*1024u*1024u;
#if SDL_VERSION_ATLEAST(3,4,0)
    bstats.enabled=beetleCount>0;
    snprintf(bstats.message,sizeof(bstats.message),beetleCount?"Ready; %d replacements, drawn as their uploads are seen":"No <upload>-<palette>.png files in the folder",bstats.files);
#else
    snprintf(bstats.message,sizeof(bstats.message),"PNG packs require SDL 3.4");
#endif
    beetleTrackEnable(bstats.enabled);
    textureBeetleReset();
    fprintf(stderr,"beetle pack: %s (%d replacements)\n",beetleDir,bstats.files);
}
int texturePackBeetleEnabled(void) { load(); return bstats.enabled; }
int texturePackActive(void) { load(); return stats.enabled || bstats.enabled; }
/* gpuInit: a chosen Beetle pack is read now, so its upload tracking sees the boot's first uploads. */
void texturePackBeetleInit(void) {
    const char* s=settingsGet("beetle_pack");
    if (s && *s && SDL_strcasecmp(s,"none")) load();
}
uint64_t texturePackBeetleGeneration(void) { poll(); return beetleGeneration; }
int texturePackGpuKeeps(void) { return gpuKeeps; }
const char* texturePackBeetleRoot(void) { load(); return beetleDir; }
void texturePackBeetleSetRoot(const char* s) {
    load(); if (!s) s="";
    if (strlen(s)>=sizeof(beetleDir)) { snprintf(bstats.message,sizeof(bstats.message),"Folder path too long; previous selection kept"); return; }
    settingsSet("beetle_pack",s[0]?s:"none"); settingsSave(); texturePackReload();
}
int texturePackBeetleFirst(void) { load(); return beetleFirstSetting; }
void texturePackBeetleSetFirst(int first) {
    load(); beetleFirstSetting=first!=0; bstats.first=beetleFirstSetting;
    settingsSet("beetle_pack_order",first?"beetle":"ours"); settingsSave();
}
void texturePackBeetleStats(BeetlePackStats* out) { load(); *out=bstats; }
int texturePackBeetleImage(uint32_t upload, uint32_t palette, int w, int h, TexturePackImage* out) {
    memset(out,0,sizeof(*out));
    if (!bstats.enabled || w<1 || h<1 || !beetleName(upload,palette)) return 0;
    Entry* e=lookupKey(upload,palette,BEETLE_KIND,w,h,0);
    /* A rotating highlight uses a new palette every few vblanks. If its
     * first draw was native, finish that step the same way. Consecutive
     * draws can be six vblanks apart at real speed. Cap the hold at eight.
     * Unsigned differences also end the hold on a backwards clock jump. */
    /* The clock is stopped for a photo. Use a finished page immediately
     * and leave the first and last draws in play alone. */
    if (e->nativeSeen && hwVSyncCount && !(pcPhotoDrawing && pcPhotoDrawing())) {
        uint32_t now=hwVSyncCount();
        if (e->pending || (now-e->native.last<8 && now-e->native.first<8)) {
            e->native.last=now;
            return -1;
        }
        e->nativeSeen=0;
        if (spriteLogOn() && entryLoaded(e))
            fprintf(stderr,"texture pack: %x-%x first native at %u, last at %u, replaced at %u\n",
                    upload,palette,e->native.first,e->native.last,now);
    }
    if (e->pending) return -1;
    if (!entryLoaded(e)) return 0;
#ifdef _WIN32 /* an empty page that is read gets memory of its own here */
    { size_t all=(size_t)e->w*e->h*e->scale*e->scale*4; stats.bytes+=all-e->bytes; e->bytes=all; }
#endif
    out->rgba=e->rgba; out->w=e->w; out->h=e->h; out->scale=e->scale; out->revision=e->loaded;
    return 1;
}
static int beetleSample(const DecodedTexture* d, TextureRequest patch, TextureSample* out) {
    if (!bstats.enabled) return 0;
    beetleNameLogPatch(patch,hwVSyncCount?hwVSyncCount():0);
    return textureBeetleSample(d,patch,out);
}

int texturePackGlyph(uint64_t key, int w, int h, int limit, const uint8_t** indices, int* scale) {
    if (!texturePackEnabled() || w<1 || h<1 || w>256 || h>64 || limit<1 || limit>256) return 0;
    DecodedTexture d={0}; d.texelKey=key; d.request.w=w; d.request.h=h; d.paletteSize=limit;
    Entry* e=lookup(&d,2);
    if (!e->indices || replacementsHidden) return 0;
    *indices=e->indices; *scale=e->scale; return 1;
}
int textureHDGlyph(uint64_t key,int w,int h,int limit,const uint8_t** indices,int* scale) {
    load();
    if(!glyphDir[0] || w<1 || h<1 || w>256 || h>64 || limit<1 || limit>256)return 0;
    DecodedTexture d={0};d.texelKey=key;d.request.w=w;d.request.h=h;d.paletteSize=limit;
    Entry* e=lookup(&d,3);
    if(!e->indices || replacementsHidden)return 0;
    *indices=e->indices;*scale=e->scale;return 1;
}
static int sampleEntry(const DecodedTexture* d, Entry* e, TextureRequest patch, int filter, TextureSample* out);
static int packSample(const DecodedTexture* d, TextureRequest patch, int filter, TextureSample* out);
int texturePackSample(const DecodedTexture* d, TextureRequest patch, int filter, TextureSample* out) {
    if (d && texturePackEnabled()) roomsPreload();
    if (!d || !(texturePackEnabled() || bstats.enabled) || patch.w<1 || patch.h<1 || patch.u<d->request.u || patch.v<d->request.v ||
        patch.u+patch.w>d->request.u+d->request.w || patch.v+patch.h>d->request.v+d->request.h) return 0;
    roomDrawnNow();
    pageLoading = 0;
    lookupDraw=1;   /* a page still loading: waited for in a room's first frames (pageDrawnLoading) */
    int got=packSample(d,patch,filter,out);
    lookupDraw=0;
    /* A later lookup can still have supplied a replacement. */
    if (pageLoading && !got && !replacementsHidden) drewLoading = 1;
    return got;
}
static int packSample(const DecodedTexture* d, TextureRequest patch, int filter, TextureSample* out) {
    /* A Beetle pack's image first (beetle_pack_order=beetle) or after ours (the default) */
    if (beetleFirstSetting && beetleSample(d,patch,out)) return !replacementsHidden;
    if (!stats.enabled) return !beetleFirstSetting && beetleSample(d,patch,out) && !replacementsHidden;
    int animated=animatedSample(d,patch,filter,out);   /* a page with an animated region (animated.txt) */
    if (animated>=0) return animated;
    Entry* e=NULL;
    if (packVariant==1 || packVariant==2) e=lookup(d,packVariant==1?WIDE_L_KIND:WIDE_R_KIND);
    if (!e || !entryLoaded(e)) e=lookup(d,0); /* Exact RGBA pair wins; indexed file ignores CLUT key. */
    if (!entryLoaded(e) && d->paletteSize) e=lookup(d,1);
    if (!entryLoaded(e) && d->request.stableTo && rectKeys) {
        /* Before stable regions this patch was a texture of its own: packs
         * made then name it by its own content. */
        TextureRequest plain=patch; plain.stableFrom=plain.stableTo=0;
        const DecodedTexture* p=textureCacheGet(plain);
        if (p) {
            Entry* f=lookup(p,0);
            if (!entryLoaded(f) && p->paletteSize) f=lookup(p,1);
            if (entryLoaded(f)) { d=p; e=f; }
        }
    }
    if (!entryLoaded(e)) return !beetleFirstSetting && beetleSample(d,patch,out) && !replacementsHidden;
    if (replacementsHidden) return 0;
    return sampleEntry(d,e,patch,filter,out);
}
/* Sprites -> Cel 8x: the field sprite cel library, index maps keyed by the
 * sampled sheet rectangle, independent of the user's texture pack root. */
int textureSpriteCelEnabled(void) { load(); return spriteDir[0]!=0; }

static int cellKnown(uint64_t key);
/* The extras' viewers (texture.h texturePackFind): the libraries' images by content key. */
int texturePackFind(int library, uint64_t texel, uint64_t palette, int w, int h, int limit, TexturePackImage* out) {
    memset(out,0,sizeof(*out));
    if (w<1 || h<1 || w>256 || h>256) return 0;
    Entry* e=NULL;
    if (library==TEXTURE_FIND_PACK) {
        if (!texturePackEnabled()) return 0;
        e=lookupKey(texel,palette,0,w,h,limit);
        if (!entryLoaded(e) && !e->pending && limit) e=lookupKey(texel,0,1,w,h,limit);
    } else if (library==TEXTURE_FIND_CEL) {
        if (!textureSpriteCelEnabled() || !limit || !cellKnown(texel)) return 0;
        e=lookupKey(texel,0,4,w,h,limit);
    } else return 0;
    if (e->pending) return -1;
    if (!entryLoaded(e)) return 0;
    out->rgba=isIndexMap(e->indexed)?NULL:e->rgba; out->indices=isIndexMap(e->indexed)?e->indices:NULL;
    out->w=e->w; out->h=e->h; out->scale=e->scale; out->revision=e->loaded;
    out->palette=NULL; out->paletteSize=0;
    if (library==TEXTURE_FIND_CEL && out->indices) {
        int ps=0; const uint32_t* pal=spriteCelPalette(texel,&ps);
        if (pal && ps>0) { out->palette=pal; out->paletteSize=ps; }
    }
    return 1;
}
int textureSpriteCelKnown(uint64_t key) { return textureSpriteCelEnabled() && cellKnown(key); }

/* The pose with this key (the pose cache, above): loaded, or decoded here, now, when it is not (yet). */
const SpritePose* texturePoseGet(uint64_t key) {
    load();
    if (!spriteDir[0] || !key) return NULL;
    posePoll();
    unsigned now=poseNow();
    PoseSlot* s=poseFind(key); int fresh=0;
    if (s) {
        s->touched=++poseClock;
        if (s->state==1) { s->used=now; return &s->pose; }
        if (s->state==2) return NULL;
        /* queued, not decoded yet: decoded here (the picture never shows the native sprite first); the
         * loader's result is dropped, or it skips the job when it has not started it */
        SDL_SetAtomicInt(&s->job->cancel,1); s->job=NULL; s->serial=++poseSerials; ++stats.poseLate;
    } else {
        if (!(s=poseNew(key))) return NULL;   /* every slot held by the last two ordering tables */
        fresh=1;
    }
    PoseRead r;
    uint64_t t0=cpuTimingOn?SDL_GetTicksNS():0;
    CPU_TIME_BEGIN(CPU_LOAD);
    poseRead(key,&r);
    CPU_TIME_END(CPU_LOAD);
    if (cpuTimingOn && r.status) loadTimed(2,SDL_GetTicksNS()-t0);
    poseInstall(s,&r); free(r.indices); free(r.ownPalette);
    if (s->state!=1) return NULL;
    ++stats.poseSync; s->used=now;
    if (spriteLogOn()) fprintf(stderr,"sprite pose: %016" PRIx64 " decoded on the game thread (%s)\n",key,fresh?"not queued":"queued, not decoded yet");
    if (fresh) poseFirstSight(key);
    return &s->pose;
}

/* A walk can lose every redrawn cell for several steps. Keep tracking the
 * actor through those poses using its own native indices. Assemble in the
 * key's reference frame, borrowing each cell for one copy only. Filtered
 * endpoints can also draw the composite. It is never a library hit. */
const SpritePose* texturePoseFromCells(PoseGroup* g) {
    g->nativeCells=NULL;
    PoseSlot* s=poseFind(g->key);
    if (!s || s->state!=2 || s->noCells || g->n<1 || g->n>POSE_PARTS || g->ref<0 || g->ref>=g->n) return NULL;
    const PosePart* ref=&g->part[g->ref];
    int sx=ref->sx[1]-ref->sx[0], sy=ref->sy[2]-ref->sy[0];
    if (!sx || !sy || ref->cell.w<1 || ref->cell.w>256 || ref->cell.h<1 || ref->cell.h>256) return NULL;
    int x[POSE_PARTS], y[POSE_PARTS], dx[POSE_PARTS], dy[POSE_PARTS];
    int left=0, top=0, right=0, bottom=0;
    int allNative=1;
    uint64_t keys[POSE_PARTS];
    for (int i=0; i<g->n; ++i) {
        const PosePart* part=&g->part[i];
        TextureRequest r=part->cell;
        if (!part->space || part->sx[2]!=part->sx[0] || part->sy[1]!=part->sy[0]) return NULL;
        /* Some frames retain an empty slot for an absent limb. */
        if (!r.w && !r.h && part->sx[1]==part->sx[0] && part->sy[2]==part->sy[0]) continue;
        if (r.w<1 || r.h<1 || r.w>256 || r.h>256 || r.clut!=ref->cell.clut || (r.tpage&0x180)) return NULL;
        int ox=(part->sx[0]-ref->sx[0])*ref->cell.w, oy=(part->sy[0]-ref->sy[0])*ref->cell.h;
        int ux=(part->sx[1]-part->sx[0])*ref->cell.w, vy=(part->sy[2]-part->sy[0])*ref->cell.h;
        if (ox%sx || oy%sy || abs(ux)!=abs(sx)*r.w || abs(vy)!=abs(sy)*r.h) return NULL;
        if (s->pose.indices) continue; /* the pose key omits the palettes and exact scale */
        x[i]=ox/sx; y[i]=oy/sy; dx[i]=ux/sx; dy[i]=vy/sy;
        left=SDL_min(left,x[i]+SDL_min(0,dx[i])); top=SDL_min(top,y[i]+SDL_min(0,dy[i]));
        right=SDL_max(right,x[i]+SDL_max(0,dx[i])); bottom=SDL_max(bottom,y[i]+SDL_max(0,dy[i]));
        uint64_t key=textureTexelKey(r);
        keys[i]=key && cellKnown(key) ? key : 0;
        if (keys[i]) allNative=0;
    }
    if (s->pose.indices) {
        if (s->nativeCells.indices) g->nativeCells=&s->nativeCells;
        s->used=poseNow();
        return &s->pose;
    }
    int w=right-left, h=bottom-top;
    if (w>MOTION_MAX || h>MOTION_MAX) { s->noCells=1; return NULL; }
    size_t area=(size_t)w*h*MOTION_SCALE*MOTION_SCALE;
    /* A native endpoint keeps one sample per source texel. Treating the
     * repeated 8x motion indices as a redraw would shrink a bilinear tap
     * to 1/8 of its normal width. Clear padding gives the silhouette a
     * transparent neighbour even when the last texel contains ink. */
    size_t extra=allNative ? (size_t)(w+4)*(h+4) : 0;
    if (area>1024*1024 || poseBytes+posePendingBytes+area+extra>poseLimit) return NULL;
    uint8_t* pixels=calloc(area+extra,1);
    if (!pixels) return NULL;
    /* sprite.c prepends each packet to the ordering table. Paint the
     * last submitted part first so the frontmost parts stay in front. */
    const uint32_t* commonPal=NULL; int commonPalSize=0, sawOwned=0, sawLive=0;
    for (int i=g->n-1; i>=0; --i) {
        TextureRequest r=g->part[i].cell;
        if (!r.w) continue;
        const uint8_t* data;
        int scale;
        if (keys[i]) {
            TexturePackImage image;
            if (texturePackFind(TEXTURE_FIND_CEL,keys[i],0,r.w,r.h,16,&image)!=1 ||
                !image.indices || image.scale!=MOTION_SCALE) { free(pixels); return NULL; }
            if (image.palette && image.paletteSize>0) {
                if (sawLive || (sawOwned && (commonPal!=image.palette || commonPalSize!=image.paletteSize))) {
                    free(pixels); return NULL;
                }
                commonPal=image.palette; commonPalSize=image.paletteSize; sawOwned=1;
            } else {
                if (sawOwned) { free(pixels); return NULL; }
                sawLive=1;
            }
            data=image.indices;
            scale=MOTION_SCALE;
        } else {
            if (sawOwned) { free(pixels); return NULL; }
            sawLive=1;
            const DecodedTexture* d=textureCacheGet(r);
            if (!d || d->paletteSize!=16 || !d->texels) { free(pixels); return NULL; }
            data=d->texels;
            scale=1;
        }
        int ox=(x[i]-left)*MOTION_SCALE-(dx[i]<0), oy=(y[i]-top)*MOTION_SCALE-(dy[i]<0);
        for (int v=0; v<r.h*MOTION_SCALE; ++v) {
            int row=oy+(dy[i]<0?-v:v);
            const uint8_t* src=data+(v*scale/MOTION_SCALE)*r.w*scale;
            for (int u=0; u<r.w*MOTION_SCALE; ++u) {
                uint8_t ink=src[u*scale/MOTION_SCALE];
                if (ink) pixels[row*w*MOTION_SCALE+ox+(dx[i]<0?-u:u)]=ink;
            }
        }
    }
    s->pose=(SpritePose){w,h,MOTION_SCALE,{left,right,left},{top,top,bottom},pixels,newRevision(),commonPal,commonPalSize};
    if (extra) {
        uint8_t* native=pixels+area;
        for (int y=0;y<h;++y)
            for (int x=0;x<w;++x)
                native[(y+2)*(w+4)+x+2]=pixels[(y*w*MOTION_SCALE+x)*MOTION_SCALE];
        s->nativeCells=(SpritePose){w+4,h+4,1,{left-2,right+2,left-2},{top-2,top-2,bottom+2},native,newRevision(),NULL,0};
        g->nativeCells=&s->nativeCells;
    }
    s->bytes+=area+extra; poseBytes+=area+extra;
    if (poseBytes>posePeak) posePeak=poseBytes;
    s->used=poseNow();
    return &s->pose;
}

static int motionDrawing(const SpritePose* p, const SpritePose* end) {
    return p && motionCel(p) && (p->a[1]<p->a[0])==(end->a[1]<end->a[0]) &&
           (p->b[2]<p->b[0])==(end->b[2]<end->b[0]);
}

/* The three drawings live in the destination's reference frame. Never
 * synthesize flow across a change of view, including a mirror flip. */
const SpritePose* texturePoseTurn(uint64_t from, uint64_t to, unsigned phase) {
    if (phase >= 3 || !from || !to || from == to) return NULL;
    uint64_t mid = spritePoseTween(from, to);
    /* Avoid filesystem probes on ordinary turns in indexed packs. */
    if (spritePoseCount && !poseSamePart(mid, to)) return NULL;
    const SpritePose* dest = texturePoseGet(to);
    if (!dest || !motionCel(dest)) return NULL;
    const SpritePose* m = texturePoseGet(mid);
    if (!motionDrawing(m, dest)) return NULL;
    const SpritePose* q1 = texturePoseGet(spritePoseTween(from, mid));
    if (!motionDrawing(q1, dest)) return NULL;
    const SpritePose* q3 = texturePoseGet(spritePoseTween(mid, to));
    if (!motionDrawing(q3, dest)) return NULL;
    return phase == 0 ? q1 : phase == 1 ? m : q3;
}

/* Queue an immutable copy of endpoints A and B to build the motion field on
 * poseThreads without stalling the game thread or holding pointers to cache slots. */
static int motionQueueJob(PoseSlot* s, int leg, const SpritePose* a, const SpritePose* b, int w, int h) {
    if (s->motionJob[leg] || !posesStart()) return 0;
    size_t szA=(size_t)a->w*a->h*MOTION_SCALE*MOTION_SCALE;
    size_t szB=(size_t)b->w*b->h*MOTION_SCALE*MOTION_SCALE;
    MotionJob* mj=calloc(1,sizeof(*mj));
    if (!mj) return 0;
    mj->aIndices=malloc(szA);
    mj->bIndices=malloc(szB);
    if (!mj->aIndices || !mj->bIndices) { free(mj->aIndices); free(mj->bIndices); free(mj); return 0; }
    memcpy(mj->aIndices,a->indices,szA);
    memcpy(mj->bIndices,b->indices,szB);
    mj->slot=(int)(s-poses); mj->leg=leg; mj->w=w; mj->h=h; mj->serial=s->serial;
    mj->a=*a; mj->a.indices=mj->aIndices;
    mj->b=*b; mj->b.indices=mj->bIndices;
    if (a->palette && a->paletteSize>0 && a->paletteSize<=256) {
        memcpy(mj->aPal,a->palette,(size_t)a->paletteSize*sizeof(uint32_t));
        mj->a.palette=mj->aPal;
    } else { mj->a.palette=NULL; mj->a.paletteSize=0; }
    if (b->palette && b->paletteSize>0 && b->paletteSize<=256) {
        memcpy(mj->bPal,b->palette,(size_t)b->paletteSize*sizeof(uint32_t));
        mj->b.palette=mj->bPal;
    } else { mj->b.palette=NULL; mj->b.paletteSize=0; }
    s->motionJob[leg]=mj;
    SDL_AddAtomicInt(&motionInFlight,1);
    SDL_LockMutex(poseLock);
    *motionTodoTail=mj; motionTodoTail=&mj->next;
    SDL_SignalCondition(poseWake);
    SDL_UnlockMutex(poseLock);
    return 1;
}

/* Each in-between owns the two flows on either side of it. A missing
 * midpoint can own a direct flow. Never retain pointers to other slots. */
static const SpritePose* poseStepCore(uint64_t from, uint64_t to, uint64_t tween, unsigned step, unsigned ticks,
                                      float* startWeight, int async) {
    posePoll();
    PoseSlot* s=poseFind(tween);
    if (!s || (s->state!=1 && s->state!=2) || s->motion<0 ||
        !step || step>=ticks || ticks>POSE_MOTION_TICKS) return NULL;
    PoseSlot *prev=poseFind(from), *dest=poseFind(to);
    if (!prev || !prev->pose.indices || !dest || !dest->pose.indices) return NULL;
    const SpritePose *a=&prev->pose, *b=&dest->pose, *mid=&s->pose;
    if (!s->motion) {
        s->motion=-1;
        if (!motionCel(a) || !motionCel(b)) return NULL;
        if (s->state==2) {
            if (prev->state==1 && dest->state==1 && !poseSamePart(from,to)) return NULL;
            if (!motionRelated(a,b)) return NULL;
        }
        int authored=s->state==1 && !motionRepeated(mid,b);
        if (authored && !motionDrawing(mid,b)) return NULL;
        s->motion=authored?2:1;
    }
    s->used=poseNow();
    int leg=0, section=-1;
    if (s->motion==2 && ticks>=4) {
        /* Loading an optional drawing can evict a previous pose. Hold
         * both endpoints through the lookups and any flow allocation. */
        prev->used=dest->used=s->used;
        uint64_t first=spritePoseTween(from,tween), last=spritePoseTween(tween,to);
        const SpritePose* q1=texturePoseGet(first);
        const SpritePose* q3=q1?texturePoseGet(last):NULL;
        if (motionDrawing(q1,b) && motionDrawing(q3,b)) {
            const SpritePose* path[]={a,q1,mid,q3,b};
            section=4*step/ticks;
            step=4*step%ticks;
            if (!step) { *startWeight=0; return path[section]; }
            a=path[section]; b=path[section+1];
            s=poseFind(section<2?first:last);
            leg=section%2;
        }
    }
    if (section<0 && s->motion==2) {
        unsigned half=(ticks+1)/2;
        if (step==half) { *startWeight=0; return mid; }
        if (step<half) { b=mid; ticks=half; }
        else { leg=1; a=mid; step-=half; ticks-=half; }
    }
    float t=(float)step/ticks;
    *startWeight=(section>0 || leg)?0:1-t;
    PoseFlow* flow=s->flow[leg];
    if (flow) for (PosePhase* f=flow->phases; f; f=f->next)
        if (f->step*ticks==step*f->ticks) return &f->pose;

    int w=(SDL_max(a->w,b->w)+2*MOTION_PAD+MOTION_STEP-1)/MOTION_STEP*MOTION_STEP;
    int h=(SDL_max(a->h,b->h)+2*MOTION_PAD+MOTION_STEP-1)/MOTION_STEP*MOTION_STEP;
    size_t area=(size_t)w*h*MOTION_SCALE*MOTION_SCALE;
    size_t bytes=sizeof(PosePhase)+area+(flow?0:sizeof(PoseFlow));
    if (area>1024*1024 || !motionRoom(bytes)) return NULL;
    if (!flow) {
        if (async && motionQueueJob(s,leg,a,b,w,h)) return NULL;
        if (async && s->motionJob[leg]) return NULL;
        if (s->motionJob[leg]) { SDL_SetAtomicInt(&s->motionJob[leg]->cancel,1); s->motionJob[leg]=NULL; }
    }
    PosePhase* f=malloc(sizeof(*f)+area);
    if (!f) return NULL;
    if (!flow) {
        flow=malloc(sizeof(*flow));
        if (!flow) { free(f); return NULL; }
        flow->phases=NULL;
        motionTrack(flow->grid,a,b,w,h,NULL);
        s->flow[leg]=flow;
    }
    const SpritePose* src = t<0.5f?a:b;
    motionDraw(f->pixels,w,h,flow->grid,a,b,t);
    /* The authored drawings name their feet in B's frame. The caller
     * supplies A's travel separately for each actor and facing. */
    const SpritePose* end=&dest->pose;
    float sx=end->a[1]<end->a[0]?-1:1, sy=end->b[2]<end->b[0]?-1:1;
    float x=(end->a[0]+end->a[1])*0.5f, y=end->b[2];
    if (section>=0) {
        const SpritePose* left=section?a:end;
        x=(1-t)*(left->a[0]+left->a[1])*0.5f+t*(b->a[0]+b->a[1])*0.5f;
        y=(1-t)*left->b[2]+t*b->b[2];
    } else if (s->motion==2) {
        float weight=leg?1-t:t;
        x+=weight*((mid->a[0]+mid->a[1])*0.5f-x);
        y+=weight*(mid->b[2]-y);
    }
    x-=sx*w*0.5f; y+=sy*(MOTION_PAD-h);
    f->pose=(SpritePose){w,h,MOTION_SCALE,{x,x+sx*w,x},{y,y,y+sy*h},f->pixels,newRevision(),src->palette,src->paletteSize};
    f->step=step; f->ticks=ticks;
    f->next=flow->phases; flow->phases=f;
    s->bytes+=bytes; poseBytes+=bytes; motionBytes+=bytes;
    if (poseBytes>posePeak) posePeak=poseBytes;
    return &f->pose;
}
const SpritePose* texturePoseStep(uint64_t from, uint64_t to, uint64_t tween, unsigned step, unsigned ticks,
                                  float* startWeight) {
    return poseStepCore(from,to,tween,step,ticks,startWeight,0);
}
const SpritePose* texturePoseStepAsync(uint64_t from, uint64_t to, uint64_t tween, unsigned step, unsigned ticks,
                                       float* startWeight) {
    return poseStepCore(from,to,tween,step,ticks,startWeight,1);
}
int texturePoseMotionPending(void) {
    posePoll();
    return SDL_GetAtomicInt(&motionInFlight) > 0;
}

/* The library is keyed by the cell a part was packed from (the primitive's
 * whole rectangle). A draw's decode rectangle is the union of the texels
 * its native walk sampled (gp0.c flatSpanTexels), which stops a texel short
 * of the cell on any side as the cell's fractional position varies, so a
 * part was found one vblank and not the next. On a miss the cells up to a
 * texel larger on each side are probed by their texel key, nearest first,
 * without touching the texture cache (the result remembered by key), and
 * the one the library holds is decoded. */
/* XG_TEXTURE_LOG, read once: every sprite part's draw asked the environment. */
static int spriteLogOn(void) {
    static int on=-1;
    if (on<0) on=envLevel("XG_TEXTURE_LOG")!=0;
    return on;
}
static int cellKnown(uint64_t key) {
    unsigned slot=(unsigned)((key^(key>>29))*UINT64_C(0x9E3779B97F4A7C15)>>40)&(CELL_MEMO-1);
    if (!cellMemo[slot].valid || cellMemo[slot].key!=key) {
        char path[sizeof(spriteDir)+40]; SDL_PathInfo info;
        cellMemo[slot].key=key; cellMemo[slot].valid=1;
        cellMemo[slot].found=packFile(path,sizeof(path),key,0,4,&info);
    }
    return cellMemo[slot].found;
}
/* probeMemo (above): the answer per decode rectangle, by its texel key (the
 * same texels give the same neighbours): the cell's offsets, or none. */
static const DecodedTexture* spriteCell(const DecodedTexture* d, int a, int b, int c, int e) {
    TextureRequest r=d->request;
    r.u-=a; r.v-=b; r.w+=a+c; r.h+=b+e; r.stableFrom=r.stableTo=0;
    if (r.u<0 || r.v<0 || r.u+r.w>256 || r.v+r.h>256) return NULL;
    uint64_t key=textureTexelKey(r);
    if (!key || !cellKnown(key)) return NULL;
    const DecodedTexture* cell=textureCacheGet(r);
    return cell && cell->texelKey==key ? cell : NULL;
}
static const DecodedTexture* spriteCellAround(const DecodedTexture* d) {
    uint64_t k=d->texelKey;
    unsigned slot=(unsigned)((k^(k>>31))*UINT64_C(0xBF58476D1CE4E5B9)>>40)&(CELL_MEMO-1);
    if (probeMemo[slot].valid && probeMemo[slot].key==k) {
        if (!probeMemo[slot].found) return NULL;
        const DecodedTexture* cell=spriteCell(d,probeMemo[slot].a,probeMemo[slot].b,probeMemo[slot].c,probeMemo[slot].e);
        if (cell) return cell;
    }
    probeMemo[slot].key=k; probeMemo[slot].valid=1; probeMemo[slot].found=0;
    /* The native walk drops exactly the cell's last column and row (the
     * vertex UVs end a texel short of the cell), so a texel more to the
     * right and below is the cell nearly always, and comes first: a cell
     * one row shorter at the same origin is another pose's head whose
     * first rows are the same texels, and drawing it lost the chin. */
    static const uint8_t order[][4]={{0,0,1,1},{0,0,1,0},{0,0,0,1},{1,0,0,0},{0,1,0,0},{1,0,1,0},{0,1,0,1},{1,1,0,0},{1,0,0,1},{0,1,1,0},
                                     {1,1,1,0},{1,1,0,1},{1,0,1,1},{0,1,1,1},{1,1,1,1}};
    for (unsigned i=0; i<sizeof(order)/sizeof(order[0]); i++) {
        int a=order[i][0], b=order[i][1], c=order[i][2], e=order[i][3];
        const DecodedTexture* cell=spriteCell(d,a,b,c,e);
        if (!cell) continue;
        probeMemo[slot].found=1; probeMemo[slot].a=(uint8_t)a; probeMemo[slot].b=(uint8_t)b; probeMemo[slot].c=(uint8_t)c; probeMemo[slot].e=(uint8_t)e;
        if (spriteLogOn()) fprintf(stderr,"sprite cel: cell for %d,%d %dx%d found %d,%d,%d,%d larger (left,top,right,bottom)\n",d->request.u,d->request.v,d->request.w,d->request.h,a,b,c,e);
        return cell;
    }
    return NULL;
}
/* A sprite part drawn scaled (a battle seen from far, a close-up) samples a part of its cell, or
 * the texel beside it, which no look-up above finds: the cell is the rectangle the quad's corners
 * name, as sprite.c sets them (u from the cell's left to its last column; an x-mirrored part, its
 * u running right to left on screen, a texel early: the PS1's mirrored sampling). The candidates,
 * nearest the game's own first: the cell from the corners (mirrored: a texel right of them; at
 * u 0, where sprite.c drops the last column instead, the corners and that column; then the
 * corners themselves, as the shadows and the battle's sliced sprites draw a mirrored part), then
 * the corners less their last column and row (the clipped upper and lower halves' corners end a
 * texel past the cell). One holding the sampled texels (a texel's slack each side), at least one
 * of them its own, whose index map the library has is the part's cell: a part a texel wide drawn
 * mirrored samples only the clear texel beside its cell, so it shows nothing, as on the PS1. 0
 * when the patch's own look-up finds its cell: that draw stays as it was. XG_SPRITE_CORNERS=0:
 * no look-up from the corners (as before). */
int textureSpriteCelCorners(TextureRequest patch, TextureRequest corners, int mirrored, TextureRequest* cell) {
    if (!textureSpriteCelEnabled() || patch.window || corners.window || patch.w<1 || patch.h<1 || patch.w>256 || patch.h>256 ||
        corners.w<1 || corners.h<1 || corners.w>256 || corners.h>256) return 0;
    const DecodedTexture* d=textureCacheGet(textureRequestSnap(patch));
    if (!d || !d->paletteSize) return 0;
    if (entryLoaded(lookup(d,4)) || spriteCellAround(d)) return 0;
    static int off=-1;
    if (off<0) off=!envFlagOr("XG_SPRITE_CORNERS",1);
    unsigned vblank=hwVSyncCount?hwVSyncCount():0;
    if (off) {
        if (spriteLogOn()) fprintf(stderr,"sprite cel: no cell from the corners %d,%d %dx%d%s for %d,%d %dx%d at vblank %u (look-up off)\n",corners.u,corners.v,
                                   corners.w,corners.h,mirrored?" (mirrored)":"",patch.u,patch.v,patch.w,patch.h,vblank);
        return 0;
    }
    int n=0; TextureRequest c[4];
    if (mirrored) {
        c[n++]=(TextureRequest){corners.tpage,corners.clut,0,corners.u+1,corners.v,corners.w,corners.h,0,0};
        if (corners.u==0) c[n++]=(TextureRequest){corners.tpage,corners.clut,0,0,corners.v,corners.w+1,corners.h,0,0};
        c[n++]=(TextureRequest){corners.tpage,corners.clut,0,corners.u,corners.v,corners.w,corners.h,0,0};
        if (corners.w>1 && corners.h>1) c[n++]=(TextureRequest){corners.tpage,corners.clut,0,corners.u+1,corners.v,corners.w-1,corners.h-1,0,0};
    } else {
        c[n++]=(TextureRequest){corners.tpage,corners.clut,0,corners.u,corners.v,corners.w,corners.h,0,0};
        if (corners.w>1 && corners.h>1) c[n++]=(TextureRequest){corners.tpage,corners.clut,0,corners.u,corners.v,corners.w-1,corners.h-1,0,0};
    }
    for (int i=0;i<n;++i) {
        TextureRequest r=c[i];
        if (r.u<0 || r.v<0 || r.u+r.w>256 || r.v+r.h>256) continue;
        if (patch.u<r.u-1 || patch.v<r.v-1 || patch.u+patch.w>r.u+r.w+1 || patch.v+patch.h>r.v+r.h+1) continue;
        if (patch.u>=r.u+r.w || patch.u+patch.w<=r.u || patch.v>=r.v+r.h || patch.v+patch.h<=r.v) continue;
        /* decoded as the draw (gp0.c prepareTexture) and the motion recording will decode it, snapped
         * to an upload covering it, which must be the cell itself; the decode keeps its texel key
         * while VRAM there is unchanged, so a part the library lacks costs a cache look-up a frame */
        const DecodedTexture* found=textureCacheGet(textureRequestSnap(r));
        if (!found || !found->paletteSize || found->request.u!=r.u || found->request.v!=r.v || found->request.w!=r.w || found->request.h!=r.h ||
            !found->texelKey || !cellKnown(found->texelKey) || !entryLoaded(lookup(found,4))) continue;
        if (spriteLogOn()) fprintf(stderr,"sprite cel: cell for %d,%d %dx%d found from the corners %d,%d %dx%d%s: %d,%d %dx%d at vblank %u\n",patch.u,patch.v,patch.w,patch.h,
                                   corners.u,corners.v,corners.w,corners.h,mirrored?" (mirrored)":"",r.u,r.v,r.w,r.h,vblank);
        if (replacementsHidden) return 0;   /* the A/B comparison: looked up as ever, the native texels drawn as they are */
        *cell=r;
        return 1;
    }
    if (spriteLogOn()) fprintf(stderr,"sprite cel: no cell from the corners %d,%d %dx%d%s for %d,%d %dx%d at vblank %u\n",corners.u,corners.v,corners.w,corners.h,
                               mirrored?" (mirrored)":"",patch.u,patch.v,patch.w,patch.h,vblank);
    return 0;
}
int textureSpriteCelSample(const DecodedTexture* d, TextureRequest patch, int filter, TextureSample* out) {
    if (!d || !d->paletteSize || !textureSpriteCelEnabled() || patch.w<1 || patch.h<1 || patch.u<d->request.u || patch.v<d->request.v ||
        patch.u+patch.w>d->request.u+d->request.w || patch.v+patch.h>d->request.v+d->request.h) return 0;
    Entry* e=lookup(d,4);
    if (!entryLoaded(e)) {
        const DecodedTexture* cell=spriteCellAround(d);
        if (cell) { d=cell; e=lookup(d,4); }
    }
    if (spriteLogOn()) fprintf(stderr,"sprite cel: %s tpage %04x clut %04x uv %d,%d %dx%d in %d,%d %dx%d key %016llx\n",entryLoaded(e)?"hit":"MISS",d->request.tpage,d->request.clut,patch.u,patch.v,patch.w,patch.h,d->request.u,d->request.v,d->request.w,d->request.h,(unsigned long long)d->texelKey);
    if (!entryLoaded(e) || replacementsHidden) return 0;
    return sampleEntry(d,e,patch,filter,out);
}
static int sampleEntry(const DecodedTexture* d, Entry* e, TextureRequest patch, int filter, TextureSample* out) {
    int idx=isIndexMap(e->indexed);
    int celPalSize = 0;
    const uint32_t* rawCelPal = (idx && e->indexed == 4) ? spriteCelPalette(e->texel, &celPalSize) : NULL;
    static uint32_t celPalScratch[256];
    TextureClutPolicy pol = rawCelPal ? textureClutPolicy(d) : (TextureClutPolicy){0};
    const uint32_t* celPal = rawCelPal ? textureApplyClutPolicy(rawCelPal, celPalSize, pol, celPalScratch) : NULL;
    uint64_t celPolicyKey = rawCelPal ? (UINT64_C(0xC001CA0100000000) ^ e->texel ^
        ((uint64_t)pol.flashRgba << 3) ^ ((uint64_t)pol.uniformStp << 1) ^ (uint64_t)pol.allClear) : 0;
    if (gpuKeeps && !(filter==TEXTURE_FILTER_EDGE && e->scale==1)) {
        /* the whole image, kept on the GPU once uploaded; an index map is
         * coloured there with the live CLUT (or its owned palette override) */
        ++stats.draws;
        if (idx)
            *out=(TextureSample){NULL,e->loaded,d->request.u,d->request.v,e->w,e->h,e->scale,e->indices,1,0,celPal,celPal?celPalSize:0};
        else
            *out=(TextureSample){e->rgba,e->loaded,d->request.u,d->request.v,e->w,e->h,e->scale,NULL,1,0,NULL,0};
        return 1;
    }
    size_t full=(size_t)e->w*e->h*e->scale*e->scale;
    if (full>CROP_FROM && (size_t)patch.w*patch.h*2<=(size_t)e->w*e->h &&
        !(filter==TEXTURE_FILTER_EDGE && e->scale==1)) {
        uint64_t palette=idx?(celPal?celPolicyKey:d->paletteKey):0;
        Crop* c=NULL; Crop* victim=&crops[0];
        for (int i=0;i<CROP_SLOTS;++i) {
            Crop* k=&crops[i];
            if (k->rgba && k->loaded==e->loaded && k->palette==palette &&
                k->u==patch.u && k->v==patch.v && k->w==patch.w && k->h==patch.h) { c=k; break; }
            if (!k->rgba ? victim->rgba!=NULL : (victim->rgba && k->touched<victim->touched)) victim=k;
        }
        if (!c) {
            int s=e->scale, cw=patch.w*s, ch=patch.h*s;
            size_t bytes=(size_t)cw*ch*4;
            c=victim;
            if (c->rgba) { cropBytes-=c->bytes; free(c->rgba); c->rgba=NULL; }
            while (cropBytes+bytes>cropLimit) {
                Crop* old=NULL;
                for (int i=0;i<CROP_SLOTS;++i) if (crops[i].rgba && (!old || crops[i].touched<old->touched)) old=&crops[i];
                if (!old) break;
                cropBytes-=old->bytes; free(old->rgba); old->rgba=NULL;
            }
            c->rgba=malloc(bytes);
            if (!c->rgba) return 0;
            int x0=(patch.u-d->request.u)*s, y0=(patch.v-d->request.v)*s, stride=e->w*s;
            for (int y=0;y<ch;++y) {
                size_t at=(size_t)(y0+y)*stride+x0;
                uint8_t* dst=c->rgba+(size_t)y*cw*4;
                if (!idx) { memcpy(dst,e->rgba+at*4,(size_t)cw*4); continue; }
                for (int x=0;x<cw;++x,dst+=4) {
                    if (celPal) {
                        uint8_t ci=e->indices[at+x];
                        uint32_t w=ci<celPalSize?celPal[ci]:0;
                        dst[0]=(uint8_t)w; dst[1]=(uint8_t)(w>>8); dst[2]=(uint8_t)(w>>16); dst[3]=(uint8_t)(w>>24);
                    } else {
                        uint16_t word=d->palette[e->indices[at+x]];
                        for (int k=0;k<3;++k) { int v=(word>>(k*5))&31; dst[k]=(uint8_t)((v<<3)|(v>>2)); }
                        dst[3]=word==0?0:word&0x8000?128:255;
                    }
                }
            }
            c->loaded=e->loaded; c->palette=palette; c->u=patch.u; c->v=patch.v; c->w=patch.w; c->h=patch.h;
            c->bytes=bytes; cropBytes+=bytes; c->revision=newRevision();
        }
        c->touched=++cropClock;
        ++stats.draws;
        *out=(TextureSample){c->rgba,c->revision,c->u,c->v,c->w,c->h,e->scale,NULL,0,0,NULL,0};
        return 1;
    }
    if (idx && !entryRgba(e)) return 0;
    uint64_t livePalKey = celPal ? celPolicyKey : d->paletteKey;
    if (idx && (e->livePalette!=livePalKey || e->revision==0 || !e->livePalette)) {
        size_t count=(size_t)e->w*e->h*e->scale*e->scale;
        for (size_t i=0;i<count;++i) {
            uint8_t* p=e->rgba+i*4;
            if (celPal) {
                uint8_t ci=e->indices[i];
                uint32_t w=ci<celPalSize?celPal[ci]:0;
                p[0]=(uint8_t)w; p[1]=(uint8_t)(w>>8); p[2]=(uint8_t)(w>>16); p[3]=(uint8_t)(w>>24);
            } else {
                uint16_t word=d->palette[e->indices[i]];
                for (int k=0;k<3;++k) { int c=(word>>(k*5))&31; p[k]=(uint8_t)((c<<3)|(c>>2)); }
                p[3]=word==0?0:word&0x8000?128:255;
            }
        }
        e->livePalette=livePalKey; e->revision=newRevision(); ++stats.recolours;
    }
    if (filter==TEXTURE_FILTER_EDGE && e->scale==1) {
        DecodedTexture replacement=*d; replacement.rgba=e->rgba; replacement.revision=e->revision;
        int ok=textureSampleGet(&replacement,patch,filter,out);
        if (ok) ++stats.draws;
        return ok;
    }
    ++stats.draws;
    *out=(TextureSample){e->rgba,e->revision,d->request.u,d->request.v,e->w,e->h,e->scale,NULL,0,0,NULL,0};
    return 1;
}
