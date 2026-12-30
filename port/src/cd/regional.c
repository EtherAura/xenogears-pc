/* Regional audio from the player's own images, independent of extras and of
 * the original patchers. No patched executables or retail assets are embedded. */
#include "regional.h"
#include "cd_internal.h"
#include "verify.h"
#include "setup.h"
#include "system/settings.h"
#include "system/uihooks.h" /* the settings menu: the interface's language, for the captions' default */
#include "../system/savestate.h"
#include "pc_host.h"
/* system/backlog.c (weak: programs that link this file without it). */
extern void backlogCaption(const char* utf8) __attribute__((weak));
extern int netplayActive(void) __attribute__((weak));
/* movievideo.c (weak: the regional test links without it). */
extern void movieVideoBegin(int disc, int clip, int lba, int sectors, int clips) __attribute__((weak));
extern void movieVideoEnd(void) __attribute__((weak));
/* pwsubs.c (weak, as above): a movie with Perfect Works' own subtitles, which the captions leave alone. */
extern int pwSubsMovie(void) __attribute__((weak));
#include "common.h"
#include "main/filesystem.h"
#include <SDL3/SDL.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_FILE (8*1024*1024)
/* Every battle-voice file pcRegionalFile can cache: dir 0x2d's files 0x12-0x5c (75) and dir 0x2c's file 7, 76 a
 * disc, keyed by disc: 152 for both, so 160 never fills. */
#define CACHE_FILES 160

typedef struct {
    CdDisc* image;
    uint8_t table[32768];
    uint16_t dirs[61];
    char path[4096], status[1200];
    int attempted, searched, found; /* found: 0 not checked, 1 verified, -1 not this disc */
} Source;
static Source sources[2];
static int initialized, settled, battle;
static struct { int index, disc, size; uint8_t* bytes; } cache[CACHE_FILES];
static int cacheCount;
typedef struct {
    int active, disc, clip, frame, baseLba, sourceClip;
    int sourceLba, sourceSectors, audio, japanese;
    int ownPictures; /* clipOwnPictures: 1 the disc's movie has pictures of its own (subtitles in the picture) */
} RegionalMovie;
static RegionalMovie movie;

static unsigned le16(const uint8_t* p) { return p[0] | (unsigned)p[1]<<8; }
static uint32_t le32(const uint8_t* p) { return p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24; }
static void put32(uint8_t* p, unsigned v) { for (int i=0;i<4;i++) p[i]=(uint8_t)(v>>(8*i)); }
static int entryLba(const uint8_t* t, int i) { const uint8_t* p=t+7*i; return p[0] | p[1]<<8 | p[2]<<16; }
static int entrySize(const uint8_t* t, int i) { return (int32_t)le32(t+7*i+3); }
static int rawUser(CdDisc* image, int lba, uint8_t* out, int size) {
    uint8_t raw[2352];
    for (int done=0;done<size;done+=2048) {
        if (!(image ? discRead(image,lba++,raw) : cdReadRawSector(lba++,raw)) || raw[15]!=2 || (raw[18]&0x20)) return 0;
        memcpy(out+done,raw+24,(size_t)(size-done<2048 ? size-done : 2048));
    }
    return 1;
}
/* drive.c (weak: the regional test links without it): the running disc's tables as its check reads them. */
extern int driveImageIndex(uint8_t table[CD_FILE_TABLE_BYTES], uint8_t dirs[CD_DIRECTORY_BYTES]) __attribute__((weak));
static int tables(CdDisc* image, uint8_t* table, uint16_t* dirs) {
    uint8_t raw[2048];
    /* The drive's: where the game finds its files (Megera's Russian keeps its table in its executable only) */
    if (image==NULL && driveImageIndex && driveImageIndex(table,raw)) {
        for (int i=0;i<61;i++) dirs[i]=(uint16_t)le16(raw+2*i);
        return 1;
    }
    if (!rawUser(image,24,table,32768) || !rawUser(image,40,raw,122)) return 0;
    for (int i=0;i<61;i++) dirs[i]=(uint16_t)le16(raw+2*i);
    return 1;
}
static uint8_t* fileBytes(CdDisc* image, const uint8_t* table, int index, int* size) {
    if (index<0 || index>=32768/7) return NULL;
    int n=entrySize(table,index), lba=entryLba(table,index);
    if (n<=0 || n>MAX_FILE || lba==0xffffff) return NULL;
    uint8_t* data=calloc(1,(size_t)((n+3)&~3));
    if (!data || !rawUser(image,lba,data,n)) { free(data); return NULL; }
    *size=n; return data;
}
static const char* sourceKey(int disc) { return disc==1 ? "japanese_disc1" : "japanese_disc2"; }
static void describe(void) {
    settingsDescribe("japanese_battle_voices","japanese_battle_voices: Japanese battle voices from your JP discs; applies after restart");
    settingsDescribe("japanese_cutscene_audio","japanese_cutscene_audio: Japanese XA audio with the current version's movie video");
    settingsDescribe("cutscene_subtitles","cutscene_subtitles: 0 off, 1 US dialogue, 2 Japanese translation, 5 active text pack");
    settingsDescribe("cutscene_sound_captions","cutscene_sound_captions: with subtitles, 0 no sounds, 1 voices ([screams]), 2 all sounds ([explosion] too)");
    settingsDescribe("cutscene_lyrics","cutscene_lyrics: with subtitles, 1 shows the songs' lyrics");
    settingsDescribe("cutscene_caption_language","cutscene_caption_language: the Japanese translation track's language: auto (the interface's), en, or a translated track's code (de, es, fr, it, ja, pt, pt-BR, ru, zh-Hans, zh-Hant)");
    settingsDescribe("cutscene_invented_language","cutscene_invented_language: lines in the game's invented language, 0 as the English script spells them, 1 as spoken (Japanese track)");
    settingsDescribe("japanese_disc1","japanese_disc1: your Japanese Disc 1 .cue or raw .bin (read-only); empty: the one beside the game's discs");
    settingsDescribe("japanese_disc2","japanese_disc2: your Japanese Disc 2 .cue or raw .bin (read-only); empty: the one beside the game's discs");
}
void regionalInit(void) {
    if (initialized) return;
    initialized=1; describe();
    for (int i=0;i<2;i++) {
        const char* p=settingsGet(sourceKey(i+1));
        if (p && *p) snprintf(sources[i].path,sizeof sources[i].path,"%s",p);
    }
}
/* Until the disc's image is tried, japanese_disc<n> as it is now: the setup
 * screen saves it after regionalInit. It wins over a disc found beside the
 * game's; one tried keeps its path until the next launch.
 * With no japanese_disc<n>, the Japanese disc beside the game's (its folder,
 * the one above and the folders in that), never a path of the build tree:
 * an executable built in another checkout would look in that one. Searched
 * once the drive has an image, and only once. */
static const char* sourcePath(int disc) {
    regionalInit();
    Source* s=&sources[disc-1];
    const char* set=s->attempted ? NULL : settingsGet(sourceKey(disc));
    /* Compared as far as path holds it: a longer setting is not a new one on every call. */
    if (set && *set && strncmp(s->path,set,sizeof s->path-1)) {
        snprintf(s->path,sizeof s->path,"%s",set);
        s->found=0; s->status[0]='\0';
    }
    const char* image=cdSwapPath(0);
    if (!s->path[0] && !s->searched && image && *image) {
        s->searched=1;
        if (cdFindImageBeside(image,"JP",disc,s->path,sizeof s->path))
            fprintf(stderr,"regional: Japanese Disc %d beside the game's: %s\n",disc,s->path);
        else fprintf(stderr,"regional: no Japanese Disc %d beside %s\n",disc,image);
    }
    return s->path;
}
static Source* source(int disc) {
    regionalInit();
    if (disc<1 || disc>2) return NULL;
    Source* s=&sources[disc-1];
    if (!s->attempted) {
        if (!sourcePath(disc)[0]) {
            snprintf(s->status,sizeof s->status,"Choose Japanese Disc %d; none beside the game's discs.",disc);
            return NULL; /* not attempted: searched once the drive has an image */
        }
        s->attempted=1;
        CdImageInfo info;
        if (!cdVerifyImage(s->path,&info,s->status,sizeof s->status)) return NULL;
        if (strcmp(info.region,"JP") || info.disc!=disc) {
            snprintf(s->status,sizeof s->status,"Choose Japanese Disc %d; selected %s Disc %d.",disc,info.region,info.disc);
            return NULL;
        }
        s->image=discOpen(s->path);
        if (!s->image || !tables(s->image,s->table,s->dirs)) {
            discClose(s->image); s->image=NULL;
            snprintf(s->status,sizeof s->status,"Cannot read Japanese Disc %d. Choose a complete image.",disc);
        } else { discWarm(s->image); snprintf(s->status,sizeof s->status,"Japanese Disc %d ready",disc); }
    }
    return s->image ? s : NULL;
}
/* The battle voices as set, until the game reads its first file (the setup screen and the pre-game menu come
 * before that); from then on as they were at that moment. */
static int settleBattle(void) {
    if (!settled) { settled=1; battle=settingsBool("japanese_battle_voices",0); }
    return battle;
}
int regionalBattleEnabled(void) { regionalInit(); return settled ? battle : settingsBool("japanese_battle_voices",0); }
int regionalMovieEnabled(void) { return settingsBool("japanese_cutscene_audio",0); }
void regionalSetBattle(int on) { describe(); settingsSetInt("japanese_battle_voices",!!on); settingsSave(); }
void regionalSetMovie(int on) { describe(); settingsSetInt("japanese_cutscene_audio",!!on); settingsSave(); }
const char* regionalSourcePath(int disc) { return disc>=1 && disc<=2 ? sourcePath(disc) : ""; }
static int verifySource(const char* path, int disc) {
    CdImageInfo info;
    char why[64];
    return cdVerifyImage(path,&info,why,sizeof why) && !strcmp(info.region,"JP") && info.disc==disc;
}
int regionalSourceFound(int disc) {
    if (disc<1 || disc>2) return 0;
    Source* s=&sources[disc-1];
    if (s->attempted) return s->image!=NULL;
    if (!sourcePath(disc)[0]) return 0;
    if (!s->found) s->found=verifySource(s->path,disc) ? 1 : -1;
    return s->found>0;
}
int regionalSourceFoundBeside(int disc, const char* startingImage) {
    if (disc<1 || disc>2) return 0;
    const char* configured=settingsGet(sourceKey(disc));
    if (configured && *configured) return verifySource(configured,disc);
    if (!startingImage || !*startingImage) startingImage=cdSwapPath(0);
    char path[4096];
    return cdFindImageBeside(startingImage,"JP",disc,path,sizeof path);
}
const char* regionalSourceStatus(int disc) {
    Source* s=source(disc);
    return s ? s->status : disc>=1 && disc<=2 ? sources[disc-1].status : "Invalid disc number";
}
int regionalSetSource(int disc, const char* path, char* why, size_t size) {
    CdImageInfo info;
    char absolute[4096];
    if (disc<1 || disc>2 || !cdSetupPath(path,absolute,sizeof absolute) || !cdVerifyImage(absolute,&info,why,size)) return 0;
    if (strcmp(info.region,"JP") || info.disc!=disc) {
        snprintf(why,size,"Choose Japanese Disc %d; selected %s Disc %d.",disc,info.region,info.disc); return 0;
    }
    settingsSet(sourceKey(disc),absolute); settingsSave();
    regionalInit();
    Source* s=&sources[disc-1];
    if (s->image) { /* its files are cached and merged: they keep that image until the next launch */
        snprintf(why,size,"Japanese Disc %d saved. Restart the game to use it.",disc); return 1;
    }
    snprintf(s->path,sizeof s->path,"%s",absolute);
    s->attempted=s->found=0; s->searched=1; s->status[0]='\0';
    snprintf(why,size,"Japanese Disc %d saved.",disc); return 1;
}

static int bundleOffsets(const uint8_t* p, int size, unsigned offsets[6]) {
    if (size<28 || le32(p)!=5) return 0;
    for (int i=0;i<6;i++) {
        offsets[i]=le32(p+4+i*4);
        if (offsets[i]>(unsigned)size || (i && offsets[i]<offsets[i-1])) return 0;
    }
    return offsets[0]>=28 && offsets[4]-offsets[3]>=4 && offsets[5]-offsets[4]>=4 &&
           !memcmp(p+offsets[3],"seds",4) && !memcmp(p+offsets[4],"wds ",4);
}
int pcRegionalFile(int index, const unsigned char* table, const unsigned short* dirs, void* copy) {
#if VERSION_JP
    return 0; /* already using native Japanese assets */
#endif
    /* Battle banks must follow the same synchronous read path on both peers,
     * even when only one has an Undub source. Otherwise the loading tasks can
     * become ready on different simulation frames. */
    int synchronous = netplayActive && netplayActive();
    regionalInit();
    int undub = settleBattle();
    if (cdDiscIsJapanese() || (!undub && !synchronous) || !table || !dirs || index<0 || index>=32768/7) return 0;
    int disc=dirs[60], dir=0, file=0;
    if (disc<1 || disc>2) return 0;
    if (dirs[0x2d]!=0xffff && index>=(int)dirs[0x2d]-1 && index<(int)dirs[0x2d]+0x5c-1) {
        dir=0x2d; file=index-(dirs[dir]-1)+1;
        if (file<0x12) return 0;
    } else if (dirs[0x2c]!=0xffff && index==(int)dirs[0x2c]-1+6) { dir=0x2c; file=7; }
    else return 0;
    for (int i=0;i<cacheCount;i++) if (cache[i].index==index && cache[i].disc==disc) {
        if (copy) memcpy(copy,cache[i].bytes,(size_t)cache[i].size);
        return cache[i].size;
    }
    Source* s=undub ? source(disc) : NULL;
    if ((!s && !synchronous) || cacheCount==CACHE_FILES) return 0;
    int ownSize=0, jpSize=0;
    uint8_t* own=fileBytes(NULL,table,index,&ownSize);
    uint8_t* jp=s ? fileBytes(s->image,s->table,(int)s->dirs[dir]-1+file-1,&jpSize) : NULL;
    uint8_t* merged=NULL; int length=0;
    if (!own || !jp) goto done;
    if (file<0x1f && dir==0x2d) {
        unsigned a[6], b[6];
        if (!bundleOffsets(own,ownSize,a) || !bundleOffsets(jp,jpSize,b)) goto done;
        length=(int)a[3]+(int)(b[5]-b[3]);
        merged=calloc(1,(size_t)((length>ownSize?length:ownSize)+3)&~(size_t)3);
        if (!merged) goto done;
        memcpy(merged,own,a[3]); memcpy(merged+a[3],jp+b[3],b[5]-b[3]);
        put32(merged+4+4*4,a[3]+b[4]-b[3]); put32(merged+4+5*4,(unsigned)length);
    } else {
        if (jpSize<4 || ownSize<4 || (memcmp(jp,"wds ",4) && memcmp(jp,"seds",4)) || memcmp(own,jp,4)) goto done;
        length=jpSize;
        merged=calloc(1,(size_t)((length>ownSize?length:ownSize)+3)&~(size_t)3);
        if (!merged) goto done;
        memcpy(merged,jp,(size_t)length);
    }
 done:
    if (merged) {
        fprintf(stderr,"regional: Japanese battle audio %02X/%02X, disc %d (%d bytes)\n",dir,file,disc,
                ((length>ownSize?length:ownSize)+3)&~3);
    } else if (synchronous && own) {
        merged=own;
        own=NULL;
        length=ownSize;
    }
    if (merged) {
        length=((length>ownSize?length:ownSize)+3)&~3;
        cache[cacheCount].index=index; cache[cacheCount].disc=disc;
        cache[cacheCount].bytes=merged; cache[cacheCount++].size=length;
        if (copy) memcpy(copy,merged,(size_t)length);
    }
    free(own); free(jp); return merged ? length : 0;
}
int pcRegionalBatch(void* commands, int first, const unsigned char* table, const unsigned short* dirs) {
    LoadingBatchCommand* cmds=commands;
    int count=0, changed=0;
    while (count<1024 && cmds[count].m0_fileIndex) {
        changed |= pcRegionalFile(first+cmds[count].m0_fileIndex-1,table,dirs,NULL)>0;
        count++;
    }
    if (!changed || count==1024) return 0;
    uint8_t** data=calloc((size_t)count,sizeof(*data));
    int* sizes=calloc((size_t)count,sizeof(*sizes));
    int ok=data && sizes;
    for (int i=0;ok && i<count;i++) {
        if (!cmds[i].m4_loadPtr) continue;
        int index=first+cmds[i].m0_fileIndex-1;
        sizes[i]=pcRegionalFile(index,table,dirs,NULL);
        if (sizes[i]) {
            data[i]=malloc((size_t)sizes[i]);
            ok=data[i] && pcRegionalFile(index,table,dirs,data[i])==sizes[i];
        } else data[i]=fileBytes(NULL,table,index,&sizes[i]);
        ok=ok && data[i]!=NULL;
    }
    if (ok) for (int i=0;i<count;i++) if (data[i]) memcpy(cmds[i].m4_loadPtr,data[i],(size_t)((sizes[i]+3)&~3));
    if (data) { for (int i=0;i<count;i++) free(data[i]); free(data); }
    free(sizes); return ok ? 1 : -1;
}

/* Video-frame correspondence measured on the player's original US/JP
 * discs (docs/REGIONAL_OPTIONS.md). US Disc 2 splits JP movie 6 into clips.
 * Movie 0 is the full ending and credits in both releases. US movie 6 is
 * a music-only compilation of story shots; JP movie 6 is a much longer
 * reel carrying the ending score. These are different edits, not shorter
 * and longer credits. Preserve the US compilation soundtrack instead of
 * cutting the JP ending song to fit it (xg-htn.35.24.2). The actual credits
 * use movie 0's full JP XA from the beginning, with no music reshaping. */
static int movieSourceFrame(int disc, int clip, int frame) {
    if (disc!=2) return frame;
    if (clip==8) return frame+3600;
    if (clip==9) return frame+2000;
    if (clip==10) return frame+2300;
    if (clip==11) return frame+2900;
    return frame;
}
/* The release's movies as the port knows them (no bytes of theirs): per release (0 US, 1 Japanese), disc and clip,
 * its sectors and the CRC-32 of its picture sectors' user data (STR frame header 60 01 01 80) at every 32nd sector,
 * measured on the four retail discs. */
static const struct { unsigned char japanese, disc, clip; int sectors; uint32_t crc; } releaseClips[] = {
    {0, 1, 0, 784, 0xae6f30bd},
    {0, 1, 1, 3880, 0xa0f31352},
    {0, 1, 2, 3720, 0xb4bb2b7f},
    {0, 1, 3, 2630, 0x0ee844ec},
    {0, 1, 4, 5688, 0x8c7f2a9f},
    {0, 1, 5, 6168, 0x2b121c7c},
    {0, 1, 6, 3030, 0x27f0de98},
    {0, 1, 7, 10696, 0xcb3e1fea},
    {0, 1, 8, 8944, 0xaaa3087c},
    {0, 1, 9, 5312, 0xf544edd9},
    {0, 1, 10, 1272, 0x54161785},
    {0, 1, 11, 984, 0x16b86cd4},
    {0, 1, 12, 984, 0x07d25f1a},
    {0, 1, 13, 44784, 0x62e7edf2},
    {0, 1, 14, 5780, 0x714ffea2},
    {0, 1, 15, 1408, 0x16559055},
    {0, 1, 16, 2456, 0xc4e09018},
    {0, 2, 0, 67392, 0x448a4dc3},
    {0, 2, 1, 5072, 0x2b8622a1},
    {0, 2, 2, 1592, 0x2def476f},
    {0, 2, 3, 5472, 0xa33abcd0},
    {0, 2, 4, 38128, 0x5e90e20e},
    {0, 2, 5, 2616, 0x26fb6142},
    {0, 2, 6, 26544, 0xa5777e29},
    {0, 2, 7, 2456, 0xc4e09018},
    {0, 2, 8, 9064, 0x673c91f5},
    {0, 2, 9, 2368, 0xd39c6a3a},
    {0, 2, 10, 5552, 0xae987125},
    {0, 2, 11, 6576, 0x1574b590},
    {1, 1, 0, 784, 0xae6f30bd},
    {1, 1, 1, 3848, 0xa0f31352},
    {1, 1, 2, 3744, 0xb4bb2b7f},
    {1, 1, 3, 2630, 0x0ee844ec},
    {1, 1, 4, 5688, 0x8c7f2a9f},
    {1, 1, 5, 6100, 0x2b121c7c},
    {1, 1, 6, 3072, 0x27f0de98},
    {1, 1, 7, 10672, 0xcb3e1fea},
    {1, 1, 8, 8920, 0xaaa3087c},
    {1, 1, 9, 5280, 0xf544edd9},
    {1, 1, 10, 1272, 0x54161785},
    {1, 1, 11, 984, 0x16b86cd4},
    {1, 1, 12, 984, 0x07d25f1a},
    {1, 1, 13, 44736, 0x690a3ffa},
    {1, 1, 14, 5780, 0x714ffea2},
    {1, 1, 15, 1408, 0x16559055},
    {1, 1, 16, 2456, 0xc4e09018},
    {1, 2, 0, 67368, 0xd8f2b59d},
    {1, 2, 1, 5072, 0x2b8622a1},
    {1, 2, 2, 1592, 0x2def476f},
    {1, 2, 3, 5472, 0xa33abcd0},
    {1, 2, 4, 38424, 0x5e90e20e},
    {1, 2, 5, 2616, 0x26fb6142},
    {1, 2, 6, 67368, 0xa29e404d},
    {1, 2, 7, 2456, 0xc4e09018},
};
/* Whether the running disc's clip has pictures of its own: 1 (a translation subtitled it in the picture: German,
 * Spanish and Italian with their movie patches, Atelier's French opening), 0 the release's, -1 not known. A
 * translation's subtitles change the frames they show on, so they change some of the sampled sectors (a subtitle
 * stays a second or more, 150 sectors and up). Remembered until the drive's disc changes. */
extern int cdDiscSectorCount(void) __attribute__((weak)); /* drive.c (weak: the regional test links without it) */
static int clipOwnPictures(int japanese, int disc, int clip, int lba, int sectors) {
    static signed char known[2][2][32];
    static int knownFor;
    int discSectors=cdDiscSectorCount ? cdDiscSectorCount() : 0;
    if (knownFor!=discSectors) { memset(known,0,sizeof known); knownFor=discSectors; }
    if (disc<1 || disc>2 || clip<0 || clip>=32) return -1;
    signed char* k=&known[japanese!=0][disc-1][clip];
    if (*k) return *k>0 ? 1 : *k==-1 ? 0 : -1;
    int found=-1;
    for (int i=0;found<0 && i<(int)SDL_arraysize(releaseClips);i++)
        if (releaseClips[i].japanese==(japanese!=0) && releaseClips[i].disc==disc && releaseClips[i].clip==clip) found=i;
    if (found<0) { *k=-2; return -1; }
    int own=sectors!=releaseClips[found].sectors;
    uint32_t crc=0;
    uint8_t raw[2352];
    for (int s=0;!own && s<sectors;s+=32) {
        if (!cdReadRawSector(lba+s,raw)) { *k=-2; return -1; }
        if (raw[24]==0x60 && raw[25]==0x01 && raw[26]==0x01 && raw[27]==0x80) crc=SDL_crc32(crc,raw+24,2048);
    }
    if (!own) own=crc!=releaseClips[found].crc;
    *k=own ? 1 : -1;
    if (own) fprintf(stderr,"regional: disc %d cutscene %d has pictures of its own (subtitles in the picture?): "
                     "no captions over it\n",disc,clip);
    return own;
}
/* A movie directory's clips (its header's size is minus their count), at most `most`; 0 when the header or a clip
 * is outside the file table, or the size is no such count (INT32_MIN never negated). */
static int movieClips(const uint8_t* table, int first, int most) {
    if (first<0 || first>=32768/7) return 0;
    int size=entrySize(table,first);
    if (size>=0 || size<-most) return 0;
    return first+1-size<=32768/7 ? -size : 0;
}
void regionalMovieBegin(int lba) {
    regionalMovieEnd();
    uint8_t table[32768]; uint16_t dirs[61];
    if (!tables(NULL,table,dirs)) return;
    int first=(int)dirs[0x19]-1;
    int count=movieClips(table,first,32);
    if (count<1) return;
    for (int clip=0;clip<count;clip++) {
        int index=first+1+clip, begin=entryLba(table,index), sectors=entrySize(table,index)/2336;
        if (lba<begin || lba>=begin+sectors) continue;
        movie.active=1; movie.japanese=cdDiscIsJapanese(); movie.disc=dirs[60]; movie.clip=clip; movie.baseLba=begin;
        movie.ownPictures=clipOwnPictures(movie.japanese,movie.disc,clip,begin,sectors);
        movie.sourceClip=movie.disc==2 && clip>=8 ? 6 : clip;
#if !VERSION_JP
        if (!cdDiscIsJapanese() && regionalMovieEnabled() && !(movie.disc==2 && clip==6)) {
            Source* s=source(movie.disc);
            if (s) {
                int group=(int)s->dirs[0x19]-1;
                if (movie.sourceClip < movieClips(s->table,group,32768/7)) {
                    int src=group+1+movie.sourceClip;
                    movie.sourceLba=entryLba(s->table,src);
                    movie.sourceSectors=entrySize(s->table,src)/2336;
                    movie.audio=1;
                }
            }
        }
#endif
        fprintf(stderr,"regional: disc %d cutscene %d (%s audio%s)\n",movie.disc,clip,movie.audio?"Japanese":"original",
                movie.ownPictures==1 ? ", the disc's own pictures" : "");
        if (movieVideoBegin) movieVideoBegin(movie.disc,clip,begin,sectors,count);
        break;
    }
}
/* The JP XA sector of the same 8-sector group at `sourceOffset` in the source
 * clip, if it is audio coded as `raw` is; NULL past the source's end. */
static const uint8_t* sourceSector(int sourceOffset, const uint8_t* raw, uint8_t jp[2352]) {
    Source* s=source(movie.disc);
    sourceOffset=sourceOffset/8*8+7;
    if (s && sourceOffset>=0 && sourceOffset<movie.sourceSectors && discRead(s->image,movie.sourceLba+sourceOffset,jp) &&
        jp[15]==2 && (jp[18]&0x44)==0x44 && jp[19]==raw[19]) return jp;
    return NULL;
}
void regionalMovieSector(int lba, unsigned char raw[2352]) {
    if (!movie.active || !movie.audio || raw[15]!=2 || (raw[18]&0x44)!=0x44) return;
    int offset=lba-movie.baseLba;
    if (offset<0) return;
    int frame=offset/10+1, sourceFrame=movieSourceFrame(movie.disc,movie.clip,frame);
    uint8_t jp[2352];
    if (sourceSector(offset+(sourceFrame-frame)*10,raw,jp)) {
        /* Keep the base image's identity/channel/filter and video untouched. */
        memcpy(raw+24,jp+24,2304);
    } else {
        /* The shorter regional stream's trailing padding is silence. Never
         * introduce an English voice halfway through a Japanese cutscene. */
        memset(raw+24,0,2304);
    }
}
/* The scenes of US Disc 2's movies 8-11 as the JP game plays them
 * (xg-htn.35.24.3, work/agents/BD/AUDIO/NOTES.md). The US scripts play the
 * US streams 8-11 with OP_SET_2D_BACKGROUND, XA on (English voices and
 * effects, no music); JP's scripts play the same pictures, parts of its movie
 * 6, with OPX_A0, which turns the XA audio off, and a sound sequence of
 * effects (1C/115+n, the same banks and event lists on both discs). Measured
 * in the scene of movie 10 (field 20, entrance 2, story 305): JP's audio there
 * (Beetle PSX, the JP disc) is not its movie 6 XA (correlation 0.06 at most)
 * but sequence 2's effects. So with Japanese cutscene audio these four
 * movies play without XA, with the JP scene's sequence: (field, stream) ->
 * sequence, 0xFF for none (field 300: JP plays that part silent). Movie 8 in
 * field 24 is disc 1's stream 8 (story 31) and stays as it is. */
static int fieldMovieRoute(int field, int stream, int music) {
#if VERSION_JP
    (void)field; (void)stream; (void)music;
    return -1; /* the JP scripts already play them so */
#else
    static const struct { short field, stream, sequence, music; } scenes[] = {
        {622, 8, 0, 31}, {300, 9, 0xFF, -1}, {20, 10, 2, -1},
        {664, 11, 3, 34}, {665, 11, 3, 34},
    };
    uint8_t table[32768]; uint16_t dirs[61];
    if (cdDiscIsJapanese() || !regionalMovieEnabled()) return -1;
    for (size_t i=0;i<sizeof scenes/sizeof scenes[0];i++) {
        if (scenes[i].field!=field || scenes[i].stream!=stream) continue;
        /* US Disc 2 in the drive, and Japanese audio in effect (its disc set). */
        if (!tables(NULL,table,dirs) || dirs[60]!=2 || !source(2)) return -1;
        return music ? scenes[i].music : scenes[i].sequence;
    }
    return -1;
#endif
}
int pcRegionalFieldMovieSound(int field, int stream) {
    int sequence=fieldMovieRoute(field,stream,0);
    if (sequence>=0)
        fprintf(stderr,"regional: field %d movie %d as the JP scene plays it: no XA, sound sequence %d\n",
                field,stream,sequence);
    return sequence;
}
/* The JP scripts select these silent scores before their movie op. They
 * load the movie's WDS samples and reverb; copying only the SEDS events
 * plays them with the preceding field's samples (audible as beeps).
 * Field 20 already selects score 33 in both regions; field 300 keeps its
 * background music and has no movie effects. */
int pcRegionalFieldMovieMusic(int field, int stream) {
    return fieldMovieRoute(field,stream,1);
}
void regionalMovieEnd(void) { memset(&movie,0,sizeof movie); if (movieVideoEnd) movieVideoEnd(); }
void regionalMovieFrame(int frame) {
    if (!movie.active) return;
    movie.frame=frame;
    if (backlogCaption) backlogCaption(regionalSubtitle()); /* the dialogue backlog keeps the captions shown */
}
int regionalMovieIdentity(int out[5]) {
    memset(out,0,5*sizeof out[0]);
    if (!movie.active) return 0;
    out[0]=movie.japanese; out[1]=movie.disc; out[2]=movie.clip; out[3]=movie.baseLba; out[4]=movie.frame;
    return 1;
}
/* The subtitle settings retain the original US and Japanese track numbers. */
static int settingIn(const char* key, int fallback, int max) { int n=settingsInt(key,fallback); return n>=0 && n<=max ? n : 0; }
/* File values 3 and 4 already mean a built-in track with all sounds. */
static int subtitleSetting(int track) { return track == REGIONAL_PACK_SUBTITLES ? 5 : track; }
int regionalSubtitlesEnabled(void) {
    int n = settingIn("cutscene_subtitles", 0, 5);
    if (n == 5) return REGIONAL_PACK_SUBTITLES;
    return n > 2 ? n - 2 : n;
}
void regionalStageSubtitles(int track) {
    describe();
    if (settingIn("cutscene_subtitles", 0, 4) > 2 && !settingsGet("cutscene_sound_captions"))
        settingsSetInt("cutscene_sound_captions", 2);
    settingsSetInt("cutscene_subtitles", track >= 0 && track <= REGIONAL_PACK_SUBTITLES ? subtitleSetting(track) : 0);
}
void regionalSetSubtitles(int track) {
    regionalStageSubtitles(track);
    settingsSave();
}
int regionalSoundCaptions(void) {
    int legacy=settingIn("cutscene_subtitles",0,4)>2;
    return settingIn("cutscene_sound_captions",legacy ? 2 : 0,2);
}
void regionalSetSoundCaptions(int level) {
    describe(); settingsSetInt("cutscene_sound_captions",level>=0 && level<=2 ? level : 0);
    settingsSetInt("cutscene_subtitles",subtitleSetting(regionalSubtitlesEnabled())); /* no 3/4 left to read as "all sounds" */
    settingsSave();
}
int regionalLyrics(void) { return settingIn("cutscene_lyrics",0,1); }
void regionalSetLyrics(int on) { describe(); settingsSetInt("cutscene_lyrics",!!on); settingsSave(); }
int regionalInventedSpoken(void) { return settingIn("cutscene_invented_language",0,1); }
void regionalSetInventedSpoken(int on) { describe(); settingsSetInt("cutscene_invented_language",!!on); settingsSave(); }

typedef struct { unsigned char disc, clip; unsigned short start, end; const char* text; } Caption;
typedef struct { const Caption* cues; size_t count; } Track;
#define TRACK(t) ((Track){t,sizeof t/sizeof t[0]})
#if __has_include("subtitles.inc")
/* The captions: the movies' dialogue as the English script has it and
 * translated from the Japanese (subtitles.inc); a build without the file has
 * none. */
#include "subtitles.inc"
#define TABLE(t) TRACK(t)
#else
#define TABLE(t) ((Track){NULL,0})
#endif
#if __has_include("subtitles.inc") && __has_include("subtitles_translated.inc")
/* The Japanese track in the interface's languages. */
#include "subtitles_translated.inc"
#define LANGUAGES ((int)(sizeof captionsJapaneseLanguages/sizeof captionsJapaneseLanguages[0]))
#define PHRASES (sizeof captionPhrasesEnglish/sizeof captionPhrasesEnglish[0])
#else
static const struct { const char* code; const Caption* cues; size_t count; const char* const* phrases; } captionsJapaneseLanguages[1];
static const char* const captionPhrasesEnglish[1];
#define LANGUAGES 0
#define PHRASES 0
#endif
int regionalCaptionLanguageCount(void) { return LANGUAGES; }
const char* regionalCaptionLanguageCode(int i) { return i>=0 && i<LANGUAGES ? captionsJapaneseLanguages[i].code : NULL; }
const char* regionalCaptionLanguage(void) {
    const char* v=settingsGet("cutscene_caption_language");
    return v && *v ? v : "auto";
}
void regionalStageCaptionLanguage(const char* code) {
    describe(); settingsSet("cutscene_caption_language",code && *code ? code : "auto");
}
void regionalSetCaptionLanguage(const char* code) {
    regionalStageCaptionLanguage(code); settingsSave();
}
/* A sound caption or a song's line (the tables' English text) in the
 * language: its line at the phrase's index, the English where it has none. */
static const char* phraseIn(int language, const char* english) {
    for (size_t i=0;english && language>=0 && i<PHRASES;i++)
        if (!strcmp(captionPhrasesEnglish[i],english)) return captionsJapaneseLanguages[language].phrases[i];
    return english;
}
/* The Japanese track's table for the caption language: a translated one, or
 * -1 for the English (captionsJapanese). */
static int captionLanguageIndex(void) {
    const char* code=regionalCaptionLanguage();
    if (!strcmp(code,"auto")) code=l10nLanguageCode(l10nLanguage());
    for (int i=0;code && i<LANGUAGES;i++) if (!strcmp(code,captionsJapaneseLanguages[i].code)) return i;
    return -1;
}
enum { T_US, T_JP, T_JP_SPOKEN, T_VOICES, T_SOUNDS, T_LYRICS, T_LYRICS_REEL, T_COUNT };
static Track table(int which) {
    switch (which) {
    case T_US: return TABLE(captionsUS);
    case T_JP: return TABLE(captionsJapanese);
    case T_JP_SPOKEN: return TABLE(captionsJapaneseSpoken);
    case T_VOICES: return TABLE(captionsVoices);
    case T_SOUNDS: return TABLE(captionsSounds);
    case T_LYRICS: return TABLE(captionsLyrics);
    case T_LYRICS_REEL: return TABLE(captionsLyricsReel);
    default: return (Track){NULL,0};
    }
}
static const char* cueAt(int which, int disc, int clip, int frame) {
    Track t=table(which);
    for (size_t i=0;i<t.count;i++)
        if (t.cues[i].disc==disc && t.cues[i].clip==clip && frame>=t.cues[i].start && frame<t.cues[i].end) return t.cues[i].text;
    return NULL;
}
int regionalCaptionsAvailable(void) { return table(T_US).count>0; }
static RegionalPackCaption packCaption;
void regionalSetPackCaptionReader(RegionalPackCaption reader) { packCaption = reader; }
const char* regionalSubtitle(void) {
    if (pwSubsMovie && pwSubsMovie()) return NULL; /* not two subtitle tracks */
    if (movie.ownPictures==1) return NULL; /* the disc's own subtitles in the picture */
    return regionalCaptionWith(regionalSubtitlesEnabled(),regionalSoundCaptions());
}
const char* regionalCaption(int track) { return regionalCaptionWith(track,0); }
const char* regionalCaptionWith(int track, int sounds) {
    if (!movie.active) return NULL;
    if (track == REGIONAL_PACK_SUBTITLES)
        return packCaption ? packCaption(movie.japanese, movie.disc, movie.clip, movie.frame) : NULL;
    if (track < 1 || track > 2) return NULL;
    int clip=movie.clip, frame=movie.frame;
    /* The songs: JP movie 6 (its long reel) has a song of its own timing;
     * every other movie is looked up as the US numbering has it. */
    int reel=movie.japanese && movie.disc==2 && clip==6;
    const char* lyric=regionalLyrics() ? reel ? cueAt(T_LYRICS_REEL,2,6,frame) : cueAt(T_LYRICS,movie.disc,clip,frame) : NULL;
    /* JP movie 6 is the long story-footage reel: its opening exchange
     * uses clip 0's captions, later story speech is the scene split into
     * US clip 8. The actual credits (movie 0) have a different video
     * timeline despite sharing XA; never put later story captions there. */
    if (reel) {
        if (frame>=3601) { clip=8; frame-=3600; }
        else clip=0;
    }
    const char* line=NULL;
    int language=track==2 ? captionLanguageIndex() : -1;
    /* Japanese captions write the invented language as heard already. */
    int japanese=language>=0 && !strcmp(captionsJapaneseLanguages[language].code,"ja");
    if (track==2 && regionalInventedSpoken() && !japanese) line=cueAt(T_JP_SPOKEN,movie.disc,clip,frame);
    if (!line && language>=0) {
        const Caption* c=captionsJapaneseLanguages[language].cues;
        for (size_t i=0;i<captionsJapaneseLanguages[language].count && !line;i++)
            if (c[i].disc==movie.disc && c[i].clip==clip && frame>=c[i].start && frame<c[i].end) line=c[i].text;
    }
    if (!line) line=cueAt(track==2 ? T_JP : T_US,movie.disc,clip,frame);
    /* Sound captions (one table each for both tracks, in video frames):
     * voices ([screams]) from level 1, other sounds from level 2. */
    const char* voice=sounds>=1 ? cueAt(T_VOICES,movie.disc,clip,frame) : NULL;
    const char* sound=sounds>=2 ? cueAt(T_SOUNDS,movie.disc,clip,frame) : NULL;
    /* With the Japanese track in another language, its sounds and songs too. */
    voice=phraseIn(language,voice); sound=phraseIn(language,sound); lyric=phraseIn(language,lyric);
    const char* parts[4]={voice,sound,lyric,line};
    const char* only=NULL; int n=0;
    for (int i=0;i<4;i++) if (parts[i]) { only=parts[i]; n++; }
    if (n<=1) return only;
    /* Several at once: one line each, the sounds above. The buffer is this
     * track's and level's, reused by its next call (regional.h). */
    static char both[2][3][512];
    char* out=both[track-1][sounds>=0 && sounds<=2 ? sounds : 0];
    size_t used=0; out[0]='\0';
    for (int i=0;i<4;i++)
        if (parts[i] && used<sizeof both[0][0])
            used+=(size_t)snprintf(out+used,sizeof both[0][0]-used,"%s%s",used ? "\n" : "",parts[i]);
    return out;
}

size_t regionalPartSize(void) { return sizeof movie; }
void regionalPartInit(void* blob) { memset(blob,0,sizeof movie); }
void regionalPartSwap(void* blob) { CD_SWAP(movie,*(RegionalMovie*)blob); }

/* ---- save states (system/savestate.h) ---- */

/* The voice bundles' files are this process's. */
void regionalStateIo(XgState* s) {
    xgStateIo(s, "movie", &movie, sizeof movie);
    /* (entryLba: the file table's numbers have 24 bits) */
    XG_STATE_RANGE(s,movie.baseLba,0,0xffffff);
    XG_STATE_RANGE(s,movie.sourceLba,0,0xffffff);
}
