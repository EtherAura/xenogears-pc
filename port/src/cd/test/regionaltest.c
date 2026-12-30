/* Check first-launch voice saves without discs. With the player's original
 * US/JP images, check rebuilt bundles, bounds, video isolation and missing sources. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cd/cd_internal.h"
#include "cd/regional.h"
#include "system/settings.h"
#include "common.h"
#include "main/filesystem.h"
#include "test/env.h"
static CdDisc* current;
static int checks;
#include "test/check.h"
int cdDiscIsJapanese(void) { return discIsJapanese(current); }
int cdReadRawSector(int lba, uint8_t out[2352]) { return discRead(current,lba,out); }
int cdSetupPath(const char* p, char* out, size_t n) { return snprintf(out,n,"%s",p)>0; }
const char* cdSwapPath(int which) { (void)which; return NULL; } /* the Japanese discs come from the settings */
void spuCdSubmit(const int16_t* lr, int frames, int rate) { (void)lr; (void)frames; (void)rate; } /* xa.c's output */
/* the settings menu (system/uihooks.h): none here, the interface in English */
int l10nLanguage(void) { return 0; }
const char* l10nLanguageCode(int i) { (void)i; return "en"; }
typedef struct { unsigned char disc, clip; unsigned short start, end; const char* text; } Caption;
#if __has_include("../subtitles.inc")
#define XG_CAPTIONS 1 /* the captions (regional.c) */
#include "../subtitles.inc"
#endif
#if defined(XG_CAPTIONS) && __has_include("../subtitles_translated.inc")
#define XG_CAPTIONS_TRANSLATED 1 /* the Japanese track in the interface's languages */
#include "../subtitles_translated.inc"
/* Each translated track: the Japanese track's cues and timing, each a
 * non-empty line of well-formed UTF-8 (the fallback glyphs draw them). */
static int utf8(const unsigned char* p) {
 while (*p) {
  int n=*p<0x80?0:(*p&0xE0)==0xC0?1:(*p&0xF0)==0xE0?2:(*p&0xF8)==0xF0?3:-1;
  if (n<0 || (n==0 && *p<32)) return 0;
  for (int i=1;i<=n;i++) if ((p[i]&0xC0)!=0x80) return 0;
  p+=n+1;
 }
 return 1;
}
static int translatedCheck(void) {
 const size_t n=sizeof captionsJapanese/sizeof captionsJapanese[0];
 for (size_t l=0;l<sizeof captionsJapaneseLanguages/sizeof captionsJapaneseLanguages[0];l++) {
  const Caption* t=captionsJapaneseLanguages[l].cues;
  CHECK(captionsJapaneseLanguages[l].count==n);
  for (size_t i=0;i<n;i++) {
   CHECK(t[i].disc==captionsJapanese[i].disc && t[i].clip==captionsJapanese[i].clip);
   CHECK(t[i].start==captionsJapanese[i].start && t[i].end==captionsJapanese[i].end);
   CHECK(t[i].text && t[i].text[0] && utf8((const unsigned char*)t[i].text));
  }
 }
 /* The sound captions and the songs' lines: every one of the four tables
  * has a phrase, and each language a line for it that keeps its marks
  * (square brackets, tildes). */
 const size_t phrases=sizeof captionPhrasesEnglish/sizeof captionPhrasesEnglish[0];
#define COVERED(t) for (size_t i=0;i<sizeof t/sizeof t[0];i++) { \
  size_t k=0; while (k<phrases && strcmp(captionPhrasesEnglish[k],t[i].text)) k++; CHECK(k<phrases); }
 COVERED(captionsVoices) COVERED(captionsSounds) COVERED(captionsLyrics) COVERED(captionsLyricsReel)
#undef COVERED
 for (size_t l=0;l<sizeof captionsJapaneseLanguages/sizeof captionsJapaneseLanguages[0];l++)
  for (size_t k=0;k<phrases;k++) {
   const char* t=captionsJapaneseLanguages[l].phrases[k]; const char* e=captionPhrasesEnglish[k];
   CHECK(t && t[0]==e[0] && t[1] && utf8((const unsigned char*)t));
   CHECK(t[strlen(t)-1]==e[strlen(e)-1]);
  }
 return 0;
}
#endif
/* Cue boundaries are half-open. A rounded overlap silently hides the next
 * line because the runtime selects the first active cue. */
#ifdef XG_CAPTIONS
static int captionTrackCheck(const Caption* track, size_t count) {
 for (size_t i=0;i<count;i++) {
  const Caption* c=&track[i];
  CHECK(c->disc>=1 && c->disc<=2 && c->start>=1 && c->end>c->start);
  CHECK(c->text && c->text[0]);
  for (const unsigned char* p=(const unsigned char*)c->text;*p;p++)
   CHECK(*p>=32 && *p<127); /* native dialogue font's caption repertoire */
  if (i) {
   const Caption* p=&track[i-1];
   CHECK(p->disc<c->disc || (p->disc==c->disc && p->clip<=c->clip));
   if (p->disc==c->disc && p->clip==c->clip) CHECK(p->end<=c->start);
  }
 }
 return 0;
}
#endif
/* The music-only US story-footage reel keeps every authored byte. The
 * actual credits are movie 0: its complete JP XA is consecutive from the
 * beginning; only the US file's three trailing padding sectors are silent. */
static int fullEndingCheck(CdDisc* jp, int jpBegin, int begin, int sectors, int compilation) {
 uint8_t raw[2352], original[2352], source[2352];int audio=0;
 regionalMovieEnd();regionalMovieBegin(begin);
 for (int o=0;o<sectors;o++) {
  CHECK(discRead(current,begin+o,raw));memcpy(original,raw,sizeof raw);
  regionalMovieSector(begin+o,raw);
  if (compilation || (original[18]&0x44)!=0x44) CHECK(!memcmp(raw,original,sizeof raw));
  else {
   CHECK(!memcmp(raw,original,24) && !memcmp(raw+2328,original+2328,24));
   if (o<67368) {
    CHECK(discRead(jp,jpBegin+o,source));CHECK(!memcmp(raw+24,source+24,2304));
   } else {
    static const uint8_t silence[2304]={0};CHECK(!memcmp(raw+24,silence,sizeof silence));
   }
  }
  if ((original[18]&0x44)==0x44) audio++;
 }
 CHECK(audio==(compilation?3318:8424));return 0;
}
static unsigned read16(const uint8_t* p) { return p[0]|p[1]<<8; }
static unsigned read32(const uint8_t* p) { return p[0]|(unsigned)p[1]<<8|(unsigned)p[2]<<16|(unsigned)p[3]<<24; }
static int sizeAt(const uint8_t* t, int i) { return (int32_t)read32(t+7*i+3); }
static int lbaAt(const uint8_t* t, int i) { return t[7*i]|t[7*i+1]<<8|t[7*i+2]<<16; }
static int tables(CdDisc* d, uint8_t* table, uint16_t* dirs) {
 uint8_t raw[2352];
 for (int i=0;i<16;i++) { if(!discRead(d,24+i,raw)) return 0; memcpy(table+2048*i,raw+24,2048); }
 if(!discRead(d,40,raw)) return 0;
 for(int i=0;i<61;i++) dirs[i]=read16(raw+24+2*i);
 return 1;
}
static uint8_t* file(CdDisc* d, const uint8_t* t, int i) {
 int n=sizeAt(t,i), lba=lbaAt(t,i); if(n<=0 || n>8*1024*1024) return NULL;
 uint8_t* p=calloc(1,(n+3)&~3); uint8_t raw[2352];
 for(int off=0;off<n;off+=2048) { if(!discRead(d,lba++,raw)) { free(p);return NULL; } memcpy(p+off,raw+24,n-off<2048?n-off:2048); }
 return p;
}
/* Ending scenes use the base release's sequenced effects instead of JP XA.
 * Check that assumption against the player's images, independently of the
 * routing lookup: sequences 0, 2 and 3 must supply the same complete bank. */
static int endingBanksCheck(CdDisc* jp, const uint8_t* t, const uint16_t* dirs,
                           const uint8_t* j, const uint16_t* jd) {
 const int sequences[]={0,2,3};
 for (unsigned k=0;k<sizeof sequences/sizeof sequences[0];k++) {
  int f=0x115+sequences[k], a=dirs[0x1c]-1+f-1, b=jd[0x1c]-1+f-1;
  int n=sizeAt(t,a);
  CHECK(n>0 && n==sizeAt(j,b));
  uint8_t* us=file(current,t,a); uint8_t* other=file(jp,j,b);
  CHECK(us && other);
  CHECK(!memcmp(us,other,n));
  free(us);free(other);
 }
 /* Silent scores 31/33/34 load the movie WDS samples. The SEDS banks
  * alone are insufficient: their sample numbers otherwise select sounds
  * from the previous field, producing the reported high-pitched beeps. */
 const int cues[]={31,33,34};
 for (unsigned k=0;k<sizeof cues/sizeof cues[0];k++) {
  for (int score=0;score<2;score++) {
   int f=0x13+2*cues[k]+score, a=dirs[0x1c]-1+f-1, b=jd[0x1c]-1+f-1;
   int n=sizeAt(t,a);
   CHECK(n>0 && n==sizeAt(j,b));
   uint8_t* us=file(current,t,a); uint8_t* other=file(jp,j,b);
   CHECK(us && other && !memcmp(us,other,n));
   if (score) {
    CHECK(n>=0x24 && !memcmp(us,"smds",4));
    for (int track=0;track<us[0x14];track++) {
     CHECK(0x24+2*track<=n);
     unsigned at=read16(us+0x22+2*track);
     CHECK(at<(unsigned)n && us[at]==0x90); /* no music notes */
    }
   }
   free(us);free(other);
  }
 }
 return 0;
}
static const char* testPackCaption(int japanese, int disc, int clip, int frame) {
 return !japanese && disc == 1 && clip == 2 && frame == 17 ? "A pack cue" : NULL;
}

static int voiceReadbackCheck(int movie, int battle) {
 CHECK(regionalMovieEnabled()==movie);
 CHECK(settingsBool("japanese_battle_voices",0)==battle);
 return 0;
}

static int voiceSaveCheck(const char* path, int movie, int battle) {
 CHECK(voiceReadbackCheck(movie,battle)==0);
 char* contents=SDL_LoadFile(path,NULL);
 CHECK(contents);
 const char movieKey[]="japanese_cutscene_audio=";
 const char battleKey[]="japanese_battle_voices=";
 int movieRows=0, battleRows=0, movieMatches=0, battleMatches=0;
 for (char* line=strtok(contents,"\n"); line; line=strtok(NULL,"\n")) {
  if (!strncmp(line,movieKey,sizeof movieKey-1)) {
   movieRows++;
   movieMatches+=!strcmp(line+sizeof movieKey-1,movie?"1":"0");
  }
  if (!strncmp(line,battleKey,sizeof battleKey-1)) {
   battleRows++;
   battleMatches+=!strcmp(line+sizeof battleKey-1,battle?"1":"0");
  }
 }
 SDL_free(contents);
 CHECK(movieRows==1 && movieMatches==1);
 CHECK(battleRows==1 && battleMatches==1);
 printf("regional voice settings: saved (%d,%d)\n",movie,battle);
 return 0;
}

/* A Japanese disc saved after regionalInit (the setup screen's) is the one used, until an image is tried. Nothing
 * here is saved: the settings file keeps only what the voice rows' checks wrote. */
static int savedDiscCheck(void) {
 settingsUnset("japanese_disc1"); settingsUnset("japanese_disc2");
 regionalInit();
 CHECK(!regionalSourcePath(1)[0]);
 settingsSet("japanese_disc1","/missing/first.cue");
 CHECK(!strcmp(regionalSourcePath(1),"/missing/first.cue"));
 settingsSet("japanese_disc1","/missing/second.cue");
 CHECK(!strcmp(regionalSourcePath(1),"/missing/second.cue"));
 settingsSet("japanese_disc1","");
 CHECK(!strcmp(regionalSourcePath(1),"/missing/second.cue")); /* an empty setting changes nothing */
 CHECK(!regionalSourcePath(2)[0]); /* never set */
 CHECK(!strstr(regionalSourceStatus(1),"ready")); /* tried: it keeps its path for the run */
 settingsSet("japanese_disc1","/missing/third.cue");
 CHECK(!strcmp(regionalSourcePath(1),"/missing/second.cue"));
 settingsUnset("japanese_disc1");
 return 0;
}

static int voiceSettingsCheck(const char* path, int write) {
 CHECK(path[0] && strcmp(path,"none"));
 CHECK(testSetEnv("XG_SETTINGS",path)==0);
 CHECK(testSetEnv("XG_JAPANESE_CUTSCENE_AUDIO","")==0);
 CHECK(testSetEnv("XG_JAPANESE_BATTLE_VOICES","")==0);
 CHECK(testSetEnv("XG_JAPANESE_DISC1","")==0);
 CHECK(testSetEnv("XG_JAPANESE_DISC2","")==0);
 if (write) {
  /* Give the untouched battle setting an explicit zero for the first save. */
  settingsSetInt("japanese_battle_voices",0);
  regionalSetMovie(1);
  CHECK(voiceSaveCheck(path,1,0)==0);
  regionalSetBattle(1);
  CHECK(voiceSaveCheck(path,1,1)==0);
  regionalSetMovie(0);
  CHECK(voiceSaveCheck(path,0,1)==0);
 } else {
  CHECK(voiceReadbackCheck(0,1)==0);
  CHECK(settingsBool("japanese_cutscene_audio",-1)==0);
  printf("regional voice settings: fresh process loaded (0,1)\n");
 }
 CHECK(savedDiscCheck()==0);
 printf("regional voice settings: %d checks passed\n",checks);
 return 0;
}

int main(int argc, char** argv) {
 if (argc==3 && !strcmp(argv[1],"settings-write")) return voiceSettingsCheck(argv[2],1);
 if (argc==3 && !strcmp(argv[1],"settings-read")) return voiceSettingsCheck(argv[2],0);
 if(argc!=5 && argc!=6) return 2; /* US1 US2 JP1 JP2 [audio bits] */
 int mode=argc==6?atoi(argv[5]):3, missing=mode==4, battleOn=missing?1:mode&1, movieOn=missing?1:(mode>>1)&1;
 testSetEnv("XG_SETTINGS","none"); testSetEnv("XG_JAPANESE_BATTLE_VOICES",battleOn?"1":"0");
 testSetEnv("XG_JAPANESE_CUTSCENE_AUDIO",movieOn?"1":"0"); testSetEnv("XG_CUTSCENE_SUBTITLES","1");
 testSetEnv("XG_JAPANESE_DISC1",missing?"/missing/japanese-disc1.cue":argv[3]); testSetEnv("XG_JAPANESE_DISC2",missing?"/missing/japanese-disc2.cue":argv[4]);
 regionalInit();
#ifdef XG_CAPTIONS
 CHECK(captionTrackCheck(captionsUS,sizeof captionsUS/sizeof captionsUS[0])==0);
 CHECK(captionTrackCheck(captionsJapanese,sizeof captionsJapanese/sizeof captionsJapanese[0])==0);
#define TABLE_CHECK(t) CHECK(captionTrackCheck(t,sizeof t/sizeof t[0])==0)
 TABLE_CHECK(captionsJapaneseSpoken);TABLE_CHECK(captionsVoices);TABLE_CHECK(captionsSounds);
 TABLE_CHECK(captionsLyrics);TABLE_CHECK(captionsLyricsReel);
#undef TABLE_CHECK
#endif
#ifdef XG_CAPTIONS_TRANSLATED
 CHECK(translatedCheck()==0);
 CHECK(regionalCaptionLanguageCount()==(int)(sizeof captionsJapaneseLanguages/sizeof captionsJapaneseLanguages[0]));
#else
 CHECK(regionalCaptionLanguageCount()==0);
#endif
 CHECK(regionalBattleEnabled()==battleOn && regionalMovieEnabled()==movieOn);
 regionalSetMovie(!movieOn); CHECK(regionalMovieEnabled()!=movieOn && regionalBattleEnabled()==battleOn); regionalSetMovie(movieOn);
 /* Before the game reads a file a choice counts at once (the setup screen); from the first file on it is the next launch's. */
 regionalSetBattle(!battleOn); CHECK(regionalBattleEnabled()==!battleOn);
 regionalSetBattle(battleOn); CHECK(regionalBattleEnabled()==battleOn);
 CHECK(pcRegionalFile(-1,NULL,NULL,NULL)==0); /* (the game's first read) */
 regionalSetBattle(!battleOn); CHECK(regionalBattleEnabled()==battleOn); /* allocation snapshot */
 for(int disc=1;disc<=2;disc++) {
  current=discOpen(argv[disc]); CdDisc* jp=discOpen(argv[disc+2]); CHECK(current && jp);
  uint8_t t[32768],j[32768]; uint16_t dirs[61],jd[61];
  CHECK(tables(current,t,dirs) && tables(jp,j,jd));
  CHECK(endingBanksCheck(jp,t,dirs,j,jd)==0);
  if (disc == 1) {
   regionalSetPackCaptionReader(testPackCaption);
   regionalSetSubtitles(REGIONAL_PACK_SUBTITLES);
   CHECK(settingsInt("cutscene_subtitles",0)==5);
   regionalSetSoundCaptions(1);
   CHECK(regionalSubtitlesEnabled()==REGIONAL_PACK_SUBTITLES);
   regionalMovieBegin(lbaAt(t,dirs[0x19]+2));
   regionalMovieFrame(17);
   const char* cue=regionalSubtitle(); CHECK(cue && !strcmp(cue,"A pack cue"));
   regionalMovieFrame(18); CHECK(!regionalSubtitle());
   regionalMovieEnd();
   regionalSetPackCaptionReader(NULL);
   settingsUnset("cutscene_sound_captions");
   regionalSetSubtitles(1);
  }
  CHECK(regionalSourceFound(disc)==!missing); /* the menu's check, before the image is opened */
  if (missing) {
   CHECK(pcRegionalFile(dirs[0x2d]-1+0x11,t,dirs,NULL)==0);
   CHECK(strstr(regionalSourceStatus(disc),"ready")==NULL);
   CHECK(pcRegionalFieldMovieSound(20,10)==-1); /* no Japanese disc: as it is */
   CHECK(pcRegionalFieldMovieMusic(622,8)==-1 && pcRegionalFieldMovieMusic(665,11)==-1);
   int begin=lbaAt(t,dirs[0x19]+2); uint8_t raw[2352], old[2352];
   regionalMovieBegin(begin);CHECK(discRead(current,begin+7,raw));memcpy(old,raw,2352);
   regionalMovieSector(begin+7,raw);CHECK(!memcmp(raw,old,2352));regionalMovieEnd();
   /* Chosen in the menu with nothing read from a JP image yet: used at once. */
   char why[1200];
   CHECK(regionalSetSource(disc,argv[disc+2],why,sizeof why) && strstr(why,"saved.") && !strstr(why,"Restart"));
   CHECK(regionalSourceFound(disc) && strstr(regionalSourceStatus(disc),"ready"));
   CHECK(regionalSetSource(disc,argv[disc+2],why,sizeof why) && strstr(why,"Restart")); /* now open: next launch */
   discClose(current);discClose(jp);continue;
  }
  for(int f=0x12;f<=0x5c;f++) {
   int i=dirs[0x2d]-1+f-1, ji=jd[0x2d]-1+f-1, n=pcRegionalFile(i,t,dirs,NULL);
   if (!battleOn) { CHECK(n==0);continue; }
   CHECK(n>=sizeAt(t,i));
   uint8_t* p=malloc(n+32); memset(p,0xcd,n+32);
   CHECK(pcRegionalFile(i,t,dirs,p)==n);
   for(int k=0;k<32;k++) CHECK(p[n+k]==0xcd);
   uint8_t* a=file(current,t,i);uint8_t* b=file(jp,j,ji); CHECK(a && b);
   if(f<0x1f) {
    unsigned prefix=read32(a+16), jb=read32(b+16), end=read32(b+24);
    CHECK(!memcmp(p+28,a+28,prefix-28));
    CHECK(!memcmp(p+prefix,b+jb,end-jb));
    CHECK(read32(p+20)==prefix+read32(b+20)-jb && read32(p+24)==prefix+end-jb);
   } else CHECK(!memcmp(p,b,sizeAt(j,ji)));
   free(a);free(b);free(p);
  }
  int i=dirs[0x2c]-1+6, n=pcRegionalFile(i,t,dirs,NULL); CHECK(battleOn ? n>=sizeAt(t,i) : n==0);
  CHECK(!pcRegionalFile(dirs[4]-1,t,dirs,NULL)); /* field untouched */
  for(int clip=0;clip<-sizeAt(t,dirs[0x19]-1);clip++) {
   int i=dirs[0x19]+clip, begin=lbaAt(t,i), sectors=sizeAt(t,i)/2336;
   regionalMovieBegin(begin);
   uint8_t raw[2352], old[2352];
   CHECK(discRead(current,begin,raw));memcpy(old,raw,2352);
   regionalMovieSector(begin,raw);CHECK(!memcmp(raw,old,2352)); /* video exact */
   CHECK(discRead(current,begin+7,raw));memcpy(old,raw,2352);
   regionalMovieSector(begin+7,raw);CHECK(!memcmp(raw,old,24) && !memcmp(raw+2328,old+2328,24));
   if (!movieOn) CHECK(!memcmp(raw,old,2352));
   /* Ordinary clips: the matching XA sector from the same JP movie. */
   if(movieOn && !(disc==2 && clip==6) && clip<(disc==1?17:6)) {
    int ji=jd[0x19]+clip;CHECK(discRead(jp,lbaAt(j,ji)+7,old));CHECK(!memcmp(raw+24,old+24,2304));
   }
   if (clip==0) { /* field movies played as the JP scenes (startFieldTransition) */
    int on=movieOn && disc==2;
    CHECK(pcRegionalFieldMovieSound(20,10)==(on?2:-1) && pcRegionalFieldMovieSound(622,8)==(on?0:-1));
    CHECK(pcRegionalFieldMovieSound(300,9)==(on?0xFF:-1) && pcRegionalFieldMovieSound(664,11)==(on?3:-1));
    CHECK(pcRegionalFieldMovieSound(665,11)==(on?3:-1));
    CHECK(pcRegionalFieldMovieSound(24,8)==-1 && pcRegionalFieldMovieSound(20,6)==-1 && pcRegionalFieldMovieSound(618,6)==-1);
    CHECK(pcRegionalFieldMovieMusic(622,8)==(on?31:-1));
    CHECK(pcRegionalFieldMovieMusic(664,11)==(on?34:-1) && pcRegionalFieldMovieMusic(665,11)==(on?34:-1));
    CHECK(pcRegionalFieldMovieMusic(300,9)==-1 && pcRegionalFieldMovieMusic(20,10)==-1);
    CHECK(pcRegionalFieldMovieMusic(24,8)==-1 && pcRegionalFieldMovieMusic(618,6)==-1);
   }
   if (movieOn && disc==2 && (clip==0 || clip==6)) {
    regionalMovieEnd(); regionalMovieBegin(begin);
    CHECK(fullEndingCheck(jp,lbaAt(j,jd[0x19]+clip),begin,sectors,clip==6)==0);
   }
   if (movieOn && disc==2 && clip>=8) {
    const int shift[]={3600,2000,2300,2900};
    int sourceOffset=(shift[clip-8]*10+7)/8*8+7;
    CHECK(discRead(jp,lbaAt(j,jd[0x19]+6)+sourceOffset,old));
    CHECK(!memcmp(raw+24,old+24,2304));
   }
#ifdef XG_CAPTIONS_TRANSLATED
   /* The Japanese track in a chosen language, English for "en" and for
    * "auto" with no interface language (this test links no l10n). */
   if (disc==1 && clip==2) {
    const Caption* de=NULL;
    for (size_t l=0;l<sizeof captionsJapaneseLanguages/sizeof captionsJapaneseLanguages[0];l++)
     if (!strcmp(captionsJapaneseLanguages[l].code,"de")) de=captionsJapaneseLanguages[l].cues;
    size_t i=0; while (captionsJapanese[i].disc!=1 || captionsJapanese[i].clip!=2) i++;
    CHECK(de);
    regionalMovieEnd(); regionalMovieBegin(begin); regionalMovieFrame(captionsJapanese[i].start);
    regionalSetCaptionLanguage("de"); CHECK(regionalCaption(2) && !strcmp(regionalCaption(2),de[i].text));
    regionalSetCaptionLanguage("en"); CHECK(regionalCaption(2) && !strcmp(regionalCaption(2),captionsJapanese[i].text));
    regionalSetCaptionLanguage("auto"); CHECK(regionalCaption(2) && !strcmp(regionalCaption(2),captionsJapanese[i].text));
    CHECK(!strcmp(regionalCaptionLanguage(),"auto"));
    /* Between the movie's first two lines only the rain is captioned: in
     * the language with the Japanese track, in English with the US one. */
    regionalMovieFrame(55);
    CHECK(regionalCaptionWith(2,2) && !strcmp(regionalCaptionWith(2,2),"[rain]"));
    regionalSetCaptionLanguage("de");
    CHECK(regionalCaptionWith(2,2) && !strcmp(regionalCaptionWith(2,2),"[Regen]"));
    CHECK(regionalCaptionWith(1,2) && !strncmp(regionalCaptionWith(1,2),"[rain]\n",7)); /* and the US line under it */
    CHECK(regionalCaptionWith(2,1)==NULL);
    regionalSetCaptionLanguage("auto");
   }
#endif
#ifdef XG_CAPTIONS
#include "subtitles_test.inc"
#endif
   CHECK(discRead(current,begin+sectors-1,raw));regionalMovieSector(begin+sectors-1,raw);
   regionalMovieEnd(); CHECK(regionalSubtitle()==NULL);
  }
  if (battleOn) {
   int base=dirs[0x2d]-1, voice=base+0x11, native=base+0x10;
   int vn=pcRegionalFile(voice,t,dirs,NULL), nn=sizeAt(t,native);
   uint8_t* v=malloc(vn+16); uint8_t* a=malloc(nn+16); CHECK(v && a && nn>0);
   memset(v,0xcd,vn+16);memset(a,0xcd,nn+16);
   LoadingBatchCommand batch[]={{.m0_fileIndex=0x12,.m4_loadPtr=v},{.m0_fileIndex=0x11,.m4_loadPtr=a},{0}};
   CHECK(pcRegionalBatch(batch,base,t,dirs)==1);
   uint8_t* expected=file(current,t,native); CHECK(expected && !memcmp(a,expected,nn));free(expected);
   expected=malloc(vn); CHECK(expected && pcRegionalFile(voice,t,dirs,expected)==vn && !memcmp(v,expected,vn));free(expected);
   for(int k=0;k<16;k++) CHECK(v[vn+k]==0xcd && a[nn+k]==0xcd);
   uint8_t bad[32768];memcpy(bad,t,sizeof bad);memset(bad+7*native,0xff,3);
   memset(v,0xab,vn);memset(a,0xab,nn);
   CHECK(pcRegionalBatch(batch,base,bad,dirs)==-1);
   for(int k=0;k<vn;k++) CHECK(v[k]==0xab);
   for(int k=0;k<nn;k++) CHECK(a[k]==0xab);
   free(v);free(a);
  }
  char why[1200]; CHECK(!regionalSetSource(disc,argv[disc],why,sizeof why));
  CHECK(strstr(why,"Japanese Disc"));
  CdDisc* us=current; current=jp;
  CHECK(cdDiscIsJapanese() && !pcRegionalFile(jd[0x2d]-1+0x11,j,jd,NULL));
#ifdef XG_CAPTIONS
#include "subtitles_reels_test.inc"
#endif
  int begin=lbaAt(j,jd[0x19]+2); uint8_t raw[2352], old[2352];
  regionalMovieBegin(begin);CHECK(discRead(jp,begin+7,raw));memcpy(old,raw,2352);
  regionalMovieSector(begin+7,raw);CHECK(!memcmp(raw,old,2352));regionalMovieEnd();
  current=us;
  discClose(current);discClose(jp);
 }
 printf("regional audio: %d checks passed\n",checks);return 0;
}
