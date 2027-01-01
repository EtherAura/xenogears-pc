/* Independent display-copy appearance; native VRAM is never changed. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>
#include "gpu.h"
#include "texture.h"
#include "portrait_pack.h"
#include "pc_wide.h"
#include "system/settings.h"

static const char* const keys[PC_TEX_CLASSES]={
    "texture_filter_3d","texture_filter_sprite","texture_filter_hud","texture_filter_text",
    "texture_filter_portrait","texture_filter_battle_portrait","texture_filter_icon",
    "texture_filter_battle_hud",NULL,"texture_filter_menu_portrait",NULL,NULL
};
static const char* const choiceKeys[PC_TEX_CLASSES]={
    "texture_style_3d","texture_style_sprite","texture_style_hud","texture_style_text",
    NULL,NULL,"texture_style_icon","texture_style_battle_hud",NULL,NULL,NULL,NULL
};
static const char* const names[]={"nearest","linear","edge"};
static const char* const choices[]={"original","linear","edge","upscale2x","upscale4x","pack","glyphs","cel2x","cel4x","cel8x"};
static const char* const labels[PC_TEX_CLASSES]={
    "3D textures","Sprites","HUD","Text","Dialogue portraits","Battle portraits","Battle icons","Battle HUD",
    NULL,"Menu portraits",NULL,"Battle sprites"
};
static const char* const preSlugs[PC_TEX_CLASSES]={
    "3d","sprite","hud","text","portrait","battle_portrait","icon","battle_hud","battle_text","menu_portrait",NULL,"battle_sprite"
};
static const char* const preLabels[PC_TEX_CLASSES]={
    "3D environments & models","Field sprites","HUD","Text","Dialogue portraits","Battle portraits",
    "Battle icons","Battle HUD","Battle text","Menu portraits",NULL,"Battle sprites"
};
static const char* const pixelateNames[PRE_PIXELATE_COUNT]={"off","1x","2x","4x"};
static const char* const blurNames[PRE_BLUR_COUNT]={"nearest","bilinear","soft","soft_strong"};
static const char* const ps1ColorNames[PRE_PS1_COLOR_COUNT]={"off","subtle","authentic"};
static const char preEdgeSnapKey[]="pre_3d_edge_snap";
static const char* const hudKeys[]={"hud_upscale","battle_hud_upscale"};
static const char interfaceKey[] = "texture_filter_interface";
static int loaded,filters[PC_TEX_CLASSES],appearance[PC_TEX_CLASSES],hudUpscale[2];
static int interfaceFilter;
static int prePixelate[PC_TEX_CLASSES],preBlur[PC_TEX_CLASSES],prePs1Color[PC_TEX_CLASSES];
static int preEdgeSnap3d=0;
static int preAnyActive=0, preEverActive=0;
static int battleTextFollows; /* its look is Text's (followBattleText) */
/* Smooth motion / scene raster refresh (weak so standalone CPU tests link without them). */
extern void hiresPreRasterWillChange(void) __attribute__((weak));
extern void hiresPreModifierChanged(int rasterChanged) __attribute__((weak));
static void recomputePreAnyActive(void) {
    int any = 0;
    for (int k = 0; k < PC_TEX_CLASSES; ++k) {
        if (preSlugs[k] && (prePixelate[k] || preBlur[k] || prePs1Color[k])) { any = 1; break; }
    }
    __atomic_store_n(&preAnyActive, any, __ATOMIC_RELEASE);
    if (any) __atomic_store_n(&preEverActive, 1, __ATOMIC_RELEASE);
}
static int pre3dRasterOf(int pix3d, int blur3d, int edgeSnap) {
    if (!edgeSnap || blur3d != PRE_BLUR_NEAREST) return 0;
    return pix3d == PRE_PIXELATE_1X ? 1 : pix3d == PRE_PIXELATE_2X ? 2 : pix3d == PRE_PIXELATE_4X ? 4 : 0;
}
/* A legacy category frozen with more than one enhancement keeps all of them
 * (xg-j85.9): the pack ahead of its upscale or glyphs, its filter, and for
 * text a battle upscale other than the field one. Written after the choice,
 * e.g. texture_style_hud=upscale2x+pack+linear. An explicit choice clears
 * them. */
static int mixPack[PC_TEX_CLASSES],mixFilter[PC_TEX_CLASSES],battleTextScale=-1;
static void clearMix(int k) {mixPack[k]=mixFilter[k]=0;if(k==PC_TEX_TEXT)battleTextScale=-1;}
static void parseStyle(int k,const char* s) {
    char text[96],*save=NULL;
    if(!s || strlen(s)>=sizeof(text))return;
    SDL_strlcpy(text,s,sizeof(text));
    int a=-1,pack=0,filter=0,battle=-1;
    for(char* t=SDL_strtok_r(text,"+",&save);t;t=SDL_strtok_r(NULL,"+",&save)) {
        int known=0;
        if(a<0) {for(int i=0;i<10;i++)if(!SDL_strcasecmp(t,choices[i])){a=i;known=1;}}
        else if(!SDL_strcasecmp(t,"pack"))pack=known=1;
        else if(!SDL_strcasecmp(t,"linear") || !SDL_strcasecmp(t,"edge"))filter=t[0]=='l' || t[0]=='L'?1:2,known=1;
        else if(k==PC_TEX_TEXT && !SDL_strcasecmp(t,"battle-original"))battle=0,known=1;
        else if(k==PC_TEX_TEXT && !SDL_strcasecmp(t,"battle-upscale2x"))battle=2,known=1;
        else if(k==PC_TEX_TEXT && !SDL_strcasecmp(t,"battle-upscale4x"))battle=4,known=1;
        if(!known)return; /* unknown: the legacy options apply */
    }
    if(a<0)return;
    appearance[k]=a;mixPack[k]=pack;mixFilter[k]=filter;if(k==PC_TEX_TEXT)battleTextScale=battle;
}
static int packChosen(void);
static int filterClass(int k) {
    return k==PC_TEX_BATTLE_TEXT?PC_TEX_TEXT:
           k==PC_TEX_MENU_THUMB_PORTRAIT?PC_TEX_MENU_PORTRAIT:
           k==PC_TEX_BATTLE_SPRITE?PC_TEX_SPRITE:k;
}
static int preClass(int k) {
    return k==PC_TEX_MENU_THUMB_PORTRAIT?PC_TEX_MENU_PORTRAIT:k;
}
static int textUsesGlyphs(void) {return textureUseGlyphs(PC_TEX_TEXT);}
static int readChoice(const char* key,const char* const* list,int count) {
    const char* value=settingsGet(key);
    for(int i=0;value && i<count;i++) if(!SDL_strcasecmp(value,list[i])) return i;
    return 0;
}
static int readFilter(const char* key) {
    return readChoice(key, names, TEXTURE_FILTER_COUNT);
}

/* A battle's words had Text's look before Battle text had settings. Without
 * any of its three keys all of it has that look, never the Battle HUD's: the
 * Enhanced presets smooth the HUD beside crisp text. */
static const char* const battleTextKeys[]={"pre_pixelate_battle_text","pre_blur_battle_text","pre_ps1_color_battle_text"};
static void followBattleText(void) {
    battleTextFollows=!settingsGet(battleTextKeys[0]) && !settingsGet(battleTextKeys[1]) && !settingsGet(battleTextKeys[2]);
    if(!battleTextFollows)return;
    prePixelate[PC_TEX_BATTLE_TEXT]=prePixelate[PC_TEX_TEXT];
    preBlur[PC_TEX_BATTLE_TEXT]=preBlur[PC_TEX_TEXT];
    prePs1Color[PC_TEX_BATTLE_TEXT]=prePs1Color[PC_TEX_TEXT];
}
/* Before the first change of any look: what Battle text shows becomes its own
 * setting, so that a change of Text leaves it alone. */
static void keepBattleText(void) {
    if(!battleTextFollows)return;
    battleTextFollows=0;
    settingsSet(battleTextKeys[0],pixelateNames[prePixelate[PC_TEX_BATTLE_TEXT]]);
    settingsSet(battleTextKeys[1],blurNames[preBlur[PC_TEX_BATTLE_TEXT]]);
    settingsSet(battleTextKeys[2],ps1ColorNames[prePs1Color[PC_TEX_BATTLE_TEXT]]);
}

static void readSettings(void) {
    for(int k=0;k<PC_TEX_CLASSES;k++) {
        appearance[k]=-1;clearMix(k);
        prePixelate[k]=PRE_PIXELATE_OFF;preBlur[k]=PRE_BLUR_NEAREST;prePs1Color[k]=PRE_PS1_COLOR_OFF;
        if(preSlugs[k]) {
            char key[64],about[400];
            snprintf(key,sizeof(key),"pre_pixelate_%s",preSlugs[k]);
            snprintf(about,sizeof(about),"%s pre-shader pixelation grid: off (full, default), 1x (PS1), 2x (hi-bit) or 4x; upstream of shader presets",preLabels[k]);
            settingsDescribe(key,about);
            prePixelate[k]=readChoice(key,pixelateNames,PRE_PIXELATE_COUNT);
            snprintf(key,sizeof(key),"pre_blur_%s",preSlugs[k]);
            snprintf(about,sizeof(about),"%s pre-shader blur/filter: nearest (crisp/ink-snap, default), bilinear, soft or soft_strong; combines with pixelate or full resolution",preLabels[k]);
            settingsDescribe(key,about);
            preBlur[k]=readChoice(key,blurNames,PRE_BLUR_COUNT);
            snprintf(key,sizeof(key),"pre_ps1_color_%s",preSlugs[k]);
            snprintf(about,sizeof(about),"%s pre-shader PS1 colour finish: off (default), subtle or authentic (RGB555 + 4x4 ordered dither)",preLabels[k]);
            settingsDescribe(key,about);
            prePs1Color[k]=readChoice(key,ps1ColorNames,PRE_PS1_COLOR_COUNT);
        }
        if(!keys[k])continue;
        char about[400];
        snprintf(about,sizeof(about),"%s filter%s%s: nearest (default), linear (transparent edges) or edge (resolution-aware "
                 "pixel-art edges); enhanced display copy only",labels[k],choiceKeys[k]?" while absent from ":"",choiceKeys[k]?choiceKeys[k]:"");
        settingsDescribe(keys[k],about);
        filters[k] = readFilter(keys[k]);
        if(choiceKeys[k]) {
            int hud=k==PC_TEX_HUD || k==PC_TEX_BATTLE_HUD || k==PC_TEX_ICON;
            /* settings.c keeps a comment's first 297 characters */
            snprintf(about,sizeof(about),"%s appearance: %s. The menu's first change keeps legacy options as +pack, +linear or +edge%s. "
                     "Absent: texture_filter_*, hud_upscale, text_glyphs and texture_pack apply",labels[k],
                     hud?"original, linear, edge, upscale2x, upscale4x, pack, cel2x, cel4x or cel8x":
                     k==PC_TEX_TEXT?"original, linear, edge, upscale2x, upscale4x, pack or glyphs":k==PC_TEX_SPRITE?"original, linear, edge, pack or cel8x (the field sprite cel library)":k==PC_TEX_3D?"original, linear, edge, pack or cel8x (the field texture library)":"original, linear, edge or pack",
                     k==PC_TEX_TEXT?" (also +battle-original/-upscale2x/-upscale4x)":"");
            settingsDescribe(choiceKeys[k],about);
            parseStyle(k,settingsGet(choiceKeys[k]));
        }
    }
    followBattleText();
    settingsDescribe(preEdgeSnapKey,"Snap 3D polygon edges to the 3D pixelation grid when 3D pixelate is active with Nearest (Ink-Snap): 0 off (default), 1 on");
    preEdgeSnap3d=settingsBool(preEdgeSnapKey,0)!=0;
    recomputePreAnyActive();
    for(int i=0;i<2;i++) {
        settingsDescribe(hudKeys[i],"Legacy faithful HUD upscale: 0 original (default), 2 or 4");
        int n=settingsInt(hudKeys[i],0);hudUpscale[i]=n==2 || n==4?n:0;
    }
    settingsDescribe(interfaceKey, "In-game interface artwork filter: nearest (default), linear or edge");
    interfaceFilter = readFilter(interfaceKey);
}

static void load(void) {
    if(__atomic_load_n(&loaded, __ATOMIC_ACQUIRE))return;
    textureGlyphPolicy(textUsesGlyphs);
    readSettings();
    __atomic_store_n(&loaded, 1, __ATOMIC_RELEASE);
}

void textureAppearanceReload(void) {
    load();
    int oldPix[PC_TEX_CLASSES], oldBlur[PC_TEX_CLASSES], oldPs1[PC_TEX_CLASSES];
    memcpy(oldPix, prePixelate, sizeof(oldPix));
    memcpy(oldBlur, preBlur, sizeof(oldBlur));
    memcpy(oldPs1, prePs1Color, sizeof(oldPs1));
    int oldEdge = preEdgeSnap3d;
    int oldRaster = pre3dRasterOf(oldPix[PC_TEX_3D], oldBlur[PC_TEX_3D], oldEdge);
    int nextPix3d = readChoice("pre_pixelate_3d", pixelateNames, PRE_PIXELATE_COUNT);
    int nextBlur3d = readChoice("pre_blur_3d", blurNames, PRE_BLUR_COUNT);
    int nextEdge = settingsBool(preEdgeSnapKey, 0) != 0;
    int rasterChanged = oldRaster != pre3dRasterOf(nextPix3d, nextBlur3d, nextEdge);
    if (rasterChanged && hiresPreRasterWillChange) hiresPreRasterWillChange();
    readSettings();
    int changed = oldEdge != preEdgeSnap3d ||
                  memcmp(oldPix, prePixelate, sizeof(oldPix)) != 0 ||
                  memcmp(oldBlur, preBlur, sizeof(oldBlur)) != 0 ||
                  memcmp(oldPs1, prePs1Color, sizeof(oldPs1)) != 0;
    if (changed && hiresPreModifierChanged) hiresPreModifierChanged(rasterChanged);
}

int textureInterfaceFilter(void) { load(); return interfaceFilter; }

void textureSetInterfaceFilter(int filter) {
    if (filter < 0 || filter >= TEXTURE_FILTER_COUNT) return;
    load();
    interfaceFilter = filter;
    settingsSet(interfaceKey, names[filter]);
    settingsSave();
}
static int legacyHudScale(int k) {
    if(k==PC_TEX_HUD || k==PC_TEX_TEXT)return hudUpscale[0];
    if(k==PC_TEX_BATTLE_HUD || k==PC_TEX_BATTLE_TEXT || k==PC_TEX_ICON)return hudUpscale[1];
    return 0;
}
int textureHudUpscale(int battle) {load();return hudUpscale[battle!=0];}
void textureSetHudUpscale(int battle,int scale) {
    load();if(scale!=0 && scale!=2 && scale!=4)return;
    int i=battle!=0,k=i?PC_TEX_BATTLE_HUD:PC_TEX_HUD;
    hudUpscale[i]=scale;appearance[k]=-1;clearMix(k);settingsSet(choiceKeys[k],"");
    settingsSetInt(hudKeys[i],scale);settingsSave();
}
int textureHudScale(int kind) {
    load();int k=filterClass(kind);if(k<0 || k>=PC_TEX_CLASSES)return 0;
    if(k==PC_TEX_TEXT && textureUseGlyphs(kind))return 0;
    int a=appearance[k];
    if(a<0)return legacyHudScale(kind);
    if(kind==PC_TEX_BATTLE_TEXT && battleTextScale>=0)return battleTextScale;
    return a==3?2:a==4?4:0;
}
int textureCelScale(int kind) {
    load();int k=filterClass(kind);
    if(k!=PC_TEX_HUD && k!=PC_TEX_BATTLE_HUD && k!=PC_TEX_ICON)return 0;
    return appearance[k]==7?2:appearance[k]==8?4:appearance[k]==9?8:0;
}
const char* textureFilterKey(int kind) {int k=filterClass(kind);return k>=0 && k<PC_TEX_CLASSES?keys[k]:NULL;}
int textureFilter(int kind) {
    load();int k=filterClass(kind);if(k<0 || k>=PC_TEX_CLASSES)return 0;
    /* Enhanced glyphs are discrete artwork, including legacy settings that
     * also requested a linear/edge filter. The shared policy covers replay. */
    if(k==PC_TEX_TEXT && textureUseGlyphs(kind))return TEXTURE_FILTER_NEAREST;
    if(PC_TEX_IS_PORTRAIT(kind) && portraitPackClassEnabled(kind))return TEXTURE_FILTER_NEAREST;
    int a=appearance[k];return a>=0?(a==1?1:a==2?2:mixFilter[k]):filters[k];
}
/* The turn column builds its enemy pictures from live sprites, even if
 * a pack supplies party portraits. The pack's Nearest override is for
 * its artwork alone. These generated pictures can always use Bilinear. */
int textureTurnPortraitFilter(void) {
    load();
    return filters[PC_TEX_BATTLE_PORTRAIT] == TEXTURE_FILTER_LINEAR ? TEXTURE_FILTER_LINEAR : TEXTURE_FILTER_NEAREST;
}
void textureSetFilter(int kind,int filter) {
    load();int k=filterClass(kind);
    if(k<0 || k>=PC_TEX_CLASSES || !keys[k] || filter<0 || filter>=TEXTURE_FILTER_COUNT)return;
    filters[k]=filter;appearance[k]=-1;clearMix(k);
    if(choiceKeys[k])settingsSet(choiceKeys[k],"");
    settingsSet(keys[k],names[filter]);settingsSave();
}
int textureAppearance(int kind) {
    load();int k=filterClass(kind);if(k<0 || k>=PC_TEX_CLASSES)return 0;
    if(appearance[k]>=0)return appearance[k];
    if(k==PC_TEX_TEXT && textureGlyphsEnabled())return 6;
    int n=legacyHudScale(kind);if(n)return n==2?3:4;
    if(!PC_TEX_IS_PORTRAIT(k) && packChosen())return 5;
    return filters[k];
}
void textureFreezeAppearances(void) {
    load();
    /* Preserve every other category's current choice before changing a
     * category or replacing the shared pack folder: exactly what the legacy
     * options draw (in the renderer's order: the pack, then glyphs or an
     * upscale, then the filter), not only the menu's one choice. */
    for(int k=0;k<PC_TEX_CLASSES;k++)if(choiceKeys[k] && appearance[k]<0) {
        int a=textureAppearance(k),scale=a==3?2:a==4?4:0;
        int pack=a!=5 && packChosen(),filter=a>=3 && a<=5?filters[k]:0;
        int battle=k==PC_TEX_TEXT && a!=6 && hudUpscale[1]!=scale?hudUpscale[1]:-1;
        appearance[k]=a;mixPack[k]=pack;mixFilter[k]=filter;if(k==PC_TEX_TEXT)battleTextScale=battle;
        char style[96];
        snprintf(style,sizeof(style),"%s%s%s%s%s",choices[a],pack?"+pack":"",filter?"+":"",filter?names[filter]:"",
                 battle<0?"":battle==2?"+battle-upscale2x":battle==4?"+battle-upscale4x":"+battle-original");
        settingsSet(choiceKeys[k],style);
    }
    settingsSave();
}
int textureSetAppearance(int kind,int mode) {
    load();int k=filterClass(kind);
    if(k<0 || k>=PC_TEX_CLASSES || !choiceKeys[k] || mode<0 || mode>9)return 0;
    if((mode==3 || mode==4) && k!=PC_TEX_HUD && k!=PC_TEX_BATTLE_HUD && k!=PC_TEX_TEXT && k!=PC_TEX_ICON)return 0;
    if(mode==6 && k!=PC_TEX_TEXT)return 0;
    if(mode>=7 && k!=PC_TEX_HUD && k!=PC_TEX_BATTLE_HUD && k!=PC_TEX_ICON && !(mode==9 && (k==PC_TEX_SPRITE || k==PC_TEX_3D)))return 0;
    textureFreezeAppearances();appearance[k]=mode;clearMix(k);
    filters[k]=mode==1?1:mode==2?2:0;
    settingsSet(choiceKeys[k],choices[mode]);settingsSet(keys[k],names[filters[k]]);
    if(k==PC_TEX_HUD || k==PC_TEX_BATTLE_HUD) {
        int i=k==PC_TEX_BATTLE_HUD;hudUpscale[i]=mode==3?2:mode==4?4:0;settingsSetInt(hudKeys[i],hudUpscale[i]);
    }
    if(k==PC_TEX_TEXT)textureSetGlyphs(mode==6);
    settingsSave();return 1;
}
/* A pack the user chose: their texture pack or a Beetle PSX HW pack (the legacy default applies either). */
static int packChosen(void) {return texturePackChosen() || texturePackBeetleEnabled();}
int textureUsePack(int kind) {
    load();int k=filterClass(kind);
    if(k<0 || k>=PC_TEX_CLASSES)return 0;
    if(PC_TEX_IS_PORTRAIT(k))return portraitClassUsesTexturePack(kind); /* portrait_set=texture-pack */
    return (appearance[k]<0 && packChosen()) || appearance[k]==5 || mixPack[k] || (k==PC_TEX_3D && appearance[k]==9); /* 3D Cel 8x: the field texture library; the legacy default only a chosen pack */
}
static int drawsPack(int k) {
    return (PC_TEX_IS_PORTRAIT(k) && portraitPackClassEnabled(k)) || (textureUsePack(k) && texturePackActive());
}
/* Auto follows the selection even during an F12 comparison. */
int texturePacksDrawn(void) {
    for(int k=0;k<PC_TEX_CLASSES;k++)if(drawsPack(k))return 1;
    return 0;
}
/* The display copy follows what is visible. The folders, their order and the categories
 * matter here, not the arrival of individual pictures from a background load. */
uint64_t textureVisiblePack(void) {
    if (!textureReplacementsShown()) return 0;
    unsigned kinds = 0;
    for (int k = 0; k < PC_TEX_CLASSES; ++k) if (drawsPack(k)) kinds |= 1u << k;
    if (!kinds) return 0;
    static unsigned lastKinds;
    static int lastFirst;
    static uint64_t lastPack, lastPortraits, revision;
    PortraitPackStats portraits;
    portraitPackStats(&portraits);
    uint64_t pack = texturePackGeneration();
    int first = texturePackBeetleFirst();
    if (kinds != lastKinds || first != lastFirst || pack != lastPack || portraits.generation != lastPortraits) {
        lastKinds = kinds;
        lastFirst = first;
        lastPack = pack;
        lastPortraits = portraits.generation;
        ++revision;
    }
    return revision;
}
int textureUseSpriteCel(int kind) {
    load();return filterClass(kind)==PC_TEX_SPRITE && appearance[PC_TEX_SPRITE]==9;
}
int textureUseGlyphs(int kind) {
    load();int k=filterClass(kind);
    return k==PC_TEX_TEXT && (appearance[k]<0?textureGlyphsEnabled():appearance[k]==6);
}

int texturePrePixelate(int kind) {
    load(); int k = preClass(kind);
    return k >= 0 && k < PC_TEX_CLASSES && preSlugs[k] ? prePixelate[k] : PRE_PIXELATE_OFF;
}
void textureSetPrePixelate(int kind, int mode) {
    load(); int k = preClass(kind);
    if (k < 0 || k >= PC_TEX_CLASSES || !preSlugs[k] || mode < 0 || mode >= PRE_PIXELATE_COUNT) return;
    if (prePixelate[k] == mode) return;
    keepBattleText();
    int oldRaster = pre3dRasterOf(prePixelate[PC_TEX_3D], preBlur[PC_TEX_3D], preEdgeSnap3d);
    int newRaster = k == PC_TEX_3D ? pre3dRasterOf(mode, preBlur[PC_TEX_3D], preEdgeSnap3d) : oldRaster;
    int rasterChanged = oldRaster != newRaster;
    if (rasterChanged && hiresPreRasterWillChange) hiresPreRasterWillChange();
    prePixelate[k] = mode;
    recomputePreAnyActive();
    char key[64]; snprintf(key, sizeof(key), "pre_pixelate_%s", preSlugs[k]);
    settingsSet(key, pixelateNames[mode]);
    settingsSave();
    if (hiresPreModifierChanged) hiresPreModifierChanged(rasterChanged);
}
int texturePreBlur(int kind) {
    load(); int k = preClass(kind);
    return k >= 0 && k < PC_TEX_CLASSES && preSlugs[k] ? preBlur[k] : PRE_BLUR_NEAREST;
}
void textureSetPreBlur(int kind, int mode) {
    load(); int k = preClass(kind);
    if (k < 0 || k >= PC_TEX_CLASSES || !preSlugs[k] || mode < 0 || mode >= PRE_BLUR_COUNT) return;
    if (preBlur[k] == mode) return;
    keepBattleText();
    int oldRaster = pre3dRasterOf(prePixelate[PC_TEX_3D], preBlur[PC_TEX_3D], preEdgeSnap3d);
    int newRaster = k == PC_TEX_3D ? pre3dRasterOf(prePixelate[PC_TEX_3D], mode, preEdgeSnap3d) : oldRaster;
    int rasterChanged = oldRaster != newRaster;
    if (rasterChanged && hiresPreRasterWillChange) hiresPreRasterWillChange();
    preBlur[k] = mode;
    recomputePreAnyActive();
    char key[64]; snprintf(key, sizeof(key), "pre_blur_%s", preSlugs[k]);
    settingsSet(key, blurNames[mode]);
    settingsSave();
    if (hiresPreModifierChanged) hiresPreModifierChanged(rasterChanged);
}
int texturePrePs1Color(int kind) {
    load(); int k = preClass(kind);
    return k >= 0 && k < PC_TEX_CLASSES && preSlugs[k] ? prePs1Color[k] : PRE_PS1_COLOR_OFF;
}
void textureSetPrePs1Color(int kind, int mode) {
    load(); int k = preClass(kind);
    if (k < 0 || k >= PC_TEX_CLASSES || !preSlugs[k] || mode < 0 || mode >= PRE_PS1_COLOR_COUNT) return;
    if (prePs1Color[k] == mode) return;
    keepBattleText();
    prePs1Color[k] = mode;
    recomputePreAnyActive();
    char key[64]; snprintf(key, sizeof(key), "pre_ps1_color_%s", preSlugs[k]);
    settingsSet(key, ps1ColorNames[mode]);
    settingsSave();
    if (hiresPreModifierChanged) hiresPreModifierChanged(0);
}
int texturePreEdgeSnap3d(void) { load(); return preEdgeSnap3d; }
void textureSetPreEdgeSnap3d(int on) {
    load(); int v = on != 0;
    if (preEdgeSnap3d == v) return;
    int oldRaster = pre3dRasterOf(prePixelate[PC_TEX_3D], preBlur[PC_TEX_3D], preEdgeSnap3d);
    int newRaster = pre3dRasterOf(prePixelate[PC_TEX_3D], preBlur[PC_TEX_3D], v);
    int rasterChanged = oldRaster != newRaster;
    if (rasterChanged && hiresPreRasterWillChange) hiresPreRasterWillChange();
    preEdgeSnap3d = v;
    settingsSetInt(preEdgeSnapKey, v);
    settingsSave();
    if (hiresPreModifierChanged) hiresPreModifierChanged(rasterChanged);
}
void textureSetAllPrePixelate(int mode) {
    load();
    if (mode < 0 || mode >= PRE_PIXELATE_COUNT) return;
    int any = 0;
    for (int k = 0; k < PC_TEX_CLASSES; ++k) if (preSlugs[k] && prePixelate[k] != mode) { any = 1; break; }
    if (!any) return;
    keepBattleText();
    int oldRaster = pre3dRasterOf(prePixelate[PC_TEX_3D], preBlur[PC_TEX_3D], preEdgeSnap3d);
    int newRaster = pre3dRasterOf(mode, preBlur[PC_TEX_3D], preEdgeSnap3d);
    int rasterChanged = oldRaster != newRaster;
    if (rasterChanged && hiresPreRasterWillChange) hiresPreRasterWillChange();
    for (int k = 0; k < PC_TEX_CLASSES; ++k) {
        if (!preSlugs[k]) continue;
        prePixelate[k] = mode;
        char key[64]; snprintf(key, sizeof(key), "pre_pixelate_%s", preSlugs[k]);
        settingsSet(key, pixelateNames[mode]);
    }
    recomputePreAnyActive();
    settingsSave();
    if (hiresPreModifierChanged) hiresPreModifierChanged(rasterChanged);
}
void textureSetAllPreBlur(int mode) {
    load();
    if (mode < 0 || mode >= PRE_BLUR_COUNT) return;
    int any = 0;
    for (int k = 0; k < PC_TEX_CLASSES; ++k) if (preSlugs[k] && preBlur[k] != mode) { any = 1; break; }
    if (!any) return;
    keepBattleText();
    int oldRaster = pre3dRasterOf(prePixelate[PC_TEX_3D], preBlur[PC_TEX_3D], preEdgeSnap3d);
    int newRaster = pre3dRasterOf(prePixelate[PC_TEX_3D], mode, preEdgeSnap3d);
    int rasterChanged = oldRaster != newRaster;
    if (rasterChanged && hiresPreRasterWillChange) hiresPreRasterWillChange();
    for (int k = 0; k < PC_TEX_CLASSES; ++k) {
        if (!preSlugs[k]) continue;
        preBlur[k] = mode;
        char key[64]; snprintf(key, sizeof(key), "pre_blur_%s", preSlugs[k]);
        settingsSet(key, blurNames[mode]);
    }
    recomputePreAnyActive();
    settingsSave();
    if (hiresPreModifierChanged) hiresPreModifierChanged(rasterChanged);
}
void textureSetAllPrePs1Color(int mode) {
    load();
    if (mode < 0 || mode >= PRE_PS1_COLOR_COUNT) return;
    int any = 0;
    for (int k = 0; k < PC_TEX_CLASSES; ++k) if (preSlugs[k] && prePs1Color[k] != mode) { any = 1; break; }
    if (!any) return;
    keepBattleText();
    for (int k = 0; k < PC_TEX_CLASSES; ++k) {
        if (!preSlugs[k]) continue;
        prePs1Color[k] = mode;
        char key[64]; snprintf(key, sizeof(key), "pre_ps1_color_%s", preSlugs[k]);
        settingsSet(key, ps1ColorNames[mode]);
    }
    recomputePreAnyActive();
    settingsSave();
    if (hiresPreModifierChanged) hiresPreModifierChanged(0);
}
int texturePreAnyActive(void) {
    if (!__atomic_load_n(&loaded, __ATOMIC_ACQUIRE)) load();
    return __atomic_load_n(&preAnyActive, __ATOMIC_ACQUIRE);
}
int texturePreEverActive(void) {
    return __atomic_load_n(&preEverActive, __ATOMIC_ACQUIRE);
}
uint32_t texturePreModeBits(int kind) {
    if (!__atomic_load_n(&loaded, __ATOMIC_ACQUIRE)) load();
    if (!__atomic_load_n(&preAnyActive, __ATOMIC_ACQUIRE)) return 0;
    int k = preClass(kind);
    if (k < 0 || k >= PC_TEX_CLASSES || !preSlugs[k]) return 0;
    return ((uint32_t)prePixelate[k] << DRAW_MOD_PIX_SHIFT) |
           ((uint32_t)preBlur[k] << DRAW_MOD_BLUR_SHIFT) |
           ((uint32_t)prePs1Color[k] << DRAW_MOD_PS1_SHIFT);
}
int pcPreLookSampled(int kind) {
    if (!hiresHasCopy()) return 0;
    if (kind == PC_TEX_BATTLE_PORTRAIT && textureTurnPortraitFilter() == TEXTURE_FILTER_LINEAR) return 1;
    if (PC_TEX_IS_PORTRAIT(kind)) return texturePreModeBits(kind) != 0u;
    return texturePrePixelate(kind) != PRE_PIXELATE_OFF || texturePreBlur(kind) != PRE_BLUR_NEAREST;
}
int texturePre3dRasterScale(void) {
    if (!loaded) load();
    return pre3dRasterOf(prePixelate[PC_TEX_3D], preBlur[PC_TEX_3D], preEdgeSnap3d);
}
