/*
 * The game's text from another source (gametext.h): the settings, the
 * sources' images, the lookup src/main/dialog.c makes (include/
 * pc_gametext.h), the fonts and the glyphs a source brings.
 */

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "main/dialog.h"
#include "main/game_state.h"
#include "pc_gameplay.h"
#define PC_GAMETEXT_DEFINE
#include "pc_gametext.h"
#include "pc_glyph.h"
#include "pc_perfectworks.h"
#include "pc_wide.h"

#include "cd/cd.h"
#include "cd/movievideo.h"
#include "cd/regional.h"
#include "cd/verify.h"
#include "extras/gallery.h" /* the field script walker (gallery_refs.c), in every build (extras.cmake) */
#include "gametext.h"
#include "gametext_live.h"
#include "perfectworks.h" /* the retranslated script's discs (names) */
#include "savestate.h"
#include "settings.h"
#include "env.h"

/* The game's: the current field's dialogue and map, the battle event's
 * dialogue and the world map's places (see screenTable). */
extern u8* rawFieldDialogBundle;
extern s32 fieldMapNumber;
extern u8* battleEventVarDialogueBundle;
extern u8* worldmapFile1Buffer_1C;
extern s32 worldmapFile1; /* initWorldMap's base + 1, the file that supplies worldmapFile1Buffer */

int pcGameTextOn;

#ifdef VERSION_JP
#define OTHER_REGION "US"
#else
#define OTHER_REGION "JP"
#endif

static uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] | p[1] << 8); }

static uint64_t fnv(uint64_t h, const void* p, size_t n) {
    const uint8_t* b = p;
    while (n--) h = (h ^ *b++) * UINT64_C(1099511628211);
    return h;
}
#define FNV_START UINT64_C(14695981039346656037)

static const char* const categoryKeys[GT_CATEGORIES] = {"dialogue", "battle", "menus", "names"};

/* ---- settings ---------------------------------------------------------------------------- */

static struct {
    int init;
    int source[GT_CATEGORIES];
    char pack[GT_CATEGORIES][64];
    char status[GT_CATEGORIES][300];
    int given[GT_CATEGORIES], kept[GT_CATEGORIES];
    int pictures[GT_CATEGORIES]; /* text_<category>_pictures: its pictures with text too */
    unsigned generation;         /* any change of a source */
} cfg;

/* A French disc uses proportional print. Its tables and font stay separate
 * from the external text image, which may be the second language. */
static int discAtelier;

static void updateOn(void) {
    int on = 0;
    for (int c = 0; c < GT_CATEGORIES; c++) on |= cfg.source[c] != GT_SOURCE_DISC;
    /* names (gametext_names.c, namesText): with a choice saved, the text goes through them; what the running disc
     * is (gtNamesSetDisc) they are told there */
    pcGameTextOn = on || discAtelier || gtNamesChosen();
}

void gameTextNamesChanged(void) { updateOn(); }

/* The source category c's text comes from: the chosen one, or the running disc as its text image. */
static int sourceUsed(int c) {
    return discAtelier && cfg.source[c] == GT_SOURCE_DISC ? GT_SOURCE_IMAGE : cfg.source[c];
}

static int sourceSetting(const char* v) {
    if (!v || !*v || !strcmp(v, "disc")) return GT_SOURCE_DISC;
    if (!strcmp(v, "other")) return GT_SOURCE_OTHER;
    if (!strcmp(v, "image")) return GT_SOURCE_IMAGE;
    if (!strncmp(v, "pack:", 5) && v[5]) return GT_SOURCE_PACK;
    return -1;
}

static void parseSource(int c, const char* v) {
    cfg.source[c] = sourceSetting(v);
    cfg.pack[c][0] = '\0';
    if (cfg.source[c] == GT_SOURCE_PACK) {
        snprintf(cfg.pack[c], sizeof(cfg.pack[c]), "%.63s", v + 5);
    } else if (cfg.source[c] < 0) {
        cfg.source[c] = GT_SOURCE_DISC;
        fprintf(stderr, "gametext: text_%s=%s: no such source; the disc's text\n", categoryKeys[c], v);
    }
}

static const char* packMovieCaption(int japanese, int disc, int clip, int frame) {
    return gtPackMovieCaption(gtCategoryPack(GT_DIALOGUE), japanese, disc, clip, frame);
}

void gameTextInit(void) {
    if (cfg.init) return;
    cfg.init = 1;
    regionalSetPackCaptionReader(packMovieCaption);
    for (int c = 0; c < GT_CATEGORIES; c++) {
        char key[32], comment[200];
        snprintf(key, sizeof(key), "text_%s", categoryKeys[c]);
        snprintf(comment, sizeof(comment),
                 "%s: the game's %s text: disc (default), other (the other release's disc), pack:<id>", key,
                 categoryKeys[c]);
        settingsDescribe(key, comment);
        parseSource(c, settingsGet(key));
        if (gameTextHasPictures(c)) {
            snprintf(key, sizeof(key), "text_%s_pictures", categoryKeys[c]);
            snprintf(comment, sizeof(comment),
                     "%s: 1: the %s' pictures with text from the same source too (0: the disc's, default)", key,
                     categoryKeys[c]);
            settingsDescribe(key, comment);
            cfg.pictures[c] = settingsBool(key, 0);
        }
    }
    settingsDescribe("text_other_disc1", "text_other_disc1: the other release's Disc 1 image for its text (read-only)");
    settingsDescribe("text_other_disc2", "text_other_disc2: the other release's Disc 2 image for its text (read-only)");
    settingsDescribe("text_image1", "text_image1: a text image for Disc 1 (a translation patch on your own image; read-only)");
    settingsDescribe("text_image2", "text_image2: a text image for Disc 2 (read-only)");
    settingsDescribe("text_swap_return", "text_swap_return: the choices to restore on the next language swap");
    updateOn();
}

static int currentDisc(void);
static GtImage* retailImage(int d);

u16 pcFontNarrowFrom, pcFontNarrowTo;
static int discTallWindows; /* pcGameTextTallWindows: the running disc's own text */

/* What the running disc's code does to its text that the port does as its own: Megera's narrow lower case and tall
 * field windows. */
static void runningDiscText(void) {
    int megera = gtImageMegeraRussian(retailImage(currentDisc()));
    pcFontNarrowFrom = megera ? GT_MEGERA_NARROW_FROM : 0;
    pcFontNarrowTo = megera ? GT_MEGERA_NARROW_TO : 0;
    discTallWindows = megera;
    discAtelier = gtImageAtelierFrench(retailImage(currentDisc()));
    updateOn();
}

void pcGameTextInit(void) {
    gameTextInit();
    runningDiscText();
    /* XG_TEXT_EXPORT=this, other or image: write that text pack now (headless runs, tests). */
    static int exported;
    const char* want = envTextOf(SDL_getenv("XG_TEXT_EXPORT"));
    if (!exported && want != NULL && (!strcmp(want, "this") || !strcmp(want, "other") || !strcmp(want, "image"))) {
        exported = 1;
        char id[64], why[512];
        int ok = gameTextExportPack(!strcmp(want, "image") ? 2 : !strcmp(want, "other"), id, sizeof(id), why, sizeof(why));
        fprintf(stderr, "gametext: export %s: %s\n", ok ? "done" : "failed", why);
    }
}

int gameTextSource(int c) {
    gameTextInit();
    return c >= 0 && c < GT_CATEGORIES ? cfg.source[c] : GT_SOURCE_DISC;
}

const char* gameTextPack(int c) {
    gameTextInit();
    return c >= 0 && c < GT_CATEGORIES ? cfg.pack[c] : "";
}

const char* gameTextCategoryKey(int c) {
    return c >= 0 && c < GT_CATEGORIES ? categoryKeys[c] : "";
}

const char* gameTextOtherRegion(void) {
    return OTHER_REGION;
}

static void releaseCategoryPack(int c);

static void sourceValue(char value[80], int source, const char* pack) {
    switch (source) {
    case GT_SOURCE_OTHER: strcpy(value, "other"); break;
    case GT_SOURCE_IMAGE: strcpy(value, "image"); break;
    case GT_SOURCE_PACK: snprintf(value, 80, "pack:%s", pack ? pack : ""); break;
    default: strcpy(value, "disc"); break;
    }
}

static void setSource(int c, int source, const char* pack) {
    if (c < 0 || c >= GT_CATEGORIES) return;
    char key[32], value[80];
    snprintf(key, sizeof(key), "text_%s", categoryKeys[c]);
    sourceValue(value, source, pack);
    parseSource(c, value);
    releaseCategoryPack(c);
    cfg.given[c] = cfg.kept[c] = 0;
    cfg.generation++;
    settingsSet(key, value);
}

void gameTextSetSource(int c, int source, const char* pack) {
    gameTextInit();
    setSource(c, source, pack);
    settingsSave();
    updateOn();
}

/* ---- pictures with text (gametext_picture.c) ---------------------------------------------- */

int gameTextHasPictures(int c) {
    return c == GT_MENUS || c == GT_BATTLE;
}

int gameTextPictures(int c) {
    gameTextInit();
    return c >= 0 && c < GT_CATEGORIES && gameTextHasPictures(c) && cfg.pictures[c];
}

static void setPictures(int c, int on) {
    if (c < 0 || c >= GT_CATEGORIES || !gameTextHasPictures(c)) return;
    char key[40];
    snprintf(key, sizeof(key), "text_%s_pictures", categoryKeys[c]);
    cfg.pictures[c] = !!on;
    cfg.generation++;
    settingsSetInt(key, cfg.pictures[c]);
}

void gameTextSetPictures(int c, int on) {
    gameTextInit();
    setPictures(c, on);
    settingsSave();
}

int gameTextPackHasMovies(void) {
    gameTextInit();
    return gtPackHasMovies(gtCategoryPack(GT_DIALOGUE), !strcmp(OTHER_REGION, "US"));
}

/* cd/movievideo.c (weak: the text tests link without it). */
extern int movieVideoMode(void) __attribute__((weak));
extern void movieVideoStageMode(int mode) __attribute__((weak));

/* A translation's discs in use (gameTextFollowDisc): their text is the disc's, in their language. */
static int followingDisc(void) {
    const char* name = settingsGet("disc_language");
    return name != NULL && name[0] != '\0';
}

/* The movie subtitle track a source's language brings: a translation's discs the Japanese script's captions in
 * their language (gameTextFollowDisc), as its movies have no subtitles of their own. */
static int languageTrack(int source) {
    if (source == GT_SOURCE_PACK && gameTextPackHasMovies()) return REGIONAL_PACK_SUBTITLES;
    if (source == GT_SOURCE_OTHER && regionalCaptionsAvailable()) return !strcmp(OTHER_REGION, "JP") ? 2 : 1;
    if (source == GT_SOURCE_DISC && followingDisc() && regionalCaptionsAvailable()) return 2;
    return 0;
}

static int stageLanguage(int source, const char* pack) {
    if (source < GT_SOURCE_DISC || source > GT_SOURCE_PACK || (source == GT_SOURCE_PACK && (!pack || !*pack))) return 0;
    gameTextInit();
    for (int c = 0; c < GT_CATEGORIES; c++) {
        setSource(c, source, pack);
        if (gameTextHasPictures(c)) setPictures(c, source != GT_SOURCE_DISC);
    }
    updateOn();
    /* The movies follow the language again: a translation's own movies when
     * its images subtitled them (cd/movievideo.h MOVIE_VIDEO_LANGUAGE). */
    if (movieVideoStageMode) movieVideoStageMode(0);
    regionalStageSubtitles(languageTrack(source));
    return 1;
}

void gameTextSetLanguage(int source, const char* pack) {
    if (stageLanguage(source, pack)) settingsSave();
}

/* The choices a translation's discs replaced (disc_language_saved): the game text's source and pack, the subtitle
 * track and the caption language, as "source|track|caption|pack". The source is -1 for a custom combination, so
 * disc_language_choices keeps each choice: "source:pack" of every category (no pack but for GT_SOURCE_PACK), the
 * battle's and the menus' pictures (0, 1) and the movies' video (MOVIE_VIDEO_*), with a '/' between them, which no
 * pack's id has. */
static void followSave(void) {
    char saved[160];
    snprintf(saved, sizeof saved, "%d|%d|%s|%s", gameTextLanguage(), regionalSubtitlesEnabled(),
             regionalCaptionLanguage(), gameTextPack(GT_DIALOGUE));
    settingsSet("disc_language_saved", saved);
    char choices[GT_CATEGORIES * (sizeof cfg.pack[0] + 2) + 8]; /* four of the longest ids */
    size_t n = 0;
    for (int c = 0; c < GT_CATEGORIES; c++)
        n += (size_t)snprintf(choices + n, sizeof choices - n, "%d:%s/", cfg.source[c], cfg.pack[c]);
    snprintf(choices + n, sizeof choices - n, "%d/%d/%d", cfg.pictures[GT_BATTLE], cfg.pictures[GT_MENUS],
             movieVideoMode ? movieVideoMode() : MOVIE_VIDEO_LANGUAGE);
    settingsSet("disc_language_choices", choices);
}

/* Each choice of disc_language_choices again; none of them when it is missing (an earlier version saved) or is not as
 * followSave writes it. */
static void followRestoreChoices(void) {
    const char* at = settingsGet("disc_language_choices");
    int source[GT_CATEGORIES], battle, menus, video, end;
    char pack[GT_CATEGORIES][sizeof cfg.pack[0]];
    if (at == NULL) return;
    for (int c = 0; c < GT_CATEGORIES; c++) {
        if (at[0] < '0' + GT_SOURCE_DISC || at[0] > '0' + GT_SOURCE_PACK || at[1] != ':') return;
        source[c] = at[0] - '0';
        at += 2;
        size_t n = strcspn(at, "/");
        if (at[n] == '\0' || n >= sizeof pack[c] || (n > 0) != (source[c] == GT_SOURCE_PACK)) return;
        memcpy(pack[c], at, n);
        pack[c][n] = '\0';
        at += n + 1;
    }
    if (sscanf(at, "%1d/%1d/%1d%n", &battle, &menus, &video, &end) != 3 || at[end] != '\0' || battle > 1 ||
        menus > 1 || video > MOVIE_VIDEO_IMAGE)
        return;
    for (int c = 0; c < GT_CATEGORIES; c++) setSource(c, source[c], pack[c]);
    setPictures(GT_BATTLE, battle);
    setPictures(GT_MENUS, menus);
    updateOn();
    if (movieVideoStageMode) movieVideoStageMode(video);
}

static void followRestore(void) {
    const char* saved = settingsGet("disc_language_saved");
    int source = -1, track = 0;
    char caption[16] = "auto", pack[80] = "";
    if (saved == NULL || sscanf(saved, "%d|%d|%15[^|]|%79[^\n]", &source, &track, caption, pack) < 3) return;
    if (source >= GT_SOURCE_DISC) stageLanguage(source, pack);
    regionalStageCaptionLanguage(caption);
    regionalStageSubtitles(track);
}

void gameTextFollowDisc(const char* name, const char* language) {
    gameTextInit();
    settingsDescribe("disc_language", "disc_language: the translation whose discs the game text and subtitles last "
                                      "followed (set when they start the game; cleared when other discs do)");
    settingsDescribe("disc_language_saved", "disc_language_saved: the choices before it, given back after it");
    settingsDescribe("disc_language_choices", "disc_language_choices: each text category's source, the pictures with "
                                              "text and the movies' video before it, given back after it");
    char applied[80];
    snprintf(applied, sizeof applied, "%s", settingsGet("disc_language") ? settingsGet("disc_language") : "");
    int was = applied[0] != '\0';
    if (name != NULL && name[0] && language != NULL && language[0]) {
        if (was && !strcmp(applied, name)) return; /* followed already: the player's later choices stay */
        if (!was) followSave();
        stageLanguage(GT_SOURCE_DISC, NULL);
        /* Captions in its language (the Japanese script's, the track translated) wherever its movies have no
         * subtitles of their own (cd/regional.c regionalSubtitle) */
        if (regionalCaptionsAvailable()) {
            regionalStageCaptionLanguage(language);
            regionalStageSubtitles(2);
        }
        settingsSet("disc_language", name);
        settingsSave();
        fprintf(stderr, "gametext: %s: the game's text from the disc, movie captions in its language (%s)\n", name,
                language);
    } else if (was) {
        settingsSet("disc_language", ""); /* the release's own text again (languageTrack) */
        followRestore();
        followRestoreChoices(); /* last: gameTextSetLanguage above sets them all */
        settingsSet("disc_language_saved", "");
        settingsSet("disc_language_choices", "");
        settingsSave();
        fprintf(stderr, "gametext: the text and subtitle choices from before %s again\n", applied);
    }
}

int gameTextWholeSource(void) {
    gameTextInit();
    int source = cfg.source[GT_DIALOGUE];
    for (int c = 0; c < GT_CATEGORIES; c++) {
        if (cfg.source[c] != source || strcmp(cfg.pack[c], cfg.pack[GT_DIALOGUE])) return -1;
        if (source != GT_SOURCE_DISC && gameTextHasPictures(c) && !cfg.pictures[c]) return -1;
    }
    return source;
}

int gameTextLanguage(void) {
    int source = gameTextWholeSource();
    return source >= 0 && regionalSubtitlesEnabled() == languageTrack(source) ? source : -1;
}

/* A second press must also work after a restart. Once two categories have
 * the same source we cannot tell which followed dialogue. Remember that
 * mask (zero for the whole language), and the choices the language row
 * resets. Ignore this record after a change of the player's own. */
static const char* const swapKeys[] = {
    "text_dialogue", "text_battle", "text_menus", "text_names",
    "text_battle_pictures", "text_menus_pictures", "movie_video", "cutscene_subtitles", "cutscene_sound_captions",
};

static unsigned long long swapStamp(void) {
    uint64_t h = FNV_START;
    for (size_t i = 0; i <= SDL_arraysize(swapKeys); i++) {
        const char* v = settingsGet(i == SDL_arraysize(swapKeys) ? "text_second" : swapKeys[i]);
        h = v ? fnv(h, v, strlen(v) + 1) : fnv(h, "\xff", 1);
    }
    return h;
}

static int fixedSetting(const char* key) {
    return settingsPinned(key) || settingsOverride(key) != NULL;
}

typedef struct {
    unsigned mask, absent;
    int battle, menus, video, track;
} SwapRecord;

static int readSwapRecord(SwapRecord* r) {
    const char* saved = settingsGet("text_swap_return");
    unsigned long long stamp;
    int end;
    return saved && sscanf(saved, "%16llx/%1x/%3x/%1d%1d%1d%1d%n", &stamp, &r->mask, &r->absent,
                           &r->battle, &r->menus, &r->video, &r->track, &end) == 7 && !saved[end] &&
           stamp == swapStamp() && r->battle <= 1 && r->menus <= 1 && r->video <= MOVIE_VIDEO_IMAGE && r->track <= 5;
}

void gameTextDialogueSources(char primary[80], char alternate[80]) {
    gameTextInit();
    const char* second = settingsGet("text_second");
    if (!second || sourceSetting(second) < 0 || gameTextSourceIs(GT_DIALOGUE, second) || strlen(second) >= 80)
        second = "";
    /* A valid return record means the original dialogue is now in
     * text_second. An explicit change in the menu invalidates the stamp. */
    SwapRecord record;
    int swapped = *second && readSwapRecord(&record);
    sourceValue(swapped ? alternate : primary, cfg.source[GT_DIALOGUE], cfg.pack[GT_DIALOGUE]);
    strcpy(swapped ? primary : alternate, second);
}

int gameTextSwapLanguage(const char* second) {
    int source = sourceSetting(second);
    if (!second || !*second || source < 0 || gameTextSourceIs(GT_DIALOGUE, second)) return 0;
    if (fixedSetting("text_second") || fixedSetting("text_swap_return")) return 0;
    int language = gameTextLanguage();
    char before[80], pack[sizeof cfg.pack[0]];
    sourceValue(before, cfg.source[GT_DIALOGUE], cfg.pack[GT_DIALOGUE]);
    /* Setting text_second releases its old value. */
    if (SDL_strlcpy(pack, source == GT_SOURCE_PACK ? second + 5 : "", sizeof pack) >= sizeof pack) return 0;
    unsigned matching = 0;
    for (int c = 0; c < GT_CATEGORIES; c++)
        if (gameTextSourceIs(c, before)) matching |= 1u << c;

    SwapRecord record;
    unsigned mask, absent;
    int battle, menus, video, track;
    int back = readSwapRecord(&record) &&
               (record.mask ? (record.mask & 1) && !(record.mask & ~matching) : language >= 0);
    if (back) {
        mask = record.mask;
        absent = record.absent;
        battle = record.battle;
        menus = record.menus;
        video = record.video;
        track = record.track;
    } else {
        mask = language < 0 ? matching : 0;
        absent = 0;
        battle = cfg.pictures[GT_BATTLE];
        menus = cfg.pictures[GT_MENUS];
        video = movieVideoMode ? movieVideoMode() : MOVIE_VIDEO_LANGUAGE;
        track = settingsInt("cutscene_subtitles", 0);
        if (track < 0 || track > 5) track = 0;
    }
    /* Check the whole change before setting even one key. Custom leaves
     * pictures and movies alone. A legacy subtitle track can set the sound
     * captions too (regionalSetSubtitles). */
    for (unsigned i = 0; i < SDL_arraysize(swapKeys); i++) {
        if (mask && !(mask & (1u << i))) continue;
        if (fixedSetting(swapKeys[i])) return 0;
        if (!back && !settingsGet(swapKeys[i])) absent |= 1u << i;
    }

    settingsSet("text_second", before);
    if (mask) {
        for (int c = 0; c < GT_CATEGORIES; c++)
            if (mask & (1u << c)) setSource(c, source, pack);
        updateOn();
    } else {
        stageLanguage(source, pack);
        if (back) {
            setPictures(GT_BATTLE, battle);
            setPictures(GT_MENUS, menus);
            if (movieVideoStageMode && video != MOVIE_VIDEO_LANGUAGE) movieVideoStageMode(video);
            settingsSetInt("cutscene_subtitles", track);
        }
    }
    if (back) {
        for (unsigned i = 0; i < SDL_arraysize(swapKeys); i++)
            if ((absent & (1u << i)) && (!mask || (mask & (1u << i)))) settingsUnset(swapKeys[i]);
        settingsUnset("text_swap_return");
    } else {
        char record[64];
        snprintf(record, sizeof record, "%016llx/%x/%x/%d%d%d%d", swapStamp(), mask, absent, battle, menus, video, track);
        settingsSet("text_swap_return", record);
    }
    settingsSave();
    return 1;
}

unsigned gtGeneration(void) {
    return cfg.generation;
}

void gameTextCounts(int c, int* given, int* kept) {
    *given = c >= 0 && c < GT_CATEGORIES ? cfg.given[c] : 0;
    *kept = c >= 0 && c < GT_CATEGORIES ? cfg.kept[c] : 0;
}

/* ---- images ----------------------------------------------------------------------------- */

static struct {
    GtImage* image[2];
    int tried[2];
    char why[2][300];
} retail, sources[2]; /* SRC_OTHER, SRC_IMAGE */

static void forgetSource(int src);

/* The sources that are images: the other release's discs, a text image (a
 * translation patch applied to the player's own image). */
enum { SRC_OTHER, SRC_IMAGE, SRC_DISC, SRC_COUNT };
#define other sources[SRC_OTHER]

/* What releaseImage found out of the images that are open. */
static struct {
    GtImage* image; /* NULL: an empty row */
    char region[3];
    int is;
} releaseSeen[8];

/* Close an image that was kept: the next one opened may get its address, so its rows go too. NULL is allowed. */
static void closeKeptImage(GtImage* im) {
    for (int i = 0; i < 8; i++) if (releaseSeen[i].image == im) releaseSeen[i].image = NULL;
    gtImageClose(im);
}

static int currentDisc(void) {
    int d = cdBootDiscNumber();
    return d == 1 || d == 2 ? d : 1;
}

/* The running release's disc `d`: the image in the drive or its pair (again when none was found and the drive's images
 * changed: F1 may ask before the game has its discs). */
static GtImage* retailImage(int d) {
    static char triedPaths[2][2][1024];
    if (d < 1 || d > 2) return NULL;
    for (int which = 0; which < 2 && retail.tried[d - 1] && retail.image[d - 1] == NULL; which++) {
        const char* p = cdSwapPath(which);
        if (strcmp(p ? p : "", triedPaths[d - 1][which])) retail.tried[d - 1] = 0;
    }
    if (!retail.tried[d - 1]) {
        retail.tried[d - 1] = 1;
        for (int which = 0; which < 2; which++) {
            const char* p = cdSwapPath(which);
            snprintf(triedPaths[d - 1][which], sizeof triedPaths[d - 1][which], "%s", p ? p : "");
        }
        for (int which = 0; which < 2 && retail.image[d - 1] == NULL; which++) {
            const char* p = cdSwapPath(which);
            GtImage* im = p && p[0] ? gtImageOpen(p, retail.why[d - 1], sizeof(retail.why[d - 1])) : NULL;
            if (im != NULL && gtImageDisc(im) == d) retail.image[d - 1] = im;
            else gtImageClose(im);
        }
    }
    return retail.image[d - 1];
}

/* The other release's disc `d`: text_other_disc<d>, the Japanese discs of
 * F1 > Audio (the US build), or one beside the game's. */
static GtImage* otherImage(int d) {
    if (d < 1 || d > 2) return NULL;
    if (!other.tried[d - 1]) {
        other.tried[d - 1] = 1;
        char key[32], path[4096] = "";
        snprintf(key, sizeof(key), "text_other_disc%d", d);
        const char* set = settingsGet(key);
        if (set != NULL && set[0] != '\0') snprintf(path, sizeof(path), "%s", set);
#ifndef VERSION_JP
        if (path[0] == '\0' && regionalSourcePath(d) != NULL) snprintf(path, sizeof(path), "%s", regionalSourcePath(d));
#endif
        GtImage* im = path[0] ? gtImageOpen(path, other.why[d - 1], sizeof(other.why[d - 1])) : NULL;
        if (im != NULL && (strcmp(gtImageRegion(im), OTHER_REGION) || gtImageDisc(im) != d)) {
            snprintf(other.why[d - 1], sizeof(other.why[d - 1]), "%s is %s Disc %d, not %s Disc %d", path,
                     gtImageRegion(im), gtImageDisc(im), OTHER_REGION, d);
            gtImageClose(im);
            im = NULL;
        }
        if (im == NULL && cdFindImageBeside(cdSwapPath(0), OTHER_REGION, d, path, sizeof(path))) {
            im = gtImageOpen(path, other.why[d - 1], sizeof(other.why[d - 1]));
        }
        if (im == NULL && other.why[d - 1][0] == '\0') {
            snprintf(other.why[d - 1], sizeof(other.why[d - 1]), "No %s Disc %d image (text_other_disc%d)",
                     OTHER_REGION, d, d);
        }
        if (im != NULL) fprintf(stderr, "gametext: %s Disc %d text from %s\n", OTHER_REGION, d, gtImagePath(im));
        other.image[d - 1] = im;
    }
    return other.image[d - 1];
}

/* The text image for disc `d` (text_image<d>): any Xenogears image with that
 * disc's structure, a translation patch's on the player's own image most
 * likely. It is read as the other release's is, never booted: the game, its
 * modules and its scripts stay the verified image's; only its text tables
 * (and its font, for their glyphs) are read, each text checked. */
static GtImage* textImage(int d) {
    if (d < 1 || d > 2) return NULL;
    GtImage** slot = &sources[SRC_IMAGE].image[d - 1];
    char* why = sources[SRC_IMAGE].why[d - 1];
    size_t whySize = sizeof(sources[SRC_IMAGE].why[d - 1]);
    if (!sources[SRC_IMAGE].tried[d - 1]) {
        sources[SRC_IMAGE].tried[d - 1] = 1;
        char key[32];
        snprintf(key, sizeof(key), "text_image%d", d);
        const char* path = settingsGet(key);
        GtImage* im = path && path[0] ? gtImageOpen(path, why, whySize) : NULL;
        if (im != NULL && gtImageDisc(im) != d) {
            snprintf(why, whySize, "%s is Disc %d, not Disc %d", path, gtImageDisc(im), d);
            gtImageClose(im);
            im = NULL;
        }
        if (im == NULL && why[0] == '\0') snprintf(why, whySize, "No text image for Disc %d (text_image%d)", d, d);
        if (im != NULL) fprintf(stderr, "gametext: Disc %d text image %s (%s)\n", d, gtImagePath(im), gtImageRegion(im));
        else if (path && path[0]) fprintf(stderr, "gametext: Disc %d text image %s not read: %s\n", d, path, why);
        *slot = im;
    }
    return *slot;
}

static GtImage* sourceImage(int src, int d) {
    if (src == SRC_DISC) return retailImage(d);
    return src == SRC_IMAGE ? textImage(d) : otherImage(d);
}

/* The two discs in use as last seen: whole paths, as long as cd/swap.c keeps them. */
typedef struct {
    char path[2][4096];
} DiscsSeen;

/* Whether the discs in use are others than `seen` has, which then has these. The same two in the other order, a disc
 * swap, are no change. */
static int discsChanged(DiscsSeen* seen) {
    const char* now[2] = {cdSwapPath(0), cdSwapPath(1)};
    for (int i = 0; i < 2; i++) if (now[i] == NULL) now[i] = "";
    for (int i = 0; i < 2; i++) {
        if (!strcmp(now[0], seen->path[i]) && !strcmp(now[1], seen->path[1 - i])) return 0;
    }
    for (int i = 0; i < 2; i++) snprintf(seen->path[i], sizeof seen->path[i], "%s", now[i]);
    return 1;
}

/* What was read with the other release's discs there or not: read again when next asked for. */
static void forgetOtherDiscs(void) {
    cfg.generation++;
    forgetSource(SRC_OTHER);
    gtNamesForget(); /* every release's spellings */
}

/* Other discs in use since the last call (F1 may ask before the game has its discs, and sets the second one): the
 * other release's not found beside the old ones are looked for again; an open one stays. Before a text is looked up,
 * never while spellings are read (gametext_names.c readRelease): it forgets what is being read. */
static void noticeDiscs(void) {
    static DiscsSeen seen;
    if (!discsChanged(&seen)) return;
    for (int i = 0; i < 2; i++) if (other.image[i] == NULL) other.tried[i] = 0;
    forgetOtherDiscs();
}

/* Probe again when opening the selector. Refresh derived tables only if
 * an image appeared or disappeared since the last use. */
int gameTextOtherDiscs(void) {
    int mask = 0, changed = 0;
    for (int i = 0; i < 2; i++) {
        GtImage* old = other.image[i];
        int wasOpen = old != NULL, previouslyTried = other.tried[i];
        CdImageInfo info;
        char why[128];
        if (old && (!cdVerifyImage(gtImagePath(old), &info, why, sizeof(why)) ||
                    info.disc != i + 1 || strcmp(info.region, OTHER_REGION))) {
            closeKeptImage(old);
            other.image[i] = NULL;
            changed = 1;
        }
        if (!other.image[i]) other.tried[i] = 0;
        if (otherImage(i + 1)) {
            mask |= 1 << i;
            if (previouslyTried && !wasOpen) changed = 1;
        }
    }
    if (changed) forgetOtherDiscs();
    return mask;
}

int gtCurrentDisc(void) {
    return currentDisc();
}

GtImage* gtRetailImage(int d) {
    return retailImage(d);
}

GtImage* gtCategoryImage(int c, int d) {
    if (c < 0 || c >= GT_CATEGORIES) return NULL;
    if (cfg.source[c] == GT_SOURCE_OTHER) return otherImage(d);
    if (cfg.source[c] == GT_SOURCE_IMAGE) return textImage(d);
    return NULL;
}

/* F1 or a test changed text_image<d>: read it again. */
void gameTextImageChanged(void) {
    cfg.generation++;
    for (int d = 0; d < 2; d++) {
        /* Tables and glyphs shown by the game own copies of their bytes. */
        closeKeptImage(sources[SRC_IMAGE].image[d]);
        sources[SRC_IMAGE].image[d] = NULL;
        sources[SRC_IMAGE].tried[d] = 0;
        sources[SRC_IMAGE].why[d][0] = '\0';
    }
    forgetSource(SRC_IMAGE);
}

/* ---- the source's fonts ------------------------------------------------------------------ */

static struct {
    uint8_t* runningData; /* the running release's 01/06, from its image */
    int runningSize, runningTried;
    GtFont running;
    struct {
        GtImage* image; /* the disc that supplied this font */
        uint8_t* data; /* the source's 01/06 */
        int size, tried;
        uint64_t fingerprint;
        GtFont font;
        int16_t* equiv; /* its glyphs in the running font */
    } src[SRC_COUNT];
} fonts;

/* gtFontUnpackJ2c changes only the lead-page offset (+6) in the header.
 * The game keeps the packed glyphs, while gtImageFont returns 22-byte glyphs. */
static int sameFontHeader(const GtImage* image, const u8* game, const uint8_t* disc, int size) {
    if (disc == NULL || size < 14) return 0;
    if (!memcmp(game, disc, 14)) return 1;
    if (!gtImageJ2cChinese(image) || memcmp(game, disc, 6) || memcmp(game + 8, disc + 8, 6)) return 0;
    int lead = rd16(game + 4), first = rd16(game + 12);
    return pcFontPacked(lead, rd16(game + 6), first) && rd16(disc + 6) == (lead - first) * 22;
}

/* The font the game prints with: its own disc's (read from the image, which
 * gives its size; the game's copy in memory must be the same). Decided once,
 * when the game has its font: NULL before (a menu opened before it starts). */
static const GtFont* runningFont(void) {
    if (!fonts.runningTried) {
        const u8* game = getFontData();
        if (game == NULL) return NULL;
        fonts.runningTried = 1;
        GtImage* r = retailImage(currentDisc());
        fonts.runningData = r ? gtImageFont(r, &fonts.runningSize) : NULL;
        if (!sameFontHeader(r, game, fonts.runningData, fonts.runningSize) ||
            !gtFontParse(fonts.runningData, fonts.runningSize, &fonts.running)) {
            fprintf(stderr, "gametext: the game's font is not its disc's: no text from elsewhere\n");
            free(fonts.runningData);
            fonts.runningData = NULL;
        }
    }
    return fonts.runningData != NULL ? &fonts.running : NULL;
}

static int sourceBank(int src) {
    return src == SRC_DISC ? GT_BANK_PACK + GT_CATEGORIES : src == SRC_IMAGE ? GT_BANK_IMAGE : GT_BANK_OTHER;
}

static void forgetFont(int src) {
    gtBankSetFont(sourceBank(src), NULL);
    free(fonts.src[src].data);
    free(fonts.src[src].equiv);
    memset(&fonts.src[src], 0, sizeof(fonts.src[src]));
}

/* The two images may have different fonts. Keep the tables across disc
 * changes, but decode each with the font from the image it came from. */
static int sourceFontReady(int src, GtImage* im) {
    const GtFont* to = runningFont();
    if (to == NULL) return 0;
    if (im == NULL) {
        im = sourceImage(src, currentDisc());
        if (im == NULL) im = sourceImage(src, 3 - currentDisc());
    }
    if (fonts.src[src].tried && fonts.src[src].image != im) forgetFont(src);
    if (!fonts.src[src].tried) {
        fonts.src[src].tried = 1;
        fonts.src[src].image = im;
        fonts.src[src].data = im ? gtImageFont(im, &fonts.src[src].size) : NULL;
        if (fonts.src[src].data == NULL || !gtFontParse(fonts.src[src].data, fonts.src[src].size, &fonts.src[src].font)) {
            free(fonts.src[src].data);
            fonts.src[src].data = NULL;
            return 0;
        }
        gtImageFontWidths(im, &fonts.src[src].font);
        fonts.src[src].fingerprint = fnv(FNV_START, fonts.src[src].data, (size_t)fonts.src[src].size);
        gtBankSetFont(sourceBank(src), &fonts.src[src].font);
    }
    if (fonts.src[src].data == NULL) return 0;
    if (fonts.src[src].equiv == NULL) fonts.src[src].equiv = gtFontEquivalents(&fonts.src[src].font, to);
    return fonts.src[src].equiv != NULL;
}
static int otherFontReady(void) {
    return sourceFontReady(SRC_OTHER, NULL);
}

/* ---- tables of a source: their texts in the running font --------------------------------- */

typedef struct {
    int src;       /* whose font its codes are */
    GtImage* image;
    uint8_t* blob; /* the source's table (owned) */
    int size;
    GtTable table;
    uint64_t id;    /* the arena's key for its entries (its source and bytes) */
    const uint8_t* wh; /* a field's window sizes (in blob), else NULL */
    GtLayout layout;
} SourceTable;

static int logOn = -1; /* XG_TEXT_LOG: each table asked about, each text made */

/* ---- the texts the game is given (a save state keeps them) ------------------------------- */

/* Every text given to the game is here: the game keeps pointers to them (its
 * windows' queues, its tables), so they sit at fixed addresses a save state
 * restores (system/savestate.h; gametextStateIo), in this run or the next.
 * Entries by key (where the text came from); a text that did not check out
 * is an entry of no bytes (the disc's is used). Kept for the run: a window
 * may still show a text after the source changed. */
#define ARENA_BYTES (16u << 20)
#define ARENA_END 16u /* the last bytes stay 0: a state's text that has no end code still ends in the arena */
#define ARENA_TEXTS (1u << 17)
typedef struct {
    uint64_t key;
    uint32_t at, length;            /* length 0: the disc's text */
    uint8_t proportional, spacing, space, wrap;
} ArenaText;
static uint8_t arenaBytes[ARENA_BYTES]; /* (stateconvert.c knows it by this name: a window's pointers into it) */
static ArenaText arenaTexts[ARENA_TEXTS];
static uint32_t arenaUsed, arenaCount;
static uint32_t arenaHash[ARENA_TEXTS * 2]; /* index + 1 by key (rebuilt after a load) */
static int arenaFull;

static void arenaHashAdd(uint32_t i) {
    uint32_t h = (uint32_t)(arenaTexts[i].key ^ arenaTexts[i].key >> 32) & (ARENA_TEXTS * 2 - 1);
    while (arenaHash[h] != 0) {
        if (arenaTexts[arenaHash[h] - 1].key == arenaTexts[i].key) return;
        h = (h + 1) & (ARENA_TEXTS * 2 - 1);
    }
    arenaHash[h] = i + 1;
}

/* The entry for key: its text, KEPT_TEXT for one of no bytes, NULL none yet. */
#define KEPT_TEXT ((u8*)1)
static u8* arenaFind(uint64_t key) {
    uint32_t h = (uint32_t)(key ^ key >> 32) & (ARENA_TEXTS * 2 - 1);
    for (; arenaHash[h] != 0; h = (h + 1) & (ARENA_TEXTS * 2 - 1)) {
        const ArenaText* t = &arenaTexts[arenaHash[h] - 1];
        if (t->key == key) return t->length ? arenaBytes + t->at : KEPT_TEXT;
    }
    return NULL;
}

/* Add the text (n bytes; 0: the disc's): its place, KEPT_TEXT for none. */
static u8* arenaAdd(uint64_t key, const uint8_t* text, int n, const GtLayout* layout) {
    if (arenaCount >= ARENA_TEXTS || arenaUsed + (uint32_t)(n > 0 ? n : 0) > ARENA_BYTES - ARENA_END) {
        if (!arenaFull) fprintf(stderr, "gametext: %u texts, %u bytes: no room for more (the disc's text)\n",
                                arenaCount, arenaUsed);
        arenaFull = 1;
        return KEPT_TEXT;
    }
    ArenaText* t = &arenaTexts[arenaCount];
    memset(t, 0, sizeof(*t));
    t->key = key;
    t->at = arenaUsed;
    t->length = n > 0 ? (uint32_t)n : 0;
    if (n > 0) memcpy(arenaBytes + arenaUsed, text, (size_t)n);
    arenaUsed += t->length;
    if (n > 0 && layout != NULL && layout->proportional) {
        t->proportional = 1;
        t->spacing = (uint8_t)layout->spacing;
        t->space = (uint8_t)layout->space;
        pcGameTextProportionalOn = 1;
    }
    if (n > 0 && layout != NULL && layout->windows == GT_WINDOWS_GROW) {
        t->wrap = 1;
        pcGameTextWrapOn = 1;
    }
    arenaHashAdd(arenaCount++);
    return t->length ? arenaBytes + t->at : KEPT_TEXT;
}

/* The entry holding the text at p (the game's pointer may be inside one). */
static const ArenaText* arenaAt(const u8* p) {
    if (p < arenaBytes || p >= arenaBytes + arenaUsed) return NULL;
    uint32_t off = (uint32_t)(p - arenaBytes);
    int lo = 0, hi = (int)arenaCount - 1, found = -1;
    while (lo <= hi) { /* the last entry starting at or before p (they are in order) */
        int mid = (lo + hi) / 2;
        if (arenaTexts[mid].at <= off) {
            found = mid;
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    while (found >= 0 && arenaTexts[found].length == 0) found--; /* an empty entry shares its place */
    return found >= 0 && off < arenaTexts[found].at + arenaTexts[found].length ? &arenaTexts[found] : NULL;
}

/* A finished text (n bytes with its end code; 0: none) does not check out when the printer would read past what there
 * is: a string of a bank the game does not have (0F 03 b i; the banks' pointers would be read past the last one), or a
 * last code that takes the end code too (0F 0B's operand is the next code as well, and an 0F or a glyph's lead there
 * takes the bytes after it). Returns n, 0 for such a text, or -1 when it names a bank and no bundle of them is loaded:
 * the disc's text for now, nothing to remember. It steps as updateDialogTextImage does, for a glyph's second byte can
 * be 0F too. The entry i is not judged: not every bank is a table of texts. */
static int checkCodes(const GtFont* f, const uint8_t* s, int n) {
    const u32* bundle = getTextBundle(); /* u32 count, then each bank's offset */
    int result = n, len;
    for (int at = 0; at < n; at += len) {
        u16 units;
        if (s[at] == 0) return result;
        if (at + 1 == n) break; /* no end code */
        if (s[at] == 0x0F) {
            len = gtEscapeLength(s[at + 1]);
            if (len == 0) return result; /* the printer never gets past it */
            if (s[at + 1] != 3 || at + len >= n) continue;
            if (bundle == NULL) result = -1; /* unless its end code is taken further on */
            else if (s[at + 2] >= bundle[0]) return 0;
        } else if (at + 2 < n && pcGameTextGlyph(s + at, &units) != NULL) {
            len = 3;
        } else {
            gtFontDecode(f, s + at, &len); /* its length even where the font has no such glyph */
        }
    }
    return 0; /* the end code was taken */
}

static void sourceTableSet(SourceTable* s, int src, GtImage* image, uint8_t* blob, int size, int fieldWindow) {
    s->src = src;
    s->image = image;
    s->blob = blob;
    s->size = size;
    if (blob == NULL || !gtImageTableParse(image, blob, size, &s->table)) {
        s->table.count = 0;
        return;
    }
    s->id = fnv(fnv(FNV_START, "source", 6), &src, sizeof(src));
    s->id = fnv(s->id, blob, (size_t)size);
    if (gtImageAtelierFrench(image)) {
        s->layout = (GtLayout){1, fieldWindow ? GT_WINDOWS_GROW : GT_WINDOWS_NATIVE, 2, 4};
        s->id = fnv(s->id, &s->layout, sizeof(s->layout));
    } else if ((gtImageJ2cChinese(image) || gtImageMegeraRussian(image)) && fieldWindow) {
        /* Its scripts size the windows for its lines, and the running release's scripts stay: a field window grows
         * to the line, printed in the game's own fixed widths (737's Disc 2 opening narration needs it). */
        s->layout = (GtLayout){0, GT_WINDOWS_GROW, 0, 0};
        s->id = fnv(s->id, &s->layout, sizeof(s->layout));
    }
}

static uint64_t sourceKey; /* the last one's: it names the table and the line (a pack's text and the names' only the words) */

static u8* sourceText(SourceTable* s, int index, int category) {
    if (index < 0 || index >= s->table.count) {
        if (category >= 0) cfg.kept[category]++;
        return NULL;
    }
    int k = s->src;
    if (!sourceFontReady(k, s->image)) {
        if (category >= 0) cfg.kept[category]++;
        return NULL;
    }
    /* Two patched images can share the text codes but draw different letters. */
    uint64_t key = fnv(s->id, &fonts.src[k].fingerprint, sizeof(fonts.src[k].fingerprint));
    key = fnv(key, &index, sizeof(index));
    sourceKey = key;
    u8* text = arenaFind(key);
    if (text == NULL) {
        int length;
        const uint8_t* src = gtTableEntry(&s->table, index, &length);
        uint8_t buf[4096];
        int n = src ? gtTranscode(src, length, &fonts.src[k].font, fonts.src[k].equiv,
                                  sourceBank(k), &fonts.running, buf, sizeof(buf))
                    : 0;
        n = checkCodes(&fonts.running, buf, n);
        text = n >= 0 ? arenaAdd(key, buf, n, &s->layout) : KEPT_TEXT; /* -1: made once the banks are loaded */
        if (logOn > 0) {
            fprintf(stderr, "gametext: entry %d: %d bytes ->", index, n);
            for (int k = 0; k < n && k < 48; k++) fprintf(stderr, " %02x", buf[k]);
            fprintf(stderr, "\n");
        }
    }
    if (text == KEPT_TEXT) {
        if (category >= 0) cfg.kept[category]++;
        return NULL;
    }
    if (category >= 0) cfg.given[category]++;
    return text;
}

/* ---- the fields ------------------------------------------------------------------------- */

typedef struct {
    int disc, field;
    int known;          /* 1: the retail field has dialogue (its fingerprint checks the game's table) */
    uint64_t retail;
    int state[SRC_COUNT];          /* per source: 0 not looked at, 1 fits, -1 no table, -2 scripts differ */
    SourceTable source[SRC_COUNT]; /* the sources' section 7 */
} FieldText;

static FieldText* fields;
static int fieldCount, fieldCap;

/* The dialogue ops' texts in the order the script reaches them (the field
 * VM: D2, D3, 03, F5 take the text at +1, D4 and FC at +2). */
static int dialogueOps(const uint8_t* section5, int size, int* out, int cap) {
    if (section5 == NULL || size < 0x84) return -1;
    uint32_t actors = section5[0x80] | section5[0x81] << 8 | section5[0x82] << 16 | (uint32_t)section5[0x83] << 24;
    uint32_t at = 0x84 + actors * 64;
    if (actors == 0 || actors > 256 || at >= (uint32_t)size) return -1;
    XgFieldScript s;
    s.actors = (int)actors;
    s.codeSize = size - (int)at;
    s.code = (uint8_t*)section5 + at;
    s.routines = malloc(sizeof(*s.routines) * actors);
    if (s.routines == NULL) return -1;
    for (uint32_t a = 0; a < actors; a++)
        for (int k = 0; k < 32; k++) s.routines[a][k] = rd16(section5 + 0x84 + a * 64 + k * 2);
    uint8_t* marks = xgFieldScriptWalk(&s);
    free(s.routines);
    if (marks == NULL) return -1;
    int n = 0;
    for (int pc = 0; pc < s.codeSize; pc++) {
        if (marks[pc] == 0) continue;
        int op = s.code[pc], arg = op == 0xD2 || op == 0xD3 || op == 0x03 || op == 0xF5 ? 1
                                   : op == 0xD4 || op == 0xFC                            ? 2
                                                                                          : 0;
        if (arg && marks[pc] >= arg + 2 && n < cap) {
            out[n++] = (op << 16) | rd16(s.code + pc + arg);
        }
    }
    free(marks);
    return n;
}

/* A source's dialogue fits this field's scripts: the same scripts, or
 * scripts that open the same texts in the same order (measured, US and JP:
 * 920 of the two discs' 935 fields). */
int gtSameDialogue(GtImage* a, GtImage* b, int field) {
    int na, nb;
    uint8_t* sa = gtFieldSection(a, field, 5, &na);
    uint8_t* sb = gtFieldSection(b, field, 5, &nb);
    int same = sa != NULL && sb != NULL && na == nb && !memcmp(sa, sb, (size_t)na);
    if (!same && sa != NULL && sb != NULL) {
        static int oa[4096], ob[4096];
        int ca = dialogueOps(sa, na, oa, 4096), cb = dialogueOps(sb, nb, ob, 4096);
        same = ca > 0 && ca == cb && !memcmp(oa, ob, sizeof(int) * (size_t)ca);
    }
    free(sa);
    free(sb);
    return same;
}

static FieldText* fieldText(int disc, int field) {
    for (int i = 0; i < fieldCount; i++) {
        if (fields[i].disc == disc && fields[i].field == field) return &fields[i];
    }
    if (fieldCount == fieldCap) {
        int cap = fieldCap ? fieldCap * 2 : 32;
        FieldText* grown = realloc(fields, sizeof(*fields) * (size_t)cap);
        if (grown == NULL) return NULL;
        fields = grown;
        fieldCap = cap;
    }
    FieldText* f = &fields[fieldCount++];
    memset(f, 0, sizeof(*f));
    f->disc = disc;
    f->field = field;
    GtImage* r = retailImage(disc);
    int size;
    uint8_t* blob = r ? gtFieldSection(r, field, 7, &size) : NULL;
    if (blob != NULL && size >= 6) {
        f->retail = gtFingerprint(blob, size);
        f->known = 1;
    }
    free(blob);
    return f;
}

/* A source's text for this field, when its scripts fit this release's. */
static SourceTable* fieldSource(FieldText* f, int src) {
    if (f->state[src] == 0) {
        f->state[src] = -1;
        GtImage* r = retailImage(f->disc);
        GtImage* o = sourceImage(src, f->disc);
        int size;
        uint8_t* blob = r && o ? gtFieldSection(o, f->field, 7, &size) : NULL;
        if (blob == NULL) return NULL;
        if (!gtSameDialogue(r, o, f->field)) {
            f->state[src] = -2;
            fprintf(stderr, "gametext: field %d (disc %d): the disc's dialogue (the %s's scripts differ)\n",
                    f->field, f->disc, src == SRC_OTHER ? "other release" : "text image");
            free(blob);
            return NULL;
        }
        sourceTableSet(&f->source[src], src, o, blob, size, 1);
        f->source[src].wh = gtTableWindowSizes(&f->source[src].table);
        if (f->source[src].wh != NULL) f->state[src] = 1;
    }
    return f->state[src] == 1 ? &f->source[src] : NULL;
}

/* The second language owns one pack, independently of every category. One
 * that did not load is tried again: the player may have put it back. */
static GtPack* secondPack(const char* id) {
    static char last[64];
    static GtPack* kept;
    if (strcmp(last, id) || kept == NULL) {
        gtPackFree(kept);
        kept = NULL;
        last[0] = '\0';
        if (*id && strlen(id) < sizeof last) {
            char why[300];
            strcpy(last, id);
            kept = gtPackLoad(last, why, sizeof why);
        }
    }
    return kept;
}

typedef struct {
    uint64_t fingerprint;
    GtKey key;
    int category;
    int disc;
    int entries;            /* the running release's table's */
    SourceTable* source[SRC_COUNT]; /* per source; NULL until first asked */
    int tried[SRC_COUNT];
} KnownTable;

static KnownTable* knownTable(const u8* table);
static SourceTable* knownSource(KnownTable* k, int src);
static const char* tablePackText(const GtPack* pack, const GtKey* tableKey, int disc, s32 index);

/* Each module's globals are live only on its screen. For the world map
 * take the same table as the printer, including a list in the kernel. */
static const u8* screenTable(int* table) {
    switch (pcWideGetMode()) {
    case PC_WIDE_FIELD: *table = SECOND_ROOM; return rawFieldDialogBundle;
    case PC_WIDE_BATTLE: *table = SECOND_BATTLE; return battleEventVarDialogueBundle;
    case PC_WIDE_WORLDMAP: *table = SECOND_PLACE; return pcGameTextWorldPlaces(worldmapFile1Buffer_1C);
    default: return NULL;
    }
}

/* A second reading has its own choice of source. Keep the original codes
 * and their font together, before sourceText would put them in the arena. */
SecondReason gtSecondSource(const char* source, int disc, int room, int table, int line, GtSecondSource* out) {
    int src;
    const GtPack* pack = NULL;
    if (source == NULL) return SECOND_NO_SOURCE;
    if (!strcmp(source, "disc")) src = -1;
    else if (!strcmp(source, "other")) src = SRC_OTHER;
    else if (!strcmp(source, "image")) src = SRC_IMAGE;
    else if (!strncmp(source, "pack:", 5)) {
        pack = secondPack(source + 5);
        if (!pack) return SECOND_NO_SOURCE;
        src = -1;
    } else return SECOND_NO_SOURCE;

    KnownTable* k = NULL;
    if (table != SECOND_ROOM) {
        int active;
        const u8* own = screenTable(&active);
        if (!own || active != table) return SECOND_NO_LINE;
        k = knownTable(own);
        if (!k || k->key.kind != (table == SECOND_BATTLE ? GT_KIND_BATTLE_EVENT : GT_KIND_WORLD) ||
            line < 0 || line >= k->entries) return SECOND_NO_LINE;
        disc = k->disc;
    } else if (room < 0 || room >= 730) return SECOND_NO_LINE; /* gtFieldSection's field range */

    GtImage* r = retailImage(disc);
    GtImage* im = src < 0 ? r : sourceImage(src, disc);
    if (k && !im && src >= 0) im = sourceImage(src, 3 - disc); /* as knownSource */
    if (r == NULL || im == NULL) return SECOND_NO_SOURCE;
    const GtFont* running = runningFont();
    if (running == NULL) return SECOND_BAD_LETTER;
    *out = (GtSecondSource){.image = im, .runningImage = r, .running = *running};
    gtImageFontWidths(r, &out->running);
    out->font = &out->running;
    if (pack) {
        GtImage* names = !SDL_strcasecmp(gtPackRegion(pack), OTHER_REGION) ? otherImage(disc) : NULL;
        if (k) out->packText = tablePackText(pack, &k->key, disc, line);
        else {
            if (names && !gtSameDialogue(r, names, room)) return SECOND_SCRIPTS_DIFFER;
            char key[64];
            snprintf(key, sizeof key, "field/%d/%d/%d", disc, room, line);
            if (line >= 0) out->packText = gtPackFind(pack, key, NULL, NULL);
        }
        out->pack = pack;
        if (otherFontReady()) out->otherFont = &fonts.src[SRC_OTHER].font;
        if (names && out->otherFont) {
            out->image = names;
            out->font = out->otherFont;
        }
    } else if (src < 0) {
        int size;
        uint8_t* blob = k ? gtImageTable(r, &k->key, &size) : gtFieldSection(r, room, 7, &size);
        if (!gtImageTableParse(r, blob, size, &out->table)) {
            free(blob);
            return SECOND_NO_LINE;
        }
        out->owned = blob;
    } else {
        SourceTable* s;
        if (k) {
            s = knownSource(k, src);
            if (!s || !s->table.count) return SECOND_NO_LINE;
        } else {
            FieldText* f = fieldText(disc, room);
            if (f == NULL || !f->known) return SECOND_NO_LINE;
            s = fieldSource(f, src);
            if (s == NULL) return f->state[src] == -2 ? SECOND_SCRIPTS_DIFFER : SECOND_NO_LINE;
        }
        if (!sourceFontReady(src, im)) return SECOND_BAD_LETTER;
        out->font = &fonts.src[src].font;
        out->table = s->table;
    }
    if (src == SRC_OTHER || (src == SRC_IMAGE && !strcmp(gtImageRegion(im), OTHER_REGION) && otherFontReady()))
        out->otherFont = &fonts.src[SRC_OTHER].font;
    if (out->otherFont) out->otherImage = fonts.src[SRC_OTHER].image;
    if (fonts.src[SRC_IMAGE].data) {
        out->textImage = fonts.src[SRC_IMAGE].image;
        out->textFont = &fonts.src[SRC_IMAGE].font;
    }
    return SECOND_OK;
}

/* The game's table is the current field's (the retail one's fingerprint). */
static FieldText* currentField(const u8* table) {
    if (logOn < 0) logOn = envFlagOf(SDL_getenv("XG_TEXT_LOG"));
    if (table == NULL || table != rawFieldDialogBundle) return NULL;
    FieldText* f = fieldText(currentDisc(), (int)(fieldMapNumber & 0x3FFF));
    if (f == NULL || !f->known || f->retail != gtFingerprint(table, -1)) return NULL;
    return f;
}

/* ---- packs as a source ------------------------------------------------------------------ */

static struct {
    GtPack* pack;
    char id[64];
    char why[300];
    int16_t* equiv;       /* its own font's glyphs in the running font (packFontReady) */
    const GtPack* equivFor;
    uint64_t fingerprint; /* its own font's and character map's (packFontReady) */
} packs[GT_CATEGORIES];

/* Game strings and glyphs are copied into the save-state arenas. Once no
 * category uses this pack, only the source files and lookup tables go away. */
static void releaseCategoryPack(int c) {
    GtPack* previous = packs[c].pack;
    if (previous && !strcmp(packs[c].id, cfg.pack[c])) return;
    gtBankSetFont(GT_BANK_PACK + c, NULL);
    free(packs[c].equiv);
    memset(&packs[c], 0, sizeof(packs[c]));
    for (int i = 0; i < GT_CATEGORIES; ++i) if (packs[i].pack == previous) return;
    gtPackFree(previous);
}

static GtPack* categoryPack(int c);

/* A pack's own font in the category's bank slot (GT_BANK_PACK + c) and its
 * glyphs' equivalents in the running font; 0: the pack has none. */
static int packFontReady(int c) {
    GtPack* p = categoryPack(c);
    const uint16_t* uni = NULL;
    const GtFont* own = p ? gtPackOwnFont(p, &uni) : NULL;
    const GtFont* to = runningFont();
    if (own == NULL || to == NULL) return 0;
    if (packs[c].equivFor != p) {
        free(packs[c].equiv);
        packs[c].equiv = gtFontEquivalents(own, to);
        packs[c].equivFor = p;
        packs[c].fingerprint = fnv(FNV_START, own->data, (size_t)own->size);
        packs[c].fingerprint = fnv(packs[c].fingerprint, uni, (size_t)own->count * sizeof(*uni));
        gtBankSetFont(GT_BANK_PACK + c, own);
    }
    return packs[c].equiv != NULL;
}

static GtPack* categoryPack(int c) {
    if (strcmp(packs[c].id, cfg.pack[c])) {
        releaseCategoryPack(c);
        snprintf(packs[c].id, sizeof(packs[c].id), "%s", cfg.pack[c]);
        for (int o = 0; o < GT_CATEGORIES; o++) {
            if (o != c && packs[o].pack != NULL && !strcmp(packs[o].id, cfg.pack[c])) packs[c].pack = packs[o].pack;
        }
        if (packs[c].pack == NULL) {
            packs[c].pack = gtPackLoad(cfg.pack[c], packs[c].why, sizeof(packs[c].why));
            fprintf(stderr, "gametext: pack %s: %s\n", cfg.pack[c], packs[c].why);
        } else {
            snprintf(packs[c].why, sizeof(packs[c].why), "%s", gtPackName(packs[c].pack));
        }
    }
    return packs[c].pack;
}

/* ---- the proportional print (a pack's print=proportional) -------------------------------- */

int pcGameTextProportionalOn;
int pcGameTextWrapOn;

/* The windows printing such a text: the pen, which the game's cursor (in
 * 4-pixel units) follows; a cursor the game moved (a new line, a new text)
 * puts the pen there. */
static struct {
    const void* window;
    int on, wrap, fieldWidth, wrapCursor, wrapInk, cursor, cleared, spacing, space;
    GtPen pen;
    uint32_t age;
} printing[16];
static uint32_t printingAge;

/* A battle and the world map keep no pointer back to the start of a line.
 * Keep the last eight distinct windows, newest first. A scratch window
 * starting many short texts must not push out one still on the screen. */
enum { WINDOW_STARTS = 8 };
typedef struct {
    const void* window;
    const u8* start;
    int table, room, line; /* SECOND_*, room id (-1 outside field), script index (-1 when unknown) */
} WindowStart;
static WindowStart windowStarts[WINDOW_STARTS];

const uint8_t* gameTextWindowStart(const void* window, int* age) {
    for (int i = 0; i < WINDOW_STARTS; i++) {
        if (windowStarts[i].window == window) {
            if (age) *age = i;
            return windowStarts[i].start;
        }
    }
    return NULL;
}

static void noteWindowStart(const void* window, const u8* text, int table, int room, int line) {
    if (window == NULL) return;
    int at = 0;
    while (at < WINDOW_STARTS - 1 && windowStarts[at].window && windowStarts[at].window != window) at++;
    memmove(windowStarts + 1, windowStarts, (size_t)at * sizeof *windowStarts);
    windowStarts[0] = (WindowStart){window, text, table, room, line};
}

void pcGameTextWindowLine(const void* window, const u8* text, s32 table, s32 line) {
    if (window == NULL || text == NULL || table < SECOND_ROOM || table > SECOND_PLACE || line < 0) return;
    noteWindowStart(window, text, (int)table, table == SECOND_ROOM ? (int)(fieldMapNumber & 0x3FFF) : -1, (int)line);
}

unsigned gtLiveGeneration;

int gtLiveSource(const uint8_t* start, char source[80], GtLayout* layout) {
    const char* saved = settingsGet("text_swap_return");
    unsigned long long stamp;
    if (!saved || sscanf(saved, "%16llx", &stamp) != 1 || stamp != swapStamp() || pcGameTextDiscDialogue()) return 0;
    const ArenaText* entry = arenaAt(start);
    int selected = cfg.source[GT_DIALOGUE];
    if (selected == GT_SOURCE_DISC || !entry) {
        /* A substituted source can fall back to the disc for a single line.
         * Leave an unmodified game's own dialogue to its printer. */
        GtImage* disc = retailImage(currentDisc());
        if (!disc || (!pcPerfectWorks(PW_BATTLE_DIALOGUE) && (gtImageRelease(disc) || !gtImageLanguage(disc)))) return 0;
        selected = GT_SOURCE_DISC;
    }
    sourceValue(source, selected, cfg.pack[GT_DIALOGUE]);
    if (entry) {
        layout->proportional = entry->proportional;
        layout->windows = entry->wrap ? GT_WINDOWS_GROW : GT_WINDOWS_NATIVE;
        layout->spacing = entry->spacing;
        layout->space = entry->space;
    }
    return 1;
}

void pcGameTextBegin(const void* window, const u8* text) {
    int at = 0;
    while (at < WINDOW_STARTS - 1 && windowStarts[at].window && windowStarts[at].window != window) at++;
    int keep = windowStarts[at].window == window && windowStarts[at].start == text;
    noteWindowStart(window, text, keep ? windowStarts[at].table : -1, keep ? windowStarts[at].room : -1,
                    keep ? windowStarts[at].line : -1);
    if (!pcGameTextProportionalOn && !pcGameTextWrapOn) return;
    const ArenaText* k = arenaAt(text);
    int slot = -1;
    if (k != NULL && !k->proportional && !k->wrap) k = NULL;
    for (int i = 0; i < 16 && slot < 0; i++) {
        if (printing[i].window == window) slot = i;
    }
    if (slot < 0) {
        if (k == NULL) return;
        slot = 0;
        for (int i = 1; i < 16; i++) {
            if (printing[i].age < printing[slot].age) slot = i;
        }
        printing[slot].window = window;
        printing[slot].fieldWidth = 0;
    }
    printing[slot].on = k != NULL && k->proportional;
    printing[slot].wrap = k != NULL && k->wrap;
    printing[slot].wrapCursor = -1;
    printing[slot].wrapInk = 0;
    printing[slot].cursor = -1;
    printing[slot].age = ++printingAge;
    if (k != NULL) {
        printing[slot].spacing = k->spacing;
        printing[slot].space = k->space;
    }
}

void pcGameTextFieldWindow(const void* window, s32 width) {
    int slot = -1;
    for (int i = 0; i < 16; i++) if (printing[i].window == window) { slot = i; break; }
    if (slot < 0) {
        slot = 0;
        for (int i = 1; i < 16; i++) if (printing[i].age < printing[slot].age) slot = i;
        memset(&printing[slot], 0, sizeof(printing[slot]));
        printing[slot].window = window;
    }
    printing[slot].age = ++printingAge;
    printing[slot].fieldWidth = width > 0 ? width : 0;
}

s32 pcGameTextPrintWidth(const void* window, s32 width) {
    for (int i = 0; i < 16; i++) {
        if (printing[i].window == window && printing[i].wrap && printing[i].fieldWidth > 0)
            return SDL_min(width, printing[i].fieldWidth);
    }
    return width;
}

s32 pcGameTextPrint(const void* window, const u16* glyph, s32 units, u16* image, s32 stride, s32 odd, s16* cursorX,
                    s32 width) {
    int slot = -1;
    for (int i = 0; i < 16 && slot < 0; i++) {
        if (printing[i].window == window) slot = i;
    }
    if (slot < 0 || !printing[slot].on) return 0;
    if (*cursorX != printing[slot].cursor) {
        printing[slot].pen.px = printing[slot].pen.end = *cursorX * 4;
        printing[slot].pen.ink = 0;
        printing[slot].cleared = printing[slot].pen.px;
    }
    GtPen pen = printing[slot].pen;
    if (glyph == NULL) {
        /* the game's own glyph (a button's): it prints at the next whole unit */
        *cursorX = (s16)((SDL_max(pen.px, pen.end) + 3) / 4);
        printing[slot].cursor = -1;
        return 0;
    }
    int first, last;
    int x = gtPenGlyph(&pen, glyph, units, printing[slot].spacing, printing[slot].space, &first, &last);
    int cover = (pen.end + 3) / 4;
    if (cover > width || cover >= stride) {
        *cursorX = (s16)(width + 1);
        printing[slot].cursor = -1;
        return -1;
    }
    if (printing[slot].cleared < cover * 4) {
        /* the line image is the window's for every line: what the sprite shows is cleared */
        pcGlyphClearColumns(image, stride, odd & 1, printing[slot].cleared, cover * 4 - 1);
        gtClearColumns(image, stride, odd & 1, printing[slot].cleared, cover * 4 - 1);
        printing[slot].cleared = cover * 4;
    }
    if (x >= 0) {
        uint8_t indices[14 * 13];
        gtDrawGlyph(image, stride, odd & 1, x, glyph, first, last, indices);
        pcGlyphProportional(image, stride, x, last - first + 3, odd & 1, indices);
    }
    printing[slot].pen = pen;
    printing[slot].cursor = *cursorX = (s16)cover;
    return 1;
}

static uint64_t packTextSeed(int c, int fieldWindow, int otherReady, int ownReady, GtLayout* layout) {
    uint64_t otherFont = otherReady ? fonts.src[SRC_OTHER].fingerprint : 0;
    uint64_t ownFont = ownReady ? packs[c].fingerprint : 0;
    gtPackLayout(packs[c].pack, layout);
    uint64_t key = fnv(FNV_START, "pack", 4);
    key = fnv(key, packs[c].id, strlen(packs[c].id) + 1);
    key = fnv(key, layout, sizeof(*layout));
    key = fnv(key, &c, sizeof(c)); /* a pack's own font sits in the category's bank slot */
    key = fnv(key, &fieldWindow, sizeof(fieldWindow));
    key = fnv(key, &otherFont, sizeof(otherFont));
    key = fnv(key, &ownFont, sizeof(ownFont));
    return key;
}

/* A pack's text as the running font's codes (cached; NULL keeps the disc's). */
static u8* packEncoded(int c, const char* text, int fieldWindow) {
    const GtFont* to = runningFont();
    if (to == NULL) return NULL;
    /* Both fonts are in the key: a text refused for want of one, or made with an older one, is made again. */
    int otherReady = otherFontReady(), ownReady = packFontReady(c);
    GtLayout layout;
    uint64_t key = packTextSeed(c, fieldWindow, otherReady, ownReady, &layout);
    key = fnv(key, text, strlen(text));
    u8* found = arenaFind(key);
    if (found != NULL) return found == KEPT_TEXT ? NULL : found;
    GtEncode enc;
    memset(&enc, 0, sizeof(enc));
    enc.to = to;
#ifdef VERSION_JP
    enc.toUni = gtFontUnicode("JP", &enc.toUniCount);
    const char* bankRegion = "US";
#else
    enc.toUni = gtFontUnicode("US", &enc.toUniCount);
    const char* bankRegion = "JP";
#endif
    if (otherReady) {
        enc.bankFont = &fonts.src[SRC_OTHER].font;
        enc.bankUni = gtFontUnicode(bankRegion, &enc.bankUniCount);
        enc.bankSlot = GT_BANK_OTHER;
    }
#ifdef VERSION_JP
    const char* runningName = "jp";
#else
    const char* runningName = "us";
#endif
    const char* fontName = gtPackFontName(packs[c].pack);
    enc.gIsTo = fontName[0] == '\0' || !SDL_strcasecmp(fontName, runningName); /* else the other release's font */
    if (ownReady) {
        /* font=pack (a text image's pack): its own glyphs, the running font's where they are the same picture */
        const uint16_t* uni = NULL;
        enc.bankFont = gtPackOwnFont(packs[c].pack, &uni);
        enc.bankUni = uni;
        enc.bankUniCount = enc.bankFont->count;
        enc.bankSlot = GT_BANK_PACK + c;
        enc.bankFirst = 1;
        enc.bankEquiv = packs[c].equiv;
        enc.gIsTo = 0;
    }
    uint8_t buf[4096];
    int n = checkCodes(to, buf, gtPackEncode(text, &enc, buf, sizeof(buf)));
    if (n < 0) return NULL; /* made once the banks are loaded */
    if (!fieldWindow) layout.windows = GT_WINDOWS_NATIVE;
    u8* out = arenaAdd(key, buf, n, &layout);
    if (out == KEPT_TEXT) {
        if (logOn > 0) fprintf(stderr, "gametext: pack text does not check out: %.60s\n", text);
        return NULL;
    }
    return out;
}

/* ---- save states (system/savestate.h) ------------------------------------------------------ */

static int sourceOf(int category);

/* The bank fonts the chosen sources' texts use (a state loaded in a new run
 * may show such a text before any is looked up). */
static void gtFontsReady(void) {
    for (int c = 0; c < GT_CATEGORIES; c++) {
        if (sourceUsed(c) == GT_SOURCE_OTHER || sourceUsed(c) == GT_SOURCE_IMAGE) sourceFontReady(sourceOf(c), NULL);
        if (cfg.source[c] == GT_SOURCE_PACK) {
            packFontReady(c);
            otherFontReady();
        }
    }
}

/* How many of a state's texts are where arenaAdd puts them, each behind the one before, all in the bytes used: their
 * places are pointers the game is given. The rest are not taken, and the next text goes behind the last that is. */
static uint32_t textsInPlace(uint32_t count, uint32_t* used) {
    uint32_t at = 0, i = 0;
    for (; i < count && arenaTexts[i].at == at && arenaTexts[i].length <= *used - at; i++) at += arenaTexts[i].length;
    if (i < count || at != *used) xgStateStrange("texts");
    *used = at;
    return i;
}

/* The texts the game was given in place of the table's own, the newest last. Not in a state: the
 * game asks for a line when its window opens, and one open in a loaded state was asked for before.
 * So the lines from before a load stay, and count where their text and table are the same again
 * (rewind, a state of this run) and no other line can have that text. */
enum { GIVEN_LINES = 64 };
typedef struct {
    const u8 *text, *bundle;
    int tableKind, room, line;
    uint64_t key, table; /* the arena's text (0: other lines may share it), and what the table holds */
} GivenLine;
static GivenLine givenLines[GIVEN_LINES];
static unsigned givenNext, givenLoaded; /* the next one's number; the first one's since the load */

typedef struct {
    uint32_t at;
    int32_t table, room, line;
    uint64_t key, tableHash;
} SavedLine;
static SavedLine savedLines[GIVEN_LINES];
static uint32_t savedLineCount;

/* One more of them, the newest first. */
static void pushSaved(SavedLine* out, uint32_t* n, SavedLine e) {
    for (uint32_t i = 0; i < *n; i++)
        if (out[i].at == e.at && out[i].table == e.table && out[i].room == e.room && out[i].tableHash == e.tableHash) return;
    if (*n < GIVEN_LINES) out[(*n)++] = e;
}

/* The given line of that number for a state, when its text names it. Two lines may share a pack's text or one with the
 * player's names (key 0), and after a load nothing says which of them a window shows: those are not kept. */
static int givenLineSaved(unsigned seq, SavedLine* e) {
    const GivenLine* g = &givenLines[seq % GIVEN_LINES];
    const ArenaText* k = g->key ? arenaAt(g->text) : NULL;
    if (!k || arenaBytes + k->at != g->text || k->key != g->key) return 0;
    *e = (SavedLine){k->at, g->tableKind, g->room, g->line, k->key, g->table};
    return 1;
}

static struct {
    WindowStart starts[WINDOW_STARTS];
    GivenLine lines[GIVEN_LINES];
    unsigned next, loaded;
} notesKept;

void gameTextNotesKeep(void) {
    memcpy(notesKept.starts, windowStarts, sizeof(windowStarts));
    memcpy(notesKept.lines, givenLines, sizeof(givenLines));
    notesKept.next = givenNext;
    notesKept.loaded = givenLoaded;
}

void gameTextNotesBack(void) {
    memcpy(windowStarts, notesKept.starts, sizeof(windowStarts));
    memcpy(givenLines, notesKept.lines, sizeof(givenLines));
    givenNext = notesKept.next;
    givenLoaded = notesKept.loaded;
}

/* What the game holds of this file: the texts it was given and the
 * proportional print's pens. The sources, packs and caches are the host's. */
void gametextStateIo(XgState* s) {
    uint32_t used = (uint32_t)xgStateLenMost(s, "used", arenaUsed, ARENA_BYTES - ARENA_END);
    uint32_t count = (uint32_t)xgStateLenMost(s, "count", arenaCount, ARENA_TEXTS);
    xgStateIo(s, "bytes", arenaBytes, used);
    xgStateIo(s, "texts", arenaTexts, count * sizeof(arenaTexts[0]));
    XG_STATE_VAR(s, printing);
    for (int i = 0; i < 16; i++) {
        /* A pen gives the game its next cursor, 16 bits: never before the line, and at most some way past its end
         * (a line is up to 1024 pixels). */
        XG_STATE_RANGE(s, printing[i].pen.px, 0, 0x4000);
        XG_STATE_RANGE(s, printing[i].pen.end, 0, 0x4000);
        XG_STATE_RANGE(s, printing[i].spacing, 0, 0xFF); /* (from an ArenaText's bytes) */
        XG_STATE_RANGE(s, printing[i].space, 0, 0xFF);
    }
    XG_STATE_VAR(s, printingAge);
    if (!XG_STATE_LEFT(s)) count = textsInPlace(count, &used);
    if (xgStateLoading(s)) {
        givenLoaded = givenNext;
        memset(windowStarts, 0, sizeof(windowStarts));
        gtLiveGeneration++;
        /* the game may never set its text up again after a load (pcGameTextInit) */
        gameTextInit();
        runningDiscText();
        gtFontsReady();
        arenaUsed = used;
        arenaCount = count;
        arenaFull = 0;
        memset(arenaHash, 0, sizeof(arenaHash));
        int proportionalText = 0;
        int wrappedText = 0;
        for (uint32_t i = 0; i < count; i++) {
            arenaHashAdd(i);
            proportionalText |= arenaTexts[i].proportional;
            wrappedText |= arenaTexts[i].wrap;
        }
        pcGameTextProportionalOn = proportionalText;
        pcGameTextWrapOn = wrappedText;
    }
}

void gametextLinesStateIo(XgState* s) {
    if (XG_STATE_HAVE(xgStateAtEnd) && xgStateAtEnd(s)) {
        if (xgStateLoading(s)) savedLineCount = 0;
        return;
    }
    SavedLine out[GIVEN_LINES];
    int saving = XG_STATE_HAVE(xgStateSaving) ? xgStateSaving(s) : !xgStateLoading(s);
    uint32_t count = 0;
    if (saving) { /* the ones given since the load, the loaded state's own, the ones given before it */
        unsigned have = givenNext < GIVEN_LINES ? givenNext : GIVEN_LINES, back = 1;
        SavedLine e;
        for (; back <= have && givenNext - back >= givenLoaded; back++)
            if (givenLineSaved(givenNext - back, &e)) pushSaved(out, &count, e);
        for (uint32_t i = 0; i < savedLineCount; i++) {
            const ArenaText* k = savedLines[i].at < arenaUsed ? arenaAt(arenaBytes + savedLines[i].at) : NULL;
            if (k && k->at == savedLines[i].at && k->key == savedLines[i].key) pushSaved(out, &count, savedLines[i]);
        }
        for (; back <= have; back++)
            if (givenLineSaved(givenNext - back, &e)) pushSaved(out, &count, e);
    }
    uint32_t n = (uint32_t)xgStateLenMost(s, "lineCount", count, GIVEN_LINES);
    xgStateIo(s, "entries", saving ? (void*)out : (void*)savedLines, n * sizeof(SavedLine));
    if (xgStateLoading(s)) {
        uint32_t kept = 0;
        for (uint32_t i = 0; i < n; i++) {
            SavedLine e = savedLines[i];
            if (e.at < arenaUsed && e.table >= SECOND_ROOM && e.table <= SECOND_PLACE && e.line >= 0) savedLines[kept++] = e;
        }
        if (kept < n) xgStateStrange("lines");
        savedLineCount = kept;
    }
}

GtPack* gtCategoryPack(int c) {
    if (c < 0 || c >= GT_CATEGORIES || cfg.source[c] != GT_SOURCE_PACK) return NULL;
    return categoryPack(c);
}

static const char* packFind(int c, const char* key, int* w, int* h) {
    GtPack* p = categoryPack(c);
    return p != NULL ? gtPackFind(p, key, w, h) : NULL;
}

/* ---- the other tables ------------------------------------------------------------------- */

static KnownTable* known;
static int knownCount, knownCap, knownBuilt;

static void addKnown(void* user, const GtKey* key, const uint8_t* table, int size) {
    int disc = *(int*)user;
    int category = gtKeyCategory(key);
    if (category < 0) return;
    if (knownCount == knownCap) {
        int cap = knownCap ? knownCap * 2 : 128;
        KnownTable* grown = realloc(known, sizeof(*known) * (size_t)cap);
        if (grown == NULL) return;
        known = grown;
        knownCap = cap;
    }
    KnownTable* k = &known[knownCount++];
    memset(k, 0, sizeof(*k));
    GtTable t;
    k->fingerprint = gtFingerprint(table, size);
    k->key = *key;
    k->category = category;
    k->disc = disc;
    k->entries = gtTableParse(table, size, &t) ? t.count : 0;
}

static void buildKnown(void) {
    if (knownBuilt) return;
    knownBuilt = 1;
    for (int d = 1; d <= 2; d++) {
        GtImage* r = retailImage(d);
        if (r != NULL) {
            int n = gtImageTables(r, addKnown, &d);
            fprintf(stderr, "gametext: disc %d: %d text tables\n", d, n);
        }
    }
}

/* Tables come and go on the heap. Use their fingerprint, and for the active
 * place list also its file. Several maps can share even the whole kernel
 * list while a pack or another disc gives each map different names. */
#define SEEN 64
static struct {
    uint64_t fingerprint;
    int disc, worldFile, known; /* index in known, -1 none */
} seen[SEEN];
static int seenNext, seenUsed;

static KnownTable* knownTable(const u8* table) {
    uint64_t fp = gtFingerprint(table, -1);
    int disc = currentDisc(), active = -1;
    int worldFile = screenTable(&active) == table && active == SECOND_PLACE ? worldmapFile1 : 0;
    for (int i = 0; i < seenUsed; i++) {
        if (seen[i].fingerprint == fp && seen[i].disc == disc && seen[i].worldFile == worldFile)
            return seen[i].known >= 0 ? &known[seen[i].known] : NULL;
    }
    buildKnown();
    int found = -1, place = -1;
    for (int i = 0; i < knownCount; i++) {
        const KnownTable* k = &known[i];
        if (k->fingerprint != fp) continue;
        if (found < 0 || k->disc == disc) found = i;
        if (worldFile > 0 && k->key.kind == GT_KIND_WORLD && k->key.file == worldFile &&
            (place < 0 || k->disc == disc)) place = i;
    }
    if (place >= 0) found = place;
    seen[seenNext].fingerprint = fp;
    seen[seenNext].disc = disc;
    seen[seenNext].worldFile = worldFile;
    seen[seenNext].known = found;
    seenNext = (seenNext + 1) % SEEN;
    if (seenUsed < SEEN) seenUsed++;
    return found >= 0 ? &known[found] : NULL;
}

static SourceTable* knownSource(KnownTable* k, int src) {
    if (!k->tried[src]) {
        k->tried[src] = 1;
        GtImage* o = sourceImage(src, k->disc);
        if (o == NULL) o = sourceImage(src, 3 - k->disc);
        int size;
        uint8_t* blob = o ? gtImageTable(o, &k->key, &size) : NULL;
        k->source[src] = calloc(1, sizeof(*k->source[src]));
        if (k->source[src] != NULL) sourceTableSet(k->source[src], src, o, blob, size, 0);
        else free(blob);
        SourceTable* s = k->source[src];
        if (s != NULL && s->table.count > 0 && !gtTableFits(k->entries, &s->table)) {
            /* its texts are numbered otherwise (battle set 152 between the releases): the disc's, as a field whose
             * scripts differ keeps its dialogue */
            char name[64];
            gtKeyName(&k->key, k->disc, name, sizeof(name));
            fprintf(stderr, "gametext: %s: the disc's text (the %s's table has %d entries, this release's %d)\n", name,
                    src == SRC_OTHER ? "other release" : "text image", s->table.count, k->entries);
            s->table.count = 0;
        }
    }
    return k->source[src];
}

/* The text image was changed: what was read from the old one is not asked again. */
static void forgetSource(int src) {
    for (int i = 0; i < fieldCount; i++) {
        free(fields[i].source[src].blob);
        memset(&fields[i].source[src], 0, sizeof(fields[i].source[src]));
        fields[i].state[src] = 0;
    }
    for (int i = 0; i < knownCount; i++) {
        if (known[i].source[src]) free(known[i].source[src]->blob);
        free(known[i].source[src]);
        known[i].source[src] = NULL;
        known[i].tried[src] = 0;
    }
    forgetFont(src);
}

static int sourceOf(int category) {
    if (cfg.source[category] == GT_SOURCE_DISC && discAtelier) return SRC_DISC;
    int source = cfg.source[category];
    return source == GT_SOURCE_OTHER ? SRC_OTHER : source == GT_SOURCE_IMAGE ? SRC_IMAGE : -1;
}

/* ---- what a text needs in a window (a pack's windows=grow) -------------------------------- */

typedef struct {
    int units, lines, line, page, prop, spacing, space, savedNames;
    int limit; /* count automatic line breaks at this width, or 0 for explicit breaks alone */
    GtPen pen;
} Measure;

static void measureBreak(Measure* m, int page) {
    m->line = 0;
    memset(&m->pen, 0, sizeof(m->pen));
    m->page = page ? 1 : m->page + 1;
    if (m->page > m->lines) m->lines = m->page;
}

static int measureAdvance(Measure* m, const u16* glyph, int units) {
    if (!m->prop) return m->line + units;
    if (glyph != NULL) {
        int a, b;
        gtPenGlyph(&m->pen, glyph, units, m->spacing, m->space, &a, &b);
    } else {
        m->pen.px += units * 4;
        m->pen.end = SDL_max(m->pen.end, m->pen.px);
        m->pen.ink = 1;
    }
    return (m->pen.end + 3) / 4;
}

static void measureGlyph(Measure* m, const u16* glyph, int units) {
    int next = measureAdvance(m, glyph, units);
    if (m->limit && m->line && next > m->limit) {
        measureBreak(m, 0);
        next = measureAdvance(m, glyph, units);
    }
    m->line = next;
    if (m->line > m->units) m->units = m->line;
}

static void measureBlank(Measure* m, int units) { /* a substring not known yet: as many narrow glyphs */
    while (m->limit && units > 3) {
        measureGlyph(m, NULL, 2);
        units -= 2;
    }
    measureGlyph(m, NULL, units);
}

/* As updateDialogTextImage reads it: a substring as the game would print it
 * now (the names, the banks), a number as six digits, a reference as eight
 * letters. An escape the printer does not know ends it. */
static void measureText(Measure* m, const u8* s, int depth) {
    extern u16 crossedBoxGlyph[12];
    const GtFont* f = runningFont();
    for (int guard = 0; s != NULL && *s != 0 && guard < 4096; guard++) {
        int c = s[0];
        if (c == 1) {
            measureBreak(m, 0);
            s++;
        } else if (c == 2) {
            measureBreak(m, 1);
            s += s[1] == 1 ? 2 : 1;
        } else if (c == 3) {
            return;
        } else if (c == 0x0F) {
            int length = gtEscapeLength(s[1]);
            if (length == 0) return;
            const u8* sub = NULL;
            switch (s[1]) {
            case 3: sub = getDeathblowName(s[2], s[3]); break;
            case 4: measureBlank(m, 16); break;
            case 5: {
                int member = s[2];
                if (member >= 0x80) member = member - 0x80 < 3 ? gameState.m1D34_currentParty[member - 0x80] : 0xFF;
                sub = member < 31 ? gameState.m0_names[member] : getDeathblowName(0x68 / 4, 0);
                if (member < 11 && !m->savedNames) sub = pcGameTextPartyName(member, gameState.m0_names[member]);
                break;
            }
            case 6: sub = getWeaponName(s[2]); break;
            case 7: sub = getTextBank24String(s[2]); break;
            case 8: sub = getTextBank25String(s[2]); break;
            case 9: case 10: case 12: measureBlank(m, 12); break;
            case 15: measureBlank(m, 3); break;
            case 2: case 13: measureBreak(m, 1); break; /* it closes after a while */
            default: break;
            }
            if (sub != NULL && depth < 2) measureText(m, sub, depth + 1);
            s += length;
        } else if (c == 0xFF && s[1] == 0xFF) {
            measureGlyph(m, crossedBoxGlyph, 3);
            s += 2;
        } else if (c == 0xFF && s[1] >= 0xC0) {
            u16 units = 2;
            const u16* g = pcGameTextGlyph(s, &units);
            if (g == NULL) return;
            measureGlyph(m, g, units);
            s += 3;
        } else {
            int n, i = f != NULL ? gtFontDecode(f, s, &n) : -1;
            if (i < 0) return;
            measureGlyph(m, (const u16*)(const void*)(f->bits + i * 22), gtFontWide(f, i) ? 3 : 2);
            s += n;
        }
    }
}

/* Read one printable glyph without changing the game's printer globals. */
static const u16* textGlyph(const u8* s, int* len) {
    if (*s < 0x10) return NULL;
    if (s[0] == 0xFF && s[1] >= 0xC0 && s[1] < 0xFF) {
        u16 units;
        *len = 3;
        return pcGameTextGlyph(s, &units);
    }
    const GtFont* f = runningFont();
    int i = f != NULL ? gtFontDecode(f, s, len) : -1;
    return i >= 0 ? (const u16*)(const void*)(f->bits + i * 22) : NULL;
}

static int textBlank(const u8* s, int* len) {
    int a, b;
    const u16* glyph = textGlyph(s, len);
    return glyph != NULL && !gtGlyphInk(glyph, &a, &b);
}

s32 pcGameTextWrap(const void* window, u8** text, s16* cursorX, s32 width) {
    s32 lineWidth = width;
    width = pcGameTextPrintWidth(window, width);
    int slot = -1;
    for (int i = 0; i < 16; i++) if (printing[i].window == window) { slot = i; break; }
    if (slot < 0 || !printing[slot].wrap) return 0;
    if (*cursorX < printing[slot].wrapCursor || *cursorX == 0) printing[slot].wrapInk = 0;
    printing[slot].wrapCursor = *cursorX;
    const u8* start = *text;
    const u8* word = start;
    int len = 0;
    if (!textBlank(word, &len)) { printing[slot].wrapInk = 1; return 0; }
    if (!printing[slot].wrapInk || *cursorX <= 0 || *cursorX > width) return 0;
    /* Keep leading indentation. At an automatic break, discard only the
     * separator blanks; explicit newlines/waits and escaped controls stay. */
    do { word += len; } while (word - start < 4096 && textBlank(word, &len));
    if (word - start >= 4096) return 0;
    const u8* end = word;
    while (*end && end - start < 4096) {
        int escape = *end == 0x0F ? gtEscapeLength(end[1]) : 0;
        if (escape != 0) {
            end += escape;
        } else { /* an escape the printer does not know ends the word */
            if (*end < 0x10 || textBlank(end, &len)) break;
            if (!textGlyph(end, &len)) break;
            end += len;
        }
    }
    if (end == word || end - start >= 4096) return 0;
    u8 codes[4096];
    memcpy(codes, word, (size_t)(end - word)); codes[end - word] = 0;
    Measure m;
    memset(&m, 0, sizeof(m));
    m.prop = printing[slot].on;
    m.spacing = printing[slot].spacing;
    m.space = printing[slot].space;
    measureText(&m, codes, 0);
    if (m.units > width) return 0; /* a long word keeps native character wrapping */
    memset(&m.pen, 0, sizeof(m.pen));
    m.units = 0;
    m.line = *cursorX;
    if (m.prop) {
        if (*cursorX == printing[slot].cursor) m.pen = printing[slot].pen;
        else m.pen.px = m.pen.end = *cursorX * 4;
    }
    memcpy(codes, start, (size_t)(end - start)); codes[end - start] = 0;
    measureText(&m, codes, 0);
    if (m.units <= width) return 0;
    if (logOn > 0) fprintf(stderr, "gametext: word wrap at %d/%d units\n", *cursorX, (int)width);
    *text = (u8*)word;
    *cursorX = (s16)(lineWidth + 1);
    printing[slot].cursor = -1;
    return 1;
}

/* Read anew each time: after a load another text can have the same address, and a name or a bank's string in a text
 * can have changed. */
static Measure measured(const u8* codes, const GtLayout* layout, int limit) {
    Measure m;
    memset(&m, 0, sizeof(m));
    m.limit = limit;
    m.prop = layout->proportional;
    m.spacing = layout->spacing;
    m.space = layout->space;
    m.page = m.lines = 1;
    measureText(&m, codes, 0);
    return m;
}
static int measuredWidth(const u8* codes, const GtLayout* layout) { return measured(codes, layout, 0).units; }
static int measuredLines(const u8* codes, const GtLayout* layout, int width) { return measured(codes, layout, width).lines; }

/* ---- the lookup (include/pc_gametext.h) -------------------------------------------------- */

static u8* counted(int c, u8* text) {
    if (logOn > 0) fprintf(stderr, "gametext: %s %s\n", c >= 0 ? categoryKeys[c] : "-", text ? "given" : "kept");
    if (c >= 0) {
        if (text != NULL) cfg.given[c]++;
        else cfg.kept[c]++;
    }
    return text;
}

static const char* tablePackText(const GtPack* pack, const GtKey* tableKey, int disc, s32 index) {
    if (!pack) return NULL;
    char name[64], key[80];
    gtKeyName(tableKey, disc, name, sizeof(name));
    snprintf(key, sizeof(key), "%s/%d", name, (int)index);
    const char* text = gtPackFind(pack, key, NULL, NULL);
    if (text == NULL && disc != 1) {
        gtKeyName(tableKey, 1, name, sizeof(name));
        snprintf(key, sizeof(key), "%s/%d", name, (int)index);
        text = gtPackFind(pack, key, NULL, NULL);
    }
    return text;
}

static u8* tablePackString(const GtKey* tableKey, int disc, int category, s32 index) {
    const char* text = tablePackText(categoryPack(category), tableKey, disc, index);
    return text ? packEncoded(category, text, 0) : NULL;
}

extern int netplayActive(void) __attribute__((weak));

/* Field minigames and battle events wait for the printer. A different line, name or
 * window can change which press answers a question. Leave the saved choices alone. */
int pcGameTextDiscDialogue(void) {
    return netplayActive != NULL && netplayActive();
}

/* Entry `index` of a table from the chosen source (NULL: the table's own); *scope the names' (GT_SCOPE_*) for one
 * of the game's text tables, 0 for any other table. Count a text when given to the printer, once per lookup. */
static u8* sourceString(u8* table, s32 index, unsigned* scope, int count) {
    *scope = 0;
    if (table == NULL || (table == rawFieldDialogBundle && pcGameTextDiscDialogue())) return NULL;
    if (logOn > 0) fprintf(stderr, "gametext: table %p entry %d\n", (void*)table, (int)index);
    FieldText* f = currentField(table);
    if (f != NULL) {
        *scope = GT_SCOPE_FIELD;
        int category = count ? GT_DIALOGUE : -1;
        int source = sourceUsed(GT_DIALOGUE);
        switch (source) {
        case GT_SOURCE_OTHER:
        case GT_SOURCE_IMAGE: {
            SourceTable* s = fieldSource(f, sourceOf(GT_DIALOGUE));
            u8* text = s != NULL ? sourceText(s, index, category) : counted(category, NULL);
            if (text && source == GT_SOURCE_OTHER) *scope |= GT_SCOPE_OTHER;
            return text;
        }
        case GT_SOURCE_PACK: {
            char key[64];
            snprintf(key, sizeof(key), "field/%d/%d/%d", f->disc, f->field, (int)index);
            const char* text = packFind(GT_DIALOGUE, key, NULL, NULL);
            return counted(category, text ? packEncoded(GT_DIALOGUE, text, 1) : NULL);
        }
        default:
            return NULL;
        }
    }
    if (table == rawFieldDialogBundle) { /* a field the retail images do not have */
        *scope = GT_SCOPE_FIELD;
        return NULL;
    }
    KnownTable* k = knownTable(table);
    if (k == NULL || (k->key.kind == GT_KIND_BATTLE_EVENT && pcGameTextDiscDialogue())) return NULL;
    *scope = k->key.kind == GT_KIND_KERNEL ? GT_SCOPE_NAMES
             : k->key.kind == GT_KIND_MENU ? GT_SCOPE_MENUS
             : k->key.kind == GT_KIND_WORLD ? GT_SCOPE_WORLD
                                             : GT_SCOPE_BATTLE;
    int category = count ? k->category : -1;
    int source = sourceUsed(k->category);
    switch (source) {
    case GT_SOURCE_OTHER:
    case GT_SOURCE_IMAGE: {
        SourceTable* s = knownSource(k, sourceOf(k->category));
        u8* text = s != NULL ? sourceText(s, index, category) : counted(category, NULL);
        if (text && source == GT_SOURCE_OTHER) *scope |= GT_SCOPE_OTHER;
        return text;
    }
    case GT_SOURCE_PACK:
        return counted(category, tablePackString(&k->key, k->disc, k->category, index));
    default:
        return NULL;
    }
}

/* ---- names as the player spells them (gametext.h; gametext_names.c) ---------------------------- */

#ifdef VERSION_JP
#define THIS_REGION "JP"
#else
#define THIS_REGION "US"
#endif

static int namesDecode(void* ctx, const uint8_t* s, int* length) {
    /* A line from the other release can mix native glyphs and snapshots of its own font.
     * Recover a borrowed letter from its picture, without assigning meaning to a bank id
     * that can change on a state load. */
    if (s[0] == 0xFF && s[1] >= 0xC0) {
        *length = 3;
        u16 width;
        const u16* glyph = pcGameTextGlyph(s, &width);
        const GtFont* sourceFont = &fonts.src[SRC_OTHER].font;
        if (glyph == NULL || sourceFont->bits == NULL) return 0;
        int count;
        const uint16_t* uni = gtFontUnicode(OTHER_REGION, &count);
        for (int i = 0; i < count && i < sourceFont->count; i++) {
            if (!memcmp(sourceFont->bits + i * 22, glyph, 22) && (gtFontWide(sourceFont, i) ? 3 : 2) == width) return uni[i];
        }
        return 0;
    }
    int count, i = gtFontDecode((const GtFont*)ctx, s, length);
    const uint16_t* uni = gtFontUnicode(THIS_REGION, &count);
    return i < 0 ? -1 : uni != NULL && i < count ? uni[i] : 0;
}

static int namesEncode(void* ctx, unsigned codePoint, uint8_t out[3]) {
    const GtFont* f = ctx;
    int wide, i = gtUnicodeGlyph(THIS_REGION, codePoint, &wide);
    if (i >= 0 && i < f->count) return gtFontEncode(f, i, out);
    /* A letter of the other release's font (a Japanese name in the US version's text): its glyph brought from
     * that release's disc as its text is (the bank); none without the disc. */
    i = gtUnicodeGlyph(OTHER_REGION, codePoint, &wide);
    if (i < 0 || !otherFontReady() || i >= fonts.src[SRC_OTHER].font.count) return 0;
    return gtBankEncodeGlyph(GT_BANK_OTHER, &fonts.src[SRC_OTHER].font, i, out);
}

int gameTextFontSpells(const char* spelling) {
    /* -1 while the game has no font (the setup screen's menu), even if runningFont() has decided */
    const GtFont* f = getFontData() != NULL ? runningFont() : NULL;
    if (f == NULL) return -1;
    for (const char* p = spelling != NULL ? spelling : ""; *p;) {
        unsigned c = gtNextUtf8(&p);
        uint8_t code[3];
        if (c == 0x110000 || namesEncode((void*)f, c, code) <= 0) return 0; /* 0x110000: not valid UTF-8 */
    }
    return 1;
}

/* ---- names: their spellings off the discs (gametext_names.c's spots) -------------------------- */

/* Whether an image is `region`'s release's own disc, unpatched (cd/verify.c CdImageInfo.release): checked once
 * an image while it is open (closeKeptImage). */
static int releaseImage(GtImage* im, const char* region) {
    static int next;
    if (im == NULL) return 0;
    for (int i = 0; i < 8; i++) {
        if (releaseSeen[i].image == im && !strcmp(releaseSeen[i].region, region)) return releaseSeen[i].is;
    }
    CdImageInfo info;
    char why[256];
    int is = cdVerifyImage(gtImagePath(im), &info, why, sizeof why) && info.release && !strcmp(info.region, region);
    int row = 0;
    while (row < 8 && releaseSeen[row].image != NULL) row++; /* an empty one before an open image's */
    if (row == 8) {
        row = next;
        next = (next + 1) % 8;
    }
    releaseSeen[row].image = im;
    snprintf(releaseSeen[row].region, sizeof releaseSeen[row].region, "%s", region);
    releaseSeen[row].is = is;
    return is;
}

/* Match a known script only. Other patched images can change the font or the script. */
static int namesRelease(void) {
#ifdef VERSION_JP
    return releaseImage(retailImage(currentDisc()), "JP") ? GT_RELEASE_JP : -1;
#else
    if (gameplayModOnDisc()) return GT_RELEASE_RETRANSLATED;
    return releaseImage(retailImage(currentDisc()), "US") ? GT_RELEASE_US : -1;
#endif
}

int gameTextNamesRelease(void) {
    noticeDiscs();
    int r = namesRelease();
    gtNamesSetDisc(r);
    return r;
}

/* The original release's disc `d` where the running one is not it: the player's own unpatched US disc beside the
 * discs in use (looked for again when those change), or the other release's discs (the Japanese version). */
static struct {
    DiscsSeen seen;
    int tried[2];
    GtImage* image[2];
} usDiscs;

static GtImage* usReleaseImage(int d) {
#ifdef VERSION_JP
    GtImage* o = otherImage(d);
    return releaseImage(o, "US") ? o : NULL;
#else
    if (discsChanged(&usDiscs.seen)) { /* seen at a reading's first spot, before it has a font or table of these */
        for (int i = 0; i < 2; i++) {
            closeKeptImage(usDiscs.image[i]);
            usDiscs.image[i] = NULL;
            usDiscs.tried[i] = 0;
        }
    }
    if (!usDiscs.tried[d - 1]) {
        usDiscs.tried[d - 1] = 1;
        char path[4096], why[256];
        for (int which = 0; which < 2 && usDiscs.image[d - 1] == NULL; which++) {
            const char* p = cdSwapPath(which);
            if (p == NULL || !p[0] || !cdFindReleaseBeside(p, "US", d, path, sizeof path)) continue;
            GtImage* im = gtImageOpen(path, why, sizeof why);
            if (im != NULL && gtImageDisc(im) == d) usDiscs.image[d - 1] = im;
            else gtImageClose(im);
        }
        fprintf(stderr, "gametext: names: the original release's Disc %d %s%s\n", d,
                usDiscs.image[d - 1] ? "from " : "not found beside the discs in use",
                usDiscs.image[d - 1] ? gtImagePath(usDiscs.image[d - 1]) : "");
    }
    return usDiscs.image[d - 1];
#endif
}

/* The disc `d` a release's spellings are read from: the running disc where its text is that release's, else the
 * release's own discs (the US discs beside it; the Japanese discs of F1 > Audio or beside it). */
static GtImage* namesImage(int release, int d) {
    if (d < 1 || d > 2) return NULL;
    int running = namesRelease();
    switch (release) {
    case GT_RELEASE_US: return running == GT_RELEASE_US ? retailImage(d) : usReleaseImage(d);
    case GT_RELEASE_RETRANSLATED: return running == GT_RELEASE_RETRANSLATED ? retailImage(d) : NULL;
    case GT_RELEASE_JP: {
#ifdef VERSION_JP
        GtImage* im = retailImage(d);
#else
        GtImage* im = otherImage(d);
#endif
        return releaseImage(im, "JP") ? im : NULL;
    }
    default: return NULL;
    }
}

/* The tables and fonts a reading of spellings opens (gtNamesEntriesDone lets them go). */
typedef struct {
    GtImage* image;
    uint8_t* data;
    GtFont font;
    const uint16_t* uni;
    int uniCount, ok, partyRead;
    uint8_t party[GT_PARTY_MEMBERS][GT_PARTY_BYTES];
} NamesFont;
static struct {
    GtImage* image;
    int kind, file, member, ok;
    uint8_t* blob;
    GtTable table;
} namesTables[64];
static int namesTableCount;
static NamesFont namesFonts[6];
static int namesFontCount;

static int namesSpotDecode(void* ctx, const uint8_t* s, int* length) {
    const NamesFont* f = ctx;
    int i = gtFontDecode(&f->font, s, length);
    return i < 0 ? -1 : i < f->uniCount ? f->uni[i] : 0;
}

static int namesSpotEncode(void* ctx, unsigned codePoint, uint8_t out[3]) {
    (void)ctx, (void)codePoint, (void)out;
    return 0;
}

static NamesFont* namesFont(GtImage* im) {
    for (int i = 0; i < namesFontCount; i++) {
        if (namesFonts[i].image == im) return namesFonts[i].ok ? &namesFonts[i] : NULL;
    }
    if (namesFontCount == (int)(sizeof namesFonts / sizeof namesFonts[0])) return NULL;
    NamesFont* f = &namesFonts[namesFontCount++];
    int size;
    memset(f, 0, sizeof *f);
    f->image = im;
    f->data = gtImageFont(im, &size);
    f->uni = gtFontUnicode(gtImageRegion(im), &f->uniCount);
    f->ok = f->data != NULL && f->uni != NULL && gtFontParse(f->data, size, &f->font);
    return f->ok ? f : NULL;
}

const uint8_t* gtNamesEntry(int release, const GtSpot* spot, GtNamesCodec* codec) {
    GtImage* im = spot != NULL ? namesImage(release, spot->disc) : NULL;
    NamesFont* font = im != NULL ? namesFont(im) : NULL;
    if (font == NULL) return NULL;
    *codec = (GtNamesCodec){namesSpotDecode, namesSpotEncode, font};
    if (spot->kind == GT_SPOT_PARTY) {
        if (spot->entry >= GT_PARTY_MEMBERS) return NULL;
        if (!font->partyRead) {
            gtImagePartyNames(im, font->party);
            font->partyRead = 1;
        }
        return font->party[spot->entry];
    }
    int t = 0;
    while (t < namesTableCount && !(namesTables[t].image == im && namesTables[t].kind == spot->kind &&
                                    namesTables[t].file == spot->file && namesTables[t].member == spot->member))
        t++;
    if (t == namesTableCount) {
        if (t == (int)(sizeof namesTables / sizeof namesTables[0])) return NULL;
        int size = 0;
        uint8_t* blob;
        if (spot->kind == GT_SPOT_FIELD) {
            blob = gtFieldSection(im, spot->file, 7, &size);
        } else {
            GtKey key = {spot->kind, spot->file, spot->member};
            blob = gtImageTable(im, &key, &size);
        }
        namesTables[t].image = im;
        namesTables[t].kind = spot->kind;
        namesTables[t].file = spot->file;
        namesTables[t].member = spot->member;
        namesTables[t].blob = blob;
        namesTables[t].ok = blob != NULL && gtTableParse(blob, size, &namesTables[t].table);
        namesTableCount++;
    }
    if (!namesTables[t].ok || spot->entry >= namesTables[t].table.count) return NULL;
    int length;
    const uint8_t* s = gtTableEntry(&namesTables[t].table, spot->entry, &length);
    if (s == NULL || length <= 0 || memchr(s, 0, (size_t)length) == NULL) return NULL; /* no end code in it */
    return s;
}

void gtNamesEntriesDone(void) {
    for (int i = 0; i < namesTableCount; i++) free(namesTables[i].blob);
    for (int i = 0; i < namesFontCount; i++) free(namesFonts[i].data);
    namesTableCount = namesFontCount = 0;
}

/* A text's bytes with its end code, as the printer reads them; 0 past `max`, or for a text with an escape the
 * printer does not know (it never gets to that text's end). */
static int textBytes(const u8* s, int max) {
    const GtFont* f = runningFont();
    int at = 0, n;
    while (at < max && s[at] != 0) {
        if (at + 1 == max) return 0;
        if (s[at] == 0x0F) {
            n = gtEscapeLength(s[at + 1]);
            if (n == 0) return 0;
            at += n;
        } else if (s[at] < 0x10) at++;
        else if (s[at] == 0xFF && s[at + 1] == 0xFF) at += 2;
        else if (s[at] == 0xFF && s[at + 1] >= 0xC0) at += 3;
        else at += f != NULL && gtFontDecode(f, s + at, &n) >= 0 ? n : 1;
    }
    return at < max ? at + 1 : 0;
}

static int upperAscii(u8 c) {
    return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
}

s32 pcGameTextCompare(const u8* a, const u8* b) {
    enum { max = 4096 }; /* As in packEncoded. Each code takes at most three UTF-8 bytes. */
    char left[3 * max + 1], right[3 * max + 1];
    if (a == b) return 0;
    if (gtTextToUtf8(THIS_REGION, a, max, left, sizeof left) &&
        gtTextToUtf8(THIS_REGION, b, max, right, sizeof right)) {
        for (int i = 0; left[i] || right[i]; i++) {
            int difference = upperAscii((u8)left[i]) - upperAscii((u8)right[i]);
            if (difference) return difference;
        }
    }
    /* A second byte of a glyph can itself be zero. */
    int na = textBytes(a, max), nb = textBytes(b, max);
    if (!na || !nb) return strncmp((const char*)a, (const char*)b, max);
    int order = memcmp(a, b, (size_t)(na < nb ? na : nb));
    return order ? order : na - nb;
}

/* The dialog printer can keep a pointer to a substring across frames and state loads.
 * Keep overrides in the same arena as translated text, never in the save's name slots. */
u8* pcGameTextPartyName(s32 member, u8* saved) {
    if (!pcGameTextOn || (unsigned)member >= 11 || !gtNamesChosen() || gameTextNamesRelease() < 0) return saved;
    const char* name = gtPartyName(member);
    if (!name[0]) return saved;
    const GtFont* f = runningFont();
    if (f == NULL) return saved;
    u8 codes[3 * GT_NAME_CUSTOM_MAX + 1];
    int n = 0, units = 0;
    for (const char* p = name; *p;) {
        unsigned cp = gtNextUtf8(&p);
        if (n + 3 >= (int)sizeof codes || cp == 0x110000) return saved;
        int len = namesEncode((void*)f, cp, codes + n);
        if (len <= 0) return saved;
        if (len == 3) {
            u16 width;
            if (!pcGameTextGlyph(codes + n, &width)) return saved;
            units += width;
        } else {
            int length, i = gtFontDecode(f, codes + n, &length);
            if (i < 0) return saved;
            units += gtFontWide(f, i) ? 3 : 2;
        }
        if (units > 18) return saved; /* the menu's 72-pixel name image */
        n += len;
    }
    codes[n++] = 0;
    uint64_t key = fnv(fnv(FNV_START, "party", 5), codes, (size_t)n);
    u8* text = arenaFind(key);
    if (!text) text = arenaAdd(key, codes, n, NULL);
    return text == KEPT_TEXT ? saved : text;
}

/* The text with the player's spellings (made once for these choices, kept in the arena: the game keeps
 * pointers to it, a save state restores it); `text` itself when none changes. */
static u8* namesText(u8* text, unsigned scope) {
    const GtFont* f = runningFont();
    int n = text != NULL && scope != 0 && f != NULL ? textBytes(text, 4096) : 0;
    if (n == 0) return text;
    unsigned names = gtNamesId();
    uint64_t key = fnv(FNV_START, "names", 5);
    key = fnv(key, &names, sizeof(names));
    key = fnv(key, &scope, sizeof(scope));
    key = fnv(key, f->data, 14); /* the font's header: whose codes */
    key = fnv(key, text, (size_t)n);
    u8* found = arenaFind(key);
    if (found != NULL) return found == KEPT_TEXT ? text : found;
    GtNamesCodec codec = {namesDecode, namesEncode, (void*)f};
    uint8_t out[4096];
    int length = gtNamesApply(text, scope, &codec, out, sizeof(out));
    if (length > 0 && logOn > 0) fprintf(stderr, "gametext: names: %d bytes, now %d\n", n, length);
    u8* made = arenaAdd(key, out, length, NULL);
    return made == KEPT_TEXT ? text : made;
}

/* Apply the player's spelling after the source and, for identical menu
 * tables, the caller's bundle have selected the text. A null result still
 * asks getDialogParamPointer for the table's own entry. */
static u8* namedTableString(u8* table, s32 index, unsigned scope, u8* s) {
    gtNamesSetDisc(namesRelease());
    if (scope == 0 || !gtNamesActive()) return s;
    u8* text = s != NULL ? s : table + rd16(table + 4 + index * 2); /* the table's own (getDialogParamPointer) */
    u8* named = namesText(text, scope);
    return named != text ? named : s;
}

/* ---- the line a window shows (gametext.h; secondtext.c) ---------------------------------------- */

extern u8* pcHeapBlockEnd(const void* p) __attribute__((weak)); /* main/heap.c; NULL: not in the heap */

/* The bytes from p to the end of what holds it, `most` at most: a loaded state's or a patched disc's text may have
 * no end code. */
static int bytesAt(const u8* p, int most) {
    const u8* end = p >= arenaBytes && p < arenaBytes + arenaUsed ? arenaBytes + arenaUsed
                    : pcHeapBlockEnd != NULL                      ? pcHeapBlockEnd(p)
                                                                  : NULL;
    return end != NULL && end - p < most ? (int)(end - p) : most;
}

enum { TABLE_BYTES = 0x10000 }; /* a table's offsets have 16 bits */

static void noteLine(const u8* table, s32 index, const u8* text, unsigned scope) {
    if (text == NULL || !(scope & (GT_SCOPE_FIELD | GT_SCOPE_WORLD | GT_SCOPE_BATTLE))) return;
    if (scope & GT_SCOPE_BATTLE) {
        const KnownTable* k = knownTable(table);
        if (!k || k->key.kind != GT_KIND_BATTLE_EVENT) return;
    }
    unsigned at = givenNext++ % GIVEN_LINES;
    givenLines[at].text = text;
    givenLines[at].bundle = table;
    givenLines[at].tableKind = scope & GT_SCOPE_FIELD ? SECOND_ROOM
                               : scope & GT_SCOPE_BATTLE ? SECOND_BATTLE : SECOND_PLACE;
    givenLines[at].room = scope & GT_SCOPE_FIELD ? (int)(fieldMapNumber & 0x3FFF) : -1;
    givenLines[at].line = (int)index;
    const ArenaText* made = arenaAt(text);
    givenLines[at].key = made && made->key == sourceKey ? sourceKey : 0;
    givenLines[at].table = made ? gtFingerprint(table, bytesAt(table, TABLE_BYTES)) : 0;
}

/* A line from before the load: is its place in the arena the same text's, and the table the same one? */
static int stillGiven(const GivenLine* g, int size) {
    const ArenaText* k = g->key ? arenaAt(g->text) : NULL;
    return k != NULL && arenaBytes + k->at == g->text && k->key == g->key && gtFingerprint(g->bundle, size) == g->table;
}

int gameTextLineAt(const uint8_t* start, int* table) {
    *table = SECOND_ROOM;
    if (start == NULL) return -1;
    const u8* own = screenTable(table);
    if (own == NULL) return -1;
    int size = bytesAt(own, TABLE_BYTES);
    if (size < 6) return -1;
    int room = *table == SECOND_ROOM ? (int)(fieldMapNumber & 0x3FFF) : -1;
    for (unsigned back = 1; back <= GIVEN_LINES && back <= givenNext; back++) {
        const GivenLine* g = &givenLines[(givenNext - back) % GIVEN_LINES];
        if (g->text != start || g->bundle != own || g->room != room) continue;
        if (givenNext - back >= givenLoaded || stillGiven(g, size)) return g->line;
    }
    const ArenaText* k = arenaAt(start);
    if (k != NULL && arenaBytes + k->at == start) {
        uint64_t hash = gtFingerprint(own, size);
        for (uint32_t i = 0; i < savedLineCount; i++) {
            const SavedLine* e = &savedLines[i];
            if (e->at == k->at && e->table == *table && e->room == room && e->key == k->key &&
                e->tableHash == hash && e->line >= 0) return e->line;
        }
    }
    uintptr_t offset = (uintptr_t)start - (uintptr_t)own;
    if (offset < 6 || offset >= (uintptr_t)size) return -1;
    int first = rd16(own + 4), count = rd16(own) + 1, found = -1;
    if (first > size) first = size;
    for (int i = 0; i < count && 4 + 2 * i + 2 <= first; i++) { /* the header's entries: the sizes follow them */
        int at = rd16(own + 4 + 2 * i);
        if (at >= 6 && at < first) first = at; /* in any order (gtTableParseAnyOrder) */
        if (at != (int)offset) continue;
        if (found >= 0) return -1; /* two lines at one place */
        found = i;
    }
    return found;
}

int gameTextWindowLine(const void* window, const uint8_t* start, int* table) {
    if (window != NULL && start != NULL) {
        int current;
        if (screenTable(&current) != NULL) {
            int room = current == SECOND_ROOM ? (int)(fieldMapNumber & 0x3FFF) : -1;
            for (int i = 0; i < WINDOW_STARTS; i++) {
                if (windowStarts[i].window == window && windowStarts[i].start == start &&
                    windowStarts[i].table == current && windowStarts[i].room == room && windowStarts[i].line >= 0) {
                    *table = current;
                    return windowStarts[i].line;
                }
            }
        }
    }
    return gameTextLineAt(start, table);
}

/* A pack may give several entries the same words, so a save cannot
 * identify their script index. For layout alone any of those entries
 * will do. Match the saved text's cache key (pack, fonts, layout and
 * words) without making new arena entries or changing the game's notes. */
int gtLiveWindowLine(const void* window, const uint8_t* start, int* table) {
    int line = gameTextWindowLine(window, start, table);
    if (line >= 0 || !start) return line;
    const ArenaText* saved = arenaAt(start);
    if (!saved || arenaBytes + saved->at != start) return -1;
    const u8* own = screenTable(table);
    if (!own) return -1;
    int field = *table == SECOND_ROOM;
    KnownTable* k = field ? NULL : knownTable(own);
    if (!field && !k) return -1;
    int c = field ? GT_DIALOGUE : k->category;
    if (cfg.source[c] != GT_SOURCE_PACK) return -1;
    const GtPack* pack = categoryPack(c);
    if (!pack) return -1;
    GtTable t;
    if (field && !gtTableParseAnyOrder(own, bytesAt(own, TABLE_BYTES), &t)) return -1;
    int count = field ? t.count : k->entries;
    GtLayout layout;
    uint64_t seed = packTextSeed(c, field, otherFontReady(), packFontReady(c), &layout);
    for (int i = 0; i < count; i++) {
        const char* text;
        if (field) {
            char key[64];
            snprintf(key, sizeof key, "field/%d/%d/%d", currentDisc(), (int)(fieldMapNumber & 0x3FFF), i);
            text = gtPackFind(pack, key, NULL, NULL);
        } else text = tablePackText(pack, &k->key, k->disc, i);
        if (text && fnv(seed, text, strlen(text)) == saved->key) return i;
    }
    return -1;
}

/* The bytes of the code at s, `left` at most behind it: 0 for one the printer never gets past. */
static int codeLength(const u8* s, int left) {
    const GtFont* f = runningFont();
    int next = left > 1 ? s[1] : 0, n = 1;
    if (s[0] == 0x0F) return left > 1 ? gtEscapeLength(next) : 0;
    if (s[0] == 0xFF && next == 0xFF) return 2;
    if (s[0] == 0xFF && next >= 0xC0) return 3;
    if (s[0] >= 0x10 && f != NULL && left > 1) gtFontDecode(f, s, &n);
    return n;
}

/* Does it close the window? */
static int codeCloses(const u8* s, int left) {
    return s[0] == 3 || (s[0] == 0x0F && left > 1 && (s[1] == 2 || s[1] == 0x0D));
}

/* The text at `start` has the printer's place `at` in it: up to its end code, or at rest behind the code that closes
 * the window. */
static int textHolds(const u8* start, const u8* at, int resting) {
    if (at == start) return !resting || *start == 0; /* at rest before anything is printed: an empty one */
    int size = at > start ? bytesAt(start, 4096) : 0;
    for (int i = 0; i < size && start[i] != 0;) {
        int n = codeLength(start + i, size - i), closes = codeCloses(start + i, size - i);
        if (n == 0) return 0;
        i += n;
        if (at < start + i) return 1;
        if (at == start + i) return !closes || resting;
        if (closes) return 0;
    }
    return 0;
}

const uint8_t* gameTextStartAround(const uint8_t* at, int resting) {
    if (at == NULL) return NULL;
    const ArenaText* k = arenaAt(at);
    if (k != NULL) return textHolds(arenaBytes + k->at, at, resting) ? arenaBytes + k->at : NULL;
    int table;
    const u8* own = screenTable(&table);
    if (own == NULL) return NULL;
    int size = bytesAt(own, TABLE_BYTES);
    uintptr_t offset = (uintptr_t)at - (uintptr_t)own;
    if (size < 6 || offset < 6 || offset >= (uintptr_t)size) return NULL;
    int first = rd16(own + 4), count = rd16(own) + 1, found = 0;
    if (first > size) first = size;
    for (int i = 0; i < count && 4 + 2 * i + 2 <= first; i++) { /* as gameTextLineAt */
        int start = rd16(own + 4 + 2 * i);
        if (start >= 6 && start < first) first = start;
        if (start < 6 || start == found || start > (int)offset || !textHolds(own + start, at, resting)) continue;
        if (found) return NULL; /* one line inside another, or at its end */
        found = start;
    }
    return found ? own + found : NULL;
}

static int countStops(const uint8_t* start, const uint8_t* at, int resting, int includeClose, int* before) {
    int count = 0, closed = 0, size = bytesAt(start, 4096);
    *before = 0;
    for (int i = 0; i < size && start[i] != 0 && !closed;) {
        int n = codeLength(start + i, size - i);
        if (n == 0) break;
        closed = codeCloses(start + i, size - i);
        if (start[i] == 2 && i + 1 < size && start[i + 1] == 1) n = 2; /* the new line is the wait's */
        int stops = (includeClose && closed) || start[i] == 2;
        i += n;
        if (!stops) continue;
        count++;
        if (start + i < at || (start + i == at && !resting)) ++*before;
    }
    return count;
}

int gameTextWaits(const uint8_t* start, const uint8_t* at, int resting, int* before) {
    return countStops(start, at, resting, 1, before);
}

int gameTextPageBreaks(const uint8_t* start, const uint8_t* at, int* before) {
    return countStops(start, at, 0, 0, before);
}

int gameTextLinesUnder(const uint8_t* start, int rows, int last) {
    enum { LINES = 64, NAMES = 0x17F8 }; /* the escapes that print something: names, numbers */
    uint8_t inked[LINES] = {0};
    int line = 0, count = 0, size = bytesAt(start, 4096);
    for (int i = 0; i < size && start[i] != 0 && start[i] != 3;) {
        int c = start[i], next = i + 1 < size ? start[i + 1] : 0, n = 1, first, end;
        if (c == 1) {
            if (++line == LINES) return 0;
        } else if (c == 2) { /* after the wait the window is empty */
            memset(inked, 0, sizeof inked);
            line = 0;
            n = next == 1 ? 2 : 1;
        } else if (c == 0x0F) {
            n = gtEscapeLength(next);
            if (n == 0 || next == 2 || next == 0x0D) break; /* never got past; closed */
            if (next < 16 && (NAMES >> next & 1)) inked[line] = 1;
        } else if (c == 0xFF && next == 0xFF) {
            inked[line] = 1;
            n = 2;
        } else if (c >= 0x10 && i + 1 < size) {
            const u16* g = textGlyph(start + i, &n);
            if (g == NULL) break;
            inked[line] |= gtGlyphInk(g, &first, &end) != 0;
        }
        i += n;
    }
    if (line >= rows) last += line + 1 - rows;
    for (int k = last + 1; k <= line; k++) count += k >= 0 && inked[k];
    return count;
}

int gameTextSourceIs(int c, const char* source) {
    gameTextInit();
    if (c < 0 || c >= GT_CATEGORIES) return 0;
    switch (cfg.source[c]) {
    case GT_SOURCE_DISC: return !strcmp(source, "disc");
    case GT_SOURCE_OTHER: return !strcmp(source, "other");
    case GT_SOURCE_IMAGE: return !strcmp(source, "image");
    default: return !strncmp(source, "pack:", 5) && !strcmp(source + 5, cfg.pack[c]);
    }
}

u8* pcGameTextString(u8* table, s32 index) {
    noticeDiscs();
    unsigned scope;
    u8* s = sourceString(table, index, &scope, 1);
    s = namedTableString(table, index, scope, s);
    noteLine(table, index, s, scope);
    return s;
}

u8* pcGameTextItemDescription(u8* table, s32 index, s32 member) {
    if (index < 57 || index > 59) return getDialogParamPointer(table, index);

    noticeDiscs();
    u8* disc = table + rd16(table + 4 + index * 2);
    int source = sourceUsed(GT_MENUS);
    if (source == GT_SOURCE_PACK) {
        /* Both tables contain the Hob descriptions, so use the caller's member
         * to select the pack entry even if their fingerprints are identical. */
        const GtKey key = {GT_KIND_MENU, 2, member};
        u8* replacement = counted(GT_MENUS, tablePackString(&key, currentDisc(), GT_MENUS, index));
        if (replacement != NULL && *replacement != 0)
            return namedTableString(table, index, GT_SCOPE_MENUS, replacement);
    } else if (pcGameTextOn) {
        u8* replacement = pcGameTextString(table, index);
        if (replacement != NULL && *replacement != 0) return replacement;
    }
#if VERSION_JP
    if (pcGameplayOriginalBugFixes()) {
        static const char* const descriptions[] = {
            "ＨＰ回復(50)（非戦闘中)",
            "ＨＰ回復(150)（非戦闘中)",
            "ＨＰ回復(500)（非戦闘中)",
        };
        const char* description = descriptions[index - 57];
        uint64_t key = fnv(FNV_START, "hob", 3);
        key = fnv(key, description, strlen(description));
        u8* fixed = arenaFind(key);
        if (fixed == NULL) {
            GtEncode enc = { .to = runningFont() };
            if (enc.to == NULL) return disc;
            enc.toUni = gtFontUnicode("JP", &enc.toUniCount);
            uint8_t codes[64];
            int length = gtPackEncode(description, &enc, codes, sizeof(codes));
            fixed = arenaAdd(key, codes, length, NULL);
        }
        if (fixed != KEPT_TEXT) return fixed;
    }
#endif
    return disc;
}

s32 pcGameTextFitWidth(u8* table, s32 index, s32 width, s32 most) {
    if (pcGameTextDiscDialogue()) return width;
    /* the table's first u16 is its last entry's number (getDialogParam0) */
    noticeDiscs();
    gtNamesSetDisc(namesRelease());
    if (!gtNamesActive() || table == NULL || table != rawFieldDialogBundle || index < 0 || index > rd16(table) ||
        width <= 0)
        return width;
    unsigned scope;
    u8* s = sourceString(table, index, &scope, 0);
    u8* text = s != NULL ? s : table + rd16(table + 4 + index * 2);
    u8* named = namesText(text, scope);
    /* a longer name widens the window as much as it lengthens the text's longest line, no more: a text that ran
     * past its window (the printer breaks it) keeps doing so */
    GtLayout native = {0, GT_WINDOWS_NATIVE, 0, 0};
    /* A <name> reference can grow even when no literal in the line changed. */
    Measure original = {.savedNames = 1};
    measureText(&original, text, 0);
    int was = original.units, now = measuredWidth(named, &native);
    int want = SDL_min(now - SDL_max(0, was - width), most);
    if (want <= width) return width;
    if (logOn > 0)
        fprintf(stderr, "gametext: names: window width %d, was %d (the text's widest line %d, now %d)\n", want,
                (int)width, was, now);
    return want;
}

s32 pcGameTextBattleWindow(u8* table, s32 line, s32 width, s32 most, s32* rows) {
    if (cfg.source[GT_DIALOGUE] == GT_SOURCE_DISC || table == NULL || line < 0 || line > rd16(table) || width <= 0)
        return width;
    noticeDiscs();
    unsigned scope;
    u8* text = sourceString(table, line, &scope, 0);
    if (text == NULL) return width;
    text = namedTableString(table, line, scope, text);
    const ArenaText* entry = arenaAt(text);
    GtLayout layout = {0};
    if (entry != NULL) {
        layout.proportional = entry->proportional;
        layout.spacing = entry->spacing;
        layout.space = entry->space;
    }
    int need = measuredWidth(text, &layout);
    width = SDL_max(width, SDL_min(need, most));
    if (rows != NULL && *rows < 4) {
        int lines = measuredLines(text, &layout, width);
        *rows = SDL_max(*rows, SDL_min(lines, 4));
    }
    return width;
}

/* The origin and size must be settled before the first animation step.
 * Room dialogue already uses the other release's size (pcGameTextWindow).
 * Only consult a battle event's paired script if its text really split. */
s32 pcGameTextBoxWidth(u8* table, s32 line, s32 width, s32 most, s32 battle) {
    if (!table || width >= most || cfg.source[GT_DIALOGUE] == GT_SOURCE_DISC || !settingsGet("text_swap_return"))
        return width;
    unsigned scope;
    const u8* text = sourceString(table, line, &scope, 0);
    char source[80];
    GtLayout layout = {0};
    if (!text || !gtLiveSource(text, source, &layout)) return width;
    SecondValues values = {0};
    SecondLine all;
    if (battle) {
        if (!gameTextSecondTable(source, SECOND_BATTLE, line, &values, &all)) return width;
    } else if (!gameTextSecondLine(source, currentDisc(), fieldMapNumber & 0x3FFF, line, &values, &all)) return width;
    int need = gtLiveNeed(&all, width, &layout);
    if (need <= width || need > most) return width;
    if (cfg.source[GT_DIALOGUE] == GT_SOURCE_OTHER) {
        int paired = 0;
        if (battle) {
            KnownTable* k = knownTable(table);
            if (k) paired = gtLiveBattlePair(sourceImage(SRC_OTHER, k->disc), k->key.member, line);
        } else paired = pcGameTextWindow(table, line, 0);
        if (paired >= need && paired <= most) return paired;
    }
    return need;
}

s32 pcGameTextWindowOverridesScript(u8* table, s32 index) {
    if (pcGameTextDiscDialogue()) return 0;
    if (sourceUsed(GT_DIALOGUE) == GT_SOURCE_IMAGE) {
        GtImage* im = sourceImage(sourceOf(GT_DIALOGUE), currentDisc());
        return (gtImageAtelierFrench(im) || gtImageJ2cChinese(im) || gtImageMegeraRussian(im)) &&
               pcGameTextWindow(table, index, 0) >= 0;
    }
    if (cfg.source[GT_DIALOGUE] != GT_SOURCE_PACK) return 0;
    GtPack* pack = categoryPack(GT_DIALOGUE);
    if (pack == NULL) return 0;
    GtLayout layout;
    gtPackLayout(pack, &layout);
    return (layout.windows == GT_WINDOWS_PACK || layout.windows == GT_WINDOWS_GROW) &&
           pcGameTextWindow(table, index, 0) >= 0;
}

u8* pcGameTextWorldPlaces(u8* table) {
    u32* bundle = getTextBundle(); /* u32 count, then each member's offset from the bundle's start */
    if (table == NULL || bundle == NULL || bundle[0] < GT_J2C_WORLD_MEMBER ||
        !gtImageJ2cChinese(retailImage(currentDisc())))
        return table;
    return (u8*)bundle + bundle[GT_J2C_WORLD_MEMBER];
}

s32 pcGameTextTallWindows(s32 supplied) {
    if (!supplied) return discTallWindows;
    return sourceUsed(GT_DIALOGUE) == GT_SOURCE_IMAGE && gtImageMegeraRussian(sourceImage(sourceOf(GT_DIALOGUE), currentDisc()));
}

s32 pcGameTextWindow(u8* table, s32 index, s32 which) {
    if (pcGameTextDiscDialogue()) return -1;
    int source = sourceUsed(GT_DIALOGUE);
    if (source == GT_SOURCE_DISC) return -1;
    FieldText* f = currentField(table);
    if (f == NULL || index < 0 || index > rd16(table)) return -1;
    GtLayout layout;
    u8* codes;
    int v;
    int disc = table[rd16(table) * 2 + 6 + index * 2 + (which ? 1 : 0)];
    if (source == GT_SOURCE_OTHER || source == GT_SOURCE_IMAGE) {
        SourceTable* s = fieldSource(f, sourceOf(GT_DIALOGUE));
        if (s == NULL || s->wh == NULL || index >= s->table.count) return -1;
        /* only with its text: a text the source could not give keeps its size */
        codes = sourceText(s, index, -1);
        if (codes == NULL) return -1;
        v = s->wh[index * 2 + (which ? 1 : 0)];
        layout = s->layout;
        if (layout.windows != GT_WINDOWS_GROW) return v;
    } else if (source == GT_SOURCE_PACK) {
        char key[64];
        int w = 0, h = 0;
        snprintf(key, sizeof(key), "field/%d/%d/%d", f->disc, f->field, (int)index);
        const char* text = packFind(GT_DIALOGUE, key, &w, &h);
        codes = text != NULL ? packEncoded(GT_DIALOGUE, text, 1) : NULL;
        if (codes == NULL) return -1;
        GtPack* pack = categoryPack(GT_DIALOGUE);
        gtPackLayout(pack, &layout);
        v = which ? h : w;
        if (v < 0 || v > 255) v = disc;
        if (layout.windows == GT_WINDOWS_SOURCE) return v;
        if (layout.windows == GT_WINDOWS_NATIVE) {
            /* the disc's size; a pack of the other release: that release's (as its disc gives) */
            return !SDL_strcasecmp(gtPackRegion(pack), OTHER_REGION) ? v : -1;
        }
    } else {
        return -1;
    }
    if (layout.windows == GT_WINDOWS_GROW && v > 0) {
        int need = which ? measuredLines(codes, &layout, 0) : measuredWidth(codes, &layout);
        if (need > v) v = need;
    }
    /* 55 width units leave room for a portrait; the VRAM band holds 7 lines. */
    v = SDL_min(v, SDL_max(disc, which ? 7 : 55));
    if (logOn > 0) fprintf(stderr, "gametext: window %s %d (disc %d)\n", which ? "height" : "width", v, disc);
    return v;
}

/* ---- export ------------------------------------------------------------------------------ */

static int otherFieldFits(int disc, int field, void* user) {
    (void)user;
    GtImage* r = retailImage(disc);
    GtImage* o = otherImage(disc);
    return r != NULL && o != NULL && gtSameDialogue(r, o, field);
}

static int imageFieldFits(int disc, int field, void* user) {
    (void)user;
    GtImage* r = retailImage(disc);
    GtImage* t = textImage(disc);
    return r != NULL && t != NULL && gtSameDialogue(r, t, field);
}

/* A source's table numbers its texts as this release's table of that key
 * does (gtTableFits), on that disc or else the other; a table this release
 * does not have goes in (nothing asks for it). */
static int tableFits(int disc, const GtKey* key, const GtTable* table, void* user) {
    (void)user;
    buildKnown();
    const KnownTable* found = NULL;
    for (int i = 0; i < knownCount; i++) {
        const KnownTable* k = &known[i];
        if (k->key.kind != key->kind || k->key.file != key->file || k->key.member != key->member) continue;
        if (found == NULL || k->disc == disc) found = k;
    }
    if (found == NULL || gtTableFits(found->entries, table)) return 1;
    char name[64];
    gtKeyName(key, disc, name, sizeof(name));
    fprintf(stderr, "gametext: %s left out (%d entries, this release's %d)\n", name, table->count, found->entries);
    return 0;
}

typedef struct {
    char path[4096], name[160];
} NewPack;

/* Where a new pack goes: <dir>/<first>, or when anything has that name already the first free of <first>-2, -3...,
 * its name with the same number: what is there is never written to. A pack keeps 63 characters of its id and 127
 * bytes of its name (GtPack), the number within them. 0 and why: no name is free, or `id` cannot hold it. */
static int newPack(const char* dir, const char* first, const char* name, char* id, size_t idSize, NewPack* to,
                   char* why, size_t size) {
    for (int n = 1; n <= 999; n++) {
        char number[8] = "";
        if (n > 1) snprintf(number, sizeof(number), "-%d", n);
        int length = snprintf(id, idSize, "%s%s", first, number);
        if (length >= 64 || length >= (int)idSize) break;
        if (snprintf(to->path, sizeof(to->path), "%s/%s", dir, id) >= (int)sizeof(to->path)) break;
        if (SDL_GetPathInfo(to->path, NULL)) continue;
        size_t at = SDL_utf8strlcpy(to->name, name, n > 1 ? 128 - strlen(number) : sizeof(to->name));
        if (n > 1) snprintf(to->name + at, sizeof(to->name) - at, " %d", n);
        SDL_CreateDirectory(dir);
        return 1;
    }
    snprintf(why, size, "No folder name left for a pack %s in %s.", first, dir);
    return 0;
}

/* The text images' text as a private pack with their own font (gametext.h). */
static int exportTextImage(char* id, size_t idSize, char* why, size_t size) {
    GtImage* d1 = textImage(1);
    GtImage* d2 = textImage(2);
    GtImage* any = d1 ? d1 : d2;
    const char* dir = gtPackDir();
    if (dir == NULL) {
        snprintf(why, size, "No pack folder (XG_PACK_DIR=none, or no save folder).");
        return 0;
    }
    if (any == NULL) {
        snprintf(why, size, "%s", sources[SRC_IMAGE].why[0][0] ? sources[SRC_IMAGE].why[0] : "No text image (text_image1).");
        return 0;
    }
    /* the characters by the original font of the image's release: the
     * glyphs the patch kept or redrew in place are known, its new ones <g:N> */
    const char* region = gtImageRegion(any);
    const GtFont* base = NULL;
    const uint16_t* baseUni = NULL;
    int baseCount = 0;
    if (!strcmp(region, OTHER_REGION)) {
        if (otherFontReady()) base = &fonts.src[SRC_OTHER].font;
    } else {
        base = runningFont();
    }
    baseUni = gtFontUnicode(region, &baseCount);
    GtFont own;
    int ownSize = 0;
    uint8_t* ownData = NULL;
    if (base == NULL) { /* no original to compare with: the image's font by its own places */
        ownData = gtImageFont(any, &ownSize);
        if (ownData != NULL && gtFontParse(ownData, ownSize, &own)) base = &own;
    }
    if (base == NULL) {
        free(ownData);
        snprintf(why, size, "Cannot read a font to compare %s's with.", gtImagePath(any));
        return 0;
    }
    /* the pack's id: "image-" and the image's file name */
    const char* path = gtImagePath(any);
    const char* file = strrchr(path, '/');
    file = file ? file + 1 : path;
    char stem[48];
    int n = 0;
    for (const char* p = file; *p && *p != '.' && n < (int)sizeof(stem) - 1; p++) {
        stem[n++] = (char)(SDL_isalnum((unsigned char)*p) ? SDL_tolower((unsigned char)*p) : '-');
    }
    stem[n] = '\0';
    char first[64], name[160];
    snprintf(first, sizeof(first), "image-%s", n ? stem : "patch");
    snprintf(name, sizeof(name), "Text image %s", file);
    const GtExportFilter filter = {imageFieldFits, tableFits, NULL};
    NewPack to;
    int ok = newPack(dir, first, name, id, idSize, &to, why, size) &&
             gameTextExportImage(d1, d2, base, baseUni, baseCount, to.path, to.name, &filter, why, size);
    free(ownData);
    return ok;
}

int gameTextExportPack(int which, char* id, size_t idSize, char* why, size_t size) {
    gameTextInit();
    if (which == 2) {
        if (!exportTextImage(id, idSize, why, size)) return 0;
        char packPath[4096];
        snprintf(packPath, sizeof(packPath), "%s/%s", gtPackDir(), id);
        int pictures = gtPictureExport(textImage(1), textImage(2), packPath, 1);
        if (pictures < 0) {
            snprintf(why, size, "Cannot export the text image's picture geometry and palettes.");
            return 0;
        }
        if (pictures > 0) {
            size_t n = strlen(why);
            if (n > 0 && why[n - 1] == '.') why[n - 1] = '\0';
            snprintf(why + strlen(why), size - strlen(why), "; %d pictures.", pictures);
        }
        return 1;
    }
    GtImage* d1 = which ? otherImage(1) : retailImage(1);
    GtImage* d2 = which ? otherImage(2) : retailImage(2);
    const char* dir = gtPackDir();
    if (dir == NULL) {
        snprintf(why, size, "No pack folder (XG_PACK_DIR=none, or no save folder).");
        return 0;
    }
    GtImage* any = d1 ? d1 : d2;
    if (any == NULL) {
        snprintf(why, size, "%s", which ? other.why[0] : "No disc image of this release to read.");
        return 0;
    }
    const char* region = gtImageRegion(any);
    int jp = !strcmp(region, "JP");
    NewPack to;
    if (!newPack(dir, jp ? "jp-ja" : "us-en", jp ? "JP text" : "US text", id, idSize, &to, why, size)) return 0;
    const GtExportFilter filter = {otherFieldFits, tableFits, NULL};
    if (!gameTextExport(d1, d2, to.path, to.name, which ? &filter : NULL, why, size)) return 0;
    /* this release's pictures with text too (the other release's are cut
     * by its own sprite tables: they would not fit this one's) */
    int pictures = which ? 0 : gtPictureExport(d1, d2, to.path, 0);
    if (pictures > 0) {
        size_t n = strlen(why);
        if (n > 0 && why[n - 1] == '.') why[n - 1] = '\0';
        snprintf(why + strlen(why), size - strlen(why), "; %d pictures.", pictures);
    }
    return 1;
}

int gameTextPackLayout(int c, GtLayout* out) {
    gameTextInit();
    if (c < 0 || c >= GT_CATEGORIES || cfg.source[c] != GT_SOURCE_PACK) return 0;
    GtPack* p = categoryPack(c);
    if (p == NULL) return 0;
    gtPackLayout(p, out);
    return 1;
}

const char* gameTextStatus(int c) {
    gameTextInit();
    if (c < 0 || c >= GT_CATEGORIES) return "";
    char* s = cfg.status[c];
    switch (cfg.source[c]) {
    case GT_SOURCE_DISC:
        snprintf(s, sizeof(cfg.status[c]), "The disc's text.");
        break;
    case GT_SOURCE_OTHER: {
        int d = currentDisc();
        GtImage* o = otherImage(d);
        if (o == NULL) snprintf(s, sizeof(cfg.status[c]), "%s", other.why[d - 1]);
        else snprintf(s, sizeof(cfg.status[c]), "%s Disc %d: %s", OTHER_REGION, d, gtImagePath(o));
        break;
    }
    case GT_SOURCE_IMAGE: {
        int d = currentDisc();
        GtImage* t = textImage(d);
        if (t == NULL) snprintf(s, sizeof(cfg.status[c]), "%s", sources[SRC_IMAGE].why[d - 1]);
        else snprintf(s, sizeof(cfg.status[c]), "Text image (%s Disc %d): %s", gtImageRegion(t), d, gtImagePath(t));
        break;
    }
    case GT_SOURCE_PACK:
        categoryPack(c);
        snprintf(s, sizeof(cfg.status[c]), "%s", packs[c].why);
        break;
    default:
        snprintf(s, sizeof(cfg.status[c]), "Not available yet: the disc's text.");
        break;
    }
    return s;
}
