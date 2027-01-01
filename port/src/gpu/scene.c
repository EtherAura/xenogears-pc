/*
 * A drawn scene's depth, and the depth of field and the scene lighting made
 * from it (docs/PORT_HD2D.md, bd xg-rgcf.5 and xg-rgcf.5.1). The HD-2D-style
 * Display look: effects over the picture the game already draws, in the
 * hidden display copy only. The 1x VRAM and everything the game can read stay
 * exactly as they are, and so does the wide target but for a painted view's
 * scale (coverPainting); with the options off none of this runs and no image
 * is made.
 *
 * The game says which ordering tables are the scene (pcSceneDepth,
 * include/pc_scene.h: the Enhanced field, right before its DrawOTag). While
 * libgpu.c walks them:
 *   - each tag inside a table sets the depth of the packets that follow it:
 *     slot * zPerSlot view depth units (the field sorts by view depth / 16).
 *     gp0.c replaces it per vertex with the GTE's own view depth where the
 *     packet still holds what the GTE projected (every scene polygon of the
 *     rooms traced), so floors and walls get a smooth depth and only
 *     screen-space pieces fall back to their slot;
 *   - the copy's draws write the depth of each pixel they replace into a
 *     depth image (shaders/hires.frag DEPTH). A fragment that blends leaves
 *     the depth alone: shadows, glows, water and mist blur as what is behind
 *     them, and scenery the free camera fades does not blur the party;
 *   - at the tag after the scene (the field's UI table) the copy's frame is
 *     lit (shaders/light.comp) and then blurred by that depth (vk.c
 *     gvkSceneEnd, shaders/dof.comp), and only then are the dialogue windows,
 *     portraits, compass and faders drawn, by the same commands as without
 *     the effects.
 *
 * The amount comes from the relative depth u: behind the focus the thin
 * lens's 1 - focus / z (0 at the focus, 1 at infinity), in front the same
 * shape mirrored, z / focus - 1 (the lens's own grows without bound there).
 * Nothing blurs inside the focus range |u| <= band; beyond it the radius
 * rises to the chosen one over 0.25 more. The radius is in PS1 pixels, so
 * the look does not depend on the internal resolution, the window or the
 * aspect.
 *
 * Figures: a sprite's pixels are marked in the depth image, and by default
 * they stay in focus wherever they stand: the scenery softens around crisp
 * characters, the look the option is named for, and sprite art keeps its
 * pixels. What is in front of a figure still spreads over it, and its
 * shadow (blended) blurs with the ground.
 *
 * The lighting (shaders/light.comp has the parts). The field headers hold
 * a light in 36 of 730 rooms and the scenery is pre-lit, so nothing of it is
 * the room's own light: the top light is overhead in every room (where the
 * blob shadow under each character says the light is), with the room's up
 * direction from the view the game projects its scenery with (pcSceneView);
 * shade is occlusion from the depth image; bounce and glow come from what
 * the picture painted bright. Lengths are in PS1 pixels at the focus depth,
 * so the look does not depend on the internal resolution either. Figures get
 * no top light and no shade and are no source of light; a distant backdrop
 * is left as painted.
 *
 * The shadows (docs/PORT_HD2D.md section 20): a sun 55 degrees up from the
 * left of the camera the room starts with, kept in room space from then on,
 * so it does not swing when the camera turns. The scenery's shadows are
 * marched through the depth image toward it; each character's sprite is laid
 * on the ground away from it from the point where the game lays its own
 * shadow (pcSceneFigure), as if the sprite turned to face the sun.
 *
 * Settings (settings.ini; XG_<KEY> overrides):
 *   depth_of_field=off        off (default), subtle, medium or strong: the
 *                             largest blur radius, 1.25, 2.5 or 4 PS1 pixels
 *   depth_of_field_focus=normal  how deep the sharp range around the focus
 *                             is: narrow, normal or wide
 *   depth_of_field_sprites=depth  depth (default): a sprite blurs by where
 *                             it stands, as the scenery does, but stays
 *                             sharp in a scripted shot while nobody speaks;
 *                             always: by where it stands there too; sharp:
 *                             sprites stay in focus (settings.ini only)
 *   lighting=off              off (default), subtle, medium or strong: the
 *                             top light, the shade and the bounce light
 *   glow=off                  off (default), subtle, medium or strong
 *   lighting_shade=on, lighting_bounce=on  off: lighting without that part
 *                             (settings.ini only)
 *   shadows=off               off (default), subtle, medium or strong: cast
 *                             shadows from the room's sun (xg-rgcf.5.2)
 *   fog=off                   off (default), subtle, medium or strong: haze
 *                             past the focus, at most 35, 50 or 70% of a
 *                             pixel's colour (xg-rgcf.5.4)
 *   color_grade=off           off (default), subtle, medium or strong: the
 *                             warm and cool grade (xg-rgcf.5.4)
 * The Enhanced engine only: the Original has no hook and never arms a scene.
 *
 * Env: XG_DOF_DEBUG=1: the blur amounts as colours instead of the blur (red
 * behind the focus, blue in front, the picture's own brightness in focus);
 * 2: the same inverted, on white (the UI's opaque pixels are told from the
 * scene's by what is equal over both);
 * XG_DOF_BAND=<u>: the focus range as a number (1e9: nothing blurs, the
 * whole path still runs: the picture must equal the one with the option
 * off); XG_DOF_RADIUS=<r>, XG_DOF_GAIN=<g>, XG_TILT_RADIUS=<r>: the
 * largest radius (PS1 pixels), its rise per unit of relative depth past the
 * range, and the tilt-shift's radius at the edges (when it is on), for
 * comparing looks; XG_LIGHTING_GAIN=<x>, XG_GLOW_GAIN=<x>, XG_SHAFTS_GAIN=<x>,
 * XG_WATER_LIGHT_GAIN=<x>: the lighting's top light, shade and bounce, the
 * glow, the light shafts, the light water throws times x; XG_WATER_LIGHT_CELL=<c>,
 * XG_WATER_LIGHT_REACH=<r>: a cell of that light's pattern (PS1 pixels at the
 * focus) and how far up a wall it reaches (characters' heights; all comparing
 * looks); XG_DOF_LOG=1: a line per scene; XG_DOF_LOOKAT=1: the focus
 * stays the look-at point's where nothing is drawn that near (focusOnNearest); XG_LIGHT_GAIN=<x>: every lighting
 * strength times x (0: the lighting's whole path runs and must change
 * nothing); XG_LIGHT_DEBUG=1: the lighting's parts as colours (red shade,
 * green top light, blue glow and bounce); 2: what the light water throws
 * reaches (a pool's bed blue, a wall orange, a character green, over the
 * picture in grey); XG_SCENE_TEST_FAIL=1 and
 * XG_SCENE_TEST_FAIL_LIGHT=1 (vk.c, for the checks): the device cannot do any
 * of it, or has no room for the lighting's images.
 */

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "psyq.h"

#include "field_places.h"
#include "gpu_internal.h"
#include "interpolation.h"
#include "outdoor_fields.h"
#include "pc_geometry.h"
#include "pc_photo.h"
#include "pc_scene.h"
#include "pc_wide.h"
#include "scene_battle.h"
#include "scene_dust.h"
#include "scene_env.h"
#include "scene_reflections.h"
#include "scene_room.h"
#include "scene_tint.h"
#include "system/engine.h"
#include "system/env.h"
#include "system/hw.h"
#include "system/photo.h"
#include "system/settings.h"

#define TABLES 2

static const char* const blackNames[] = {"off", "gentle", "deep"};
static const char* const levelNames[] = {"off", "subtle", "medium", "strong"};
/* The largest radius by level and the focus range by setting. Testing
 * at 9x: "a bit too strong still" (a step softer), then "still too blurry and
 * tall, looks like smeared vaseline": half the screen was half blurred.
 * Chosen, from captures of Strong + Wide: the radius at 2/3 and the range
 * 0.18 -> 0.65 (only the far backdrop and what is right before the camera
 * soften), every level and range scaled the same way. */
static const float levelRadius[] = {0, 0.65f, 1.25f, 2.0f};
static const char* const focusNames[] = {"narrow", "normal", "wide"};
static const float focusBand[] = {0.18f, 0.36f, 0.65f};
/* Dialogue focus (xg-rgcf.5.18): while someone speaks the focus
 * moves to the speaker and the sharp range narrows to this share, easing over
 * DIALOGUE_EASE vblanks (half a second) each way. */
#define DIALOGUE_BAND 0.5f
#define DIALOGUE_EASE 30.0f
/* Scripted shots (xg-htn.35.165): while the script holds the scene the focus
 * is where it aims the camera, so the characters it shows stand out of focus
 * and their blur reads as a glow round them (bright sprites on the burning
 * Lahan's dark ground). There the sprites stay sharp, easing over
 * SCRIPTED_EASE vblanks each way; while someone speaks they blur by where
 * they stand again, as in play (the dialogue focus is then on the speaker). */
#define SCRIPTED_EASE 30.0f
/* The tilt-shift's radius at the frame's edges per level (PS1 pixels; the
 * blur's sigma is half of it): Medium, from the prototypes
 * (xg-rgcf.5.14; its shape: tilt_shift.glsl), then, testing at 9x ("blur
 * stands out too much still, needs to be a smooth gradual transition"), a
 * third of it over a taller strip. */
static const float tiltRadius[] = {0, 1.5f, 3.0f, 5.0f};
/* Lighting and glow by level (light.comp has the fixed shares). Half what
 * was first chosen, the light shafts too (testing at 9x: "tone down the
 * lighting"; all three at half from captures,). */
static const float lightTop[] = {0, 0.125f, 0.225f, 0.375f};
static const float lightShade[] = {0, 0.3f, 0.5f, 0.7f};
static const float lightBounce[] = {0, 0.3f, 0.5f, 0.75f};
static const float glowGain[] = {0, 0.3f, 0.5f, 0.75f};
/* How dark a full shadow makes what it falls on, by level. */
static const float shadowDark[] = {0, 0.25f, 0.45f, 0.6f};
/* Fog (docs/PORT_HD2D.md section 27): the most it takes and how quickly it
 * thickens, Medium and Strong the prototype's "fog" and "fog, strong" as
 * they thicken, the most taken two thirds of theirs (0.35, 0.5, 0.7): at
 * those an open view's far scenery went half way to the haze, pale all over
 * (xg-rgcf.5.33); the grade's amount, Medium the prototype's "warm/cool". */
static const float fogMost[] = {0, 0.23f, 0.33f, 0.47f};
static const float fogDensity[] = {0, 0.8f, 1.1f, 1.4f};
static const float gradeAmount[] = {0, 0.5f, 1.0f, 1.5f};
/* The vignette: the corners' darkening per level (xg-rgcf.5.13). */
static const float vignetteAmount[] = {0, 0.12f, 0.22f, 0.35f};
/* Film (xg-rgcf.5.41): the matte per level (1: the agreed look, light.comp
 * filmMatte) and the grain's amount (its spread in the shown 0..1 colour:
 * Medium is the agreed 'film' grain). */
static const float matteAmount[] = {0, 0.5f, 1.0f, 1.5f};
/* The sprite curve has a stronger effect on midtones. Bring Subtle and
 * Medium closer together without changing the full Strong treatment. */
static const float characterMatteAmount[] = {0, 0.625f, 0.875f, 1.5f};
static const float grainAmount[] = {0, 0.014f, 0.024f, 0.036f};
/* Keep contrast (xg-rgcf.5.32: the effects were fixed at the source, and the
 * range is restored after them). With every effect on the picture's
 * darkest parts rise and its brightest fall. Each frame the lighting
 * measures the darkest and brightest 2% of the picture, as the game drew it
 * and as it is shown, and the shown picture's middle (its median light;
 * light.comp pass 26); when the device is done with the frame they come back
 * here (sceneRangeMeasured) and the next frames' light goes through a line
 * that brings the shown middle and ends this share of the way back to the
 * game's (the dark end only ever down, the bright end only ever up): the
 * middle moved, a gain below it and one above, eased a sixth of the way per
 * measured frame. The line starts over in a new room and after RANGE_GAP
 * vblanks without a scene. Its first form, one straight line from the dark
 * end, brought the bright end back by brightening the whole picture (from
 * above Shevat a third: the light kept had dimmed the brightest scenery, and
 * the line lifted everything to bring it back: xg-whvu); a second kept the
 * shown middle where it was, and the places the effects darken stayed darker
 * than the game (Dazil 46 of 100 against 58). The game's middle is the aim. */
static const float keepShare[] = {0, 0.4f, 0.7f, 1.0f};
/* Bokeh (xg-rgcf.5.27): how strongly the highlights' discs are added per
 * level (dof.comp; Medium from the prototypes on in-game captures). */
static const float bokehStrength[] = {0, 2.0f, 4.0f, 7.0f};
/* Metal sheen's highlight (xg-rgcf.5.30) and water glints' brightness and
 * how many (xg-rgcf.5.28) per level (light.comp; Medium from the prototypes
 * on in-game captures). */
static const float sheenStrength[] = {0, 0.22f, 0.42f, 0.7f};
static const float glintStrength[] = {0, 0.6f, 1.0f, 1.5f};
static const float glintDensity[] = {0, 0.6f, 1.0f, 1.6f};
/* The light water throws, with the water glints (xg-rgcf.5.39; light.comp,
 * Medium from the prototypes on in-game captures): none at Subtle, which has
 * the glints alone. A cell of its pattern (PS1 pixels at the focus, where a
 * character is WATER_CHARACTER tall) and how far up a wall it reaches
 * (characters' heights). */
static const float waterLightAmount[] = {0, 0, 1.0f, 1.7f};
#define WATER_CHARACTER 36.0f
#define WATER_CELL 10.0
#define WATER_REACH 2.0
#define RANGE_GAP 30u
/* A frame's measure moves the line RANGE_DELAY measured frames later, in frame
 * order, whenever the device happened to finish it (it is waited for if it
 * has not come by then): two runs then show the same pictures. */
#define RANGE_DELAY 3
#define RANGE_RING 8
/* Light shafts: their strength per level (xg-rgcf.5.16; Medium was the
 * prototype that was chosen, light.comp's shares). Then half, as above, and then
 * 35% of that ("light shafts still too strong"; from captures at 60,
 * 35 and 15%,). */
static const float shaftAmount[] = {0, 0.105f, 0.175f, 0.2625f};
/* Cloud shadows (xg-rgcf.5.17): how much of the sun a cloud takes per level
 * (Medium the prototype that was chosen), a cloud's
 * size (the width of a 16:9 picture, CLOUD_PICTURE PS1 pixels, at the focus
 * distance when the room starts: "Large"), and their drift in cloud sizes a
 * second; it wraps after CLOUD_PERIOD of them, where light.comp's cover
 * repeats. */
static const float cloudDark[] = {0, 0.24f, 0.38f, 0.52f};
#define CLOUD_PICTURE 432.0f
#define CLOUD_DRIFT_ALONG 0.016
#define CLOUD_DRIFT_ACROSS 0.012
#define CLOUD_PERIOD SCENE_CLOUD_PERIOD
/* Leaf shadows (xg-rgcf.5.36): the forests by day have leaves on the clouds'
 * layer (light.comp leafCover). How much a leaf takes of the shown colour per
 * level (Medium is the former Subtle, Strong the former Medium, and Subtle
 * half as dark as Medium), a patch's width (PS1 pixels, at the
 * focus distance when the room starts) and the drift, in patches a second. */
static const float leafDark[] = {0, 0.105f, 0.21f, 0.42f};
#define LEAF_PICTURE 22.0f
#define LEAF_DRIFT_ALONG (0.35 / 22.0)
#define LEAF_DRIFT_ACROSS (0.15 / 22.0)
/* Flickering firelight (xg-rgcf.5.20): how deep per level of Lighting (or
 * of Glow, when Lighting is off), and its character: "Torch", from
 * the prototypes, about two flickers a second,
 * somewhat irregular. */
static const float flickerDepth[] = {0, 0.25f, 0.4f, 0.6f};
/* Lamp halos (xg-rgcf.5.37) and lamp shadows with pool (xg-rgcf.5.38): gains
 * and darkness per level (Medium from the prototypes on in-game captures). */
static const float lampHaloGain[] = {0, 0.06f, 0.11f, 0.18f};
static const float lampDark[] = {0, 0.4f, 0.6f, 0.75f};
static const float lampPoolGain[] = {0, 0.23f, 0.35f, 0.5f};
#define FLICKER_SPEED 1.8f
/* Footstep dust (xg-rgcf.5.23, the lingering "clouds", a step
 * paler than the ground, from in-game prototypes; its steps: scene_dust.h):
 * how strong per level of Particles, a puff's radius when born (characters'
 * heights) and how much it covers at most. */
static const float dustAmount[] = {0, 0.5f, 0.8f, 1.2f};
static SceneDust dust, heldDust;
/* Sun glare (xg-rgcf.5.24): its strength per level (Medium the prototype that was chosen). */
static const float glareAmount[] = {0, 0.5f, 1.0f, 1.6f};
#define DUST_SIZE 0.2f
#define DUST_COVER 0.9f
#define FLICKER_IRREGULAR 0.6f
/* The focus a room starts with is not yet its own (a field's first frame
 * carries a default): a cloud's or a leaf's size follows the focus for this
 * many vblanks of a room (its fade-in), then stays. */
#define CLOUD_SETTLE 90u
/* The sun: this far above the ground, from the camera's left and a little
 * from beyond the scene, when the room starts. */
#define SUN_ELEVATION 55.0f
/* The blur reaches its radius 0.25 of relative depth beyond the focus range. */
#define DOF_GAIN 4.0f

/* A camera cut carries both ends of the move. Recompute both sets of
 * fighters in the current view as the focus eases over 0.2 seconds. */
#define BATTLE_EASE 12u
/* The blur starts with no slope: this much relative depth past the sharp
 * range, its radius is still a tenth of a PS1 pixel at Strong. */
#define BATTLE_SOFT 0.04f
/* The blur must not pump with a beating wing: a fighter's reach grows by a
 * quarter of what it lacks each vblank and shrinks by a twenty-fourth. A cut
 * of the camera (more than six degrees in one frame) takes it as it is. */
#define REACH_GROW 4.0f
#define REACH_SHRINK 24.0f
#define REACH_CUT 0.9945f
typedef struct {
    unsigned from, to;
    uint32_t start;
    float blend;
    int given;
    float depth[BATTLE_FIGHTERS], nearer[BATTLE_FIGHTERS], farther[BATTLE_FIGHTERS]; /* its middle, and its reach on either side */
    float facing[3]; /* the view's direction and the vblank they were measured at */
    uint32_t measured;
    struct {
        int seen;
        float middle, nearest, farthest;
    } model[BATTLE_FIGHTERS]; /* what has been drawn since */
} BattleFocus;

static struct Scene {
    int loaded;
    int level, focus;
    int figures; /* depth_of_field_sprites: 0 depth (sharp in scripted shots), 1 sharp, 2 always by depth */
    /* Scripted shots: given for the next scene, the scene's, and how far the
     * sprites are held sharp for it (0 to 1; eased as the speaker's blend). */
    int scriptedGiven, scripted;
    float scriptedBlend;
    uint32_t scriptedVblank;
    int dialogue; /* dialogue focus on (depth_of_field_dialogue) */
    int battle;   /* battle focus on (depth_of_field_battle) */
    BattleFocus action;
    /* The speaker's depth given for the next scene, the scene's, the last
     * one seen (for the ease back), how far the focus is eased toward it
     * (0..1) and the vblank that was measured at. */
    int speakerGiven, speakerZ, speakerLast;
    float speakerBlend;
    uint32_t speakerVblank;
    int debug, log;
    float bandOverride;
    int haveBand;
    float radiusOverride, gainOverride, tiltOverride; /* XG_DOF_RADIUS, XG_DOF_GAIN, XG_TILT_RADIUS; < 0 none */
    float lightingTimes, glowTimes, shaftsTimes; /* XG_LIGHTING_GAIN, XG_GLOW_GAIN, XG_SHAFTS_GAIN (1: as set) */
    float waterTimes, waterCell, waterReach; /* XG_WATER_LIGHT_GAIN (1: as set), XG_WATER_LIGHT_CELL, XG_WATER_LIGHT_REACH */
    int lighting, glow, shadows, fog, grade; /* levels, 0 off */
    int particles, particleSize;             /* particles' level (0 off) and size (0 small .. 2 large) */
    int vignette;                            /* the vignette's level, 0 off */
    int keep;                                /* keep contrast's level, 0 off */
    int trueBlacks;                         /* 0 off, 1 gentle, 2 deep */
    int matte, matteCharacters;
    int grain, grainCharacters;              /* 0 off .. 3 strong, or SCENE_GRAIN_MATTE */
    int bokeh;                               /* bokeh's level, 0 off */
    int sheen, glints, reflections;          /* surface effects, 0 off */
    /* Keep contrast: the line at full strength (range), the room and place it
     * belongs to, the vblank of its last scene, and its generation (measures
     * of an older one are dropped). */
    int rangeRoomId, rangePlace, rangeGen;
    int rangeSeq, rangeApplied; /* the frames measured in this generation, and how many of their measures moved the line */
    /* RANGE_RING: measures waiting for their turn, and whether an impact light shone in their frame. */
    struct { int have, impact; float measured[RANGE_MEASURES], used[4]; } rangeRing[8];
    uint32_t rangeVblank;
    SceneRange range; /* scene_range.h */
    int tiltShift;                           /* the tilt-shift's level, 0 off */
    int shafts;                              /* light shafts' level, 0 off */
    int clouds;                              /* cloud shadows' level, 0 off */
    int leaves;                              /* leaf shadows' level, 0 off */
    int lampHalos;                           /* lamp halos' level, 0 off */
    int lampShadows;                         /* lamp shadows' level, 0 off */
    int firelightPart;                       /* lighting_firelight: fires flicker, as part of lighting */
    int gradeAreaPart;                       /* color_grade_area: the grade leans into the room's colour */
    int dustPart;                            /* particles_footsteps: footstep dust, as part of particles */
    int placePart;                           /* particles_place: the place's own particles, as part of particles */
    int glare;                               /* sun glare's level, 0 off */
    float viewScale;                         /* view units per room unit (the field's matrix's scale) */
    int frameRows;                           /* the scene's frame's rows (its drawing area) */
    int shadePart, bouncePart;
    int characterPart; /* lighting_characters: the sprites take the lighting too */
    int lightDebug, haveLightGain;
    float lightGain;

    /* Focus where the view's centre is (PC_SCENE_FOCUS_CENTRE, first-person
     * look): the depth there, measured a few frames back and eased toward;
     * autoValid while such scenes follow one another. */
    int focusCentre, autoValid, lastFocus;
    float autoFocus;

    /* The place pcScenePlace gave for the scene pcSceneDepth registers next
     * (PC_SCENE_*), and the place of the scene being drawn. */
    int placeGiven, place;
    BattleImpacts hits;
    /* The view pcSceneView gave for the scene pcSceneDepth registers next. */
    int viewGiven, viewArmed;
    float up[3], screenZ, centerX, centerY;
    float rot[3][3];          /* room to view, unit length (the field's matrix over its scale) */
    float matrix[3][3], trans[3]; /* room to view as the GTE takes it (4096 = 1) */

    /* The shadows' sun in room space, set when the room changes. */
    int sunRoomId, sunSet;
    int roomLoaded; /* a field was loaded since the last field scene (pcSceneLoaded, scene_room.h) */
    float sunRoom[3];
    /* The particles' box (view units), set from the focus when the room changes. */
    int particleRoomId, particleBoxSet;
    float particleBox;
    /* A cloud's or a leaf's size (view units) comes from the focus and the
     * projection distance as the room starts. */
    int cloudRoomId, cloudSizeSet;
    uint32_t cloudRoomStart; /* the vblank the room started */
    float cloudFocus, cloudScreen;
    /* Ground points pcSceneFigure gave this frame (room space), and the vblank they belong to. */
    int figureCount;
    uint32_t figureVblank; /* the last point's */
    float figureRoom[SCENE_FIGURES][3];
    float figureLift[SCENE_FIGURES]; /* feet above this ground point, in room units */
    /* The points the scene pcSceneDepth registered took: those given since
     * the registration before (a frame's sprites are drawn before its table
     * is walked, a vblank or more apart in a 30 or 20 Hz room or a battle). */
    int sceneFigureCount;
    float sceneFigure[SCENE_FIGURES][3];
    float sceneLift[SCENE_FIGURES];
    /* Where the room's origin lies on the map (pcSceneOrigin: the world map's
     * moves with the player), given for the next scene and the scene's. */
    float originGiven[2], origin[2];

    /* The scene pcSceneDepth registered, for the next walk. */
    int armed;
    const OTag* table[TABLES];
    int count[TABLES];
    int zPerSlot;
    const OTag* uiTag;
    int focusZ;
    int focusRaised; /* the look-at point's depth when the focus is the nearest thing drawn instead (0: it is not) */
    int lookAtOnly;  /* XG_DOF_LOOKAT=1: the focus stays the look-at point's */
    int lookAtZ;     /* the look-at point's depth in this scene */
    /* The scene's frame: its draw area in VRAM and, when drawn wide, in the
     * wide target, with the 4:3 picture's place in that. */
    int frameWide, frameInset, frameInsetY;
    VRect frameNarrow, frameWideRect;
    float cover; /* the scale a painted view is shown at (0: as it is; 1 or more on a frame wider than 16:9) */
    float coverHalf; /* half the width it is shown in, PS1 pixels, black beside it (0: the whole frame) */
    int painting; /* what the last scene was (scenePainted): not 0, a painted view */
    int pictureSlot;

    int drawing;         /* the device took the scene: depth writes are on */
    const char* status;  /* why the last armed scene showed nothing, or NULL */
    const char* lightStatus; /* why it was not lit though it was drawn, or NULL */
    unsigned scenes;
} sc, heldSc;

int sceneWalkOn;

/* A level setting: 0 off .. 3 strong; anything else is off, and says so. */
static int levelOf(const char* key) {
    const char* s = settingsGet(key);
    if (s == NULL || s[0] == '\0' || strcmp(s, "0") == 0) return 0;
    for (int i = 0; i < 4; i++) if (strcmp(s, levelNames[i]) == 0) return i;
    fprintf(stderr, "scene: %s '%s' unknown (off, subtle, medium, strong); using off\n", key, s);
    return 0;
}

static int grainLevel(const char* key) {
    if (!settingsGet(key)) key = "film_grain"; /* old whole-picture setting */
    const char* s = settingsGet(key);
    return !s || !strcmp(s, "matte") ? SCENE_GRAIN_MATTE : levelOf(key);
}

static void load(void) {
    if (sc.loaded) return;
    sc.loaded = 1;
    settingsDescribe("depth_of_field", "depth_of_field: off (default), subtle, medium or strong: scenery away from the "
                                       "focus softens in fields (the Enhanced engine)");
    settingsDescribe("depth_of_field_focus", "depth_of_field_focus: narrow, normal (default) or wide: how deep the "
                                             "sharp range around the focus is");
    const char* s = settingsGet("depth_of_field");
    sc.level = 0;
    for (int i = 0; s != NULL && i < 4; i++) if (strcmp(s, levelNames[i]) == 0) sc.level = i;
    if (s != NULL && strcmp(s, "light") == 0) sc.level = 1; /* the same level's other name */
    if (s != NULL && s[0] != '\0' && sc.level == 0 && strcmp(s, "off") != 0 && strcmp(s, "0") != 0)
        fprintf(stderr, "scene: depth_of_field '%s' unknown (off, subtle, medium, strong); using off\n", s);
    s = settingsGet("depth_of_field_focus");
    sc.focus = 1;
    for (int i = 0; s != NULL && i < 3; i++) if (strcmp(s, focusNames[i]) == 0) sc.focus = i;
    /* Sprites blur by where they stand by default (xg-rgcf.5.18). */
    settingsDescribe("depth_of_field_sprites", "depth_of_field_sprites: depth (default): a sprite blurs by where it "
                                               "stands, and stays sharp in a scripted shot while nobody speaks; always: "
                                               "by where it stands there too; sharp: sprites stay in focus");
    s = settingsGet("depth_of_field_sprites");
    sc.figures = s == NULL ? 0 : strcmp(s, "sharp") == 0 ? 1 : strcmp(s, "always") == 0 ? 2 : 0;
    settingsDescribe("depth_of_field_dialogue", "depth_of_field_dialogue: on (default) or off: while someone speaks, "
                                                "the depth of field focuses on the speaker and softens the room a little more");
    s = settingsGet("depth_of_field_dialogue");
    sc.dialogue = !(s != NULL && (strcmp(s, "off") == 0 || strcmp(s, "0") == 0));
    settingsDescribe("depth_of_field_battle", "depth_of_field_battle: off (default) or on: keep the acting fighter "
                                              "and targets in focus during a battle turn");
    sc.battle = settingsBool("depth_of_field_battle", 0);
    long debug = envLevel("XG_DOF_DEBUG");
    sc.debug = debug == 1 || debug == 2 ? (int)debug : 0;
    sc.log = envFlag("XG_DOF_LOG");
    /* sceneEnvNumber: NaN, an infinity or a negative value is the default. */
    double band = sceneEnvNumber(envNumber("XG_DOF_BAND", -1.0), -1.0);
    if (band != -1.0) {
        sc.bandOverride = (float)band;
        sc.haveBand = 1;
    }
    sc.radiusOverride = (float)sceneEnvNumber(envNumber("XG_DOF_RADIUS", -1.0), -1.0);
    sc.gainOverride = (float)sceneEnvNumber(envNumber("XG_DOF_GAIN", -1.0), -1.0);
    sc.lookAtOnly = envFlag("XG_DOF_LOOKAT");
    sc.tiltOverride = sceneEnvTilt(envNumber("XG_TILT_RADIUS", -1.0)); /* fits DofConstants' 16 bits */
    sc.lightingTimes = (float)sceneEnvNumber(envNumber("XG_LIGHTING_GAIN", 1.0), 1.0);
    sc.glowTimes = (float)sceneEnvNumber(envNumber("XG_GLOW_GAIN", 1.0), 1.0);
    sc.shaftsTimes = (float)sceneEnvNumber(envNumber("XG_SHAFTS_GAIN", 1.0), 1.0);
    sc.waterTimes = (float)sceneEnvNumber(envNumber("XG_WATER_LIGHT_GAIN", 1.0), 1.0);
    sc.waterCell = (float)sceneEnvNumber(envNumber("XG_WATER_LIGHT_CELL", WATER_CELL), WATER_CELL);
    sc.waterReach = (float)sceneEnvNumber(envNumber("XG_WATER_LIGHT_REACH", WATER_REACH), WATER_REACH);

    settingsDescribe("lighting", "lighting: off (default), subtle, medium or strong: light from above, shade in "
                                 "corners and light from bright spots on the scenery in fields (the Enhanced engine)");
    settingsDescribe("glow", "glow: off (default), subtle, medium or strong: a glow around bright areas in fields "
                             "(the Enhanced engine)");
    settingsDescribe("lighting_shade", "lighting_shade: on (default) or off: the shade in corners, as part of lighting");
    settingsDescribe("lighting_bounce", "lighting_bounce: on (default) or off: the light from bright spots, as part of lighting");
    sc.lighting = levelOf("lighting");
    sc.glow = levelOf("glow");
    settingsDescribe("shadows", "shadows: off (default), subtle, medium or strong: shadows cast by the scenery and the "
                                "characters in fields, battles and on the world map, from a sun set per place (the "
                                "Enhanced engine)");
    sc.shadows = levelOf("shadows");
    settingsDescribe("fog", "fog: off (default), subtle, medium or strong: haze that thickens past the characters in "
                            "fields, toward the colour of the room's farthest scenery (the Enhanced engine)");
    sc.fog = levelOf("fog");
    settingsDescribe("color_grade", "color_grade: off (default), subtle, medium or strong: shadows a little cool and "
                                    "highlights a little warm in fields (the Enhanced engine)");
    sc.grade = levelOf("color_grade");
    settingsDescribe("sun_glare", "sun_glare: off (default), subtle, medium or strong: a soft warm glow and faint lens "
                                  "rings from the sun's side of the picture, outdoors by day where sky shows (the Enhanced engine)");
    sc.glare = levelOf("sun_glare");
    settingsDescribe("particles_footsteps", "particles_footsteps: on (default) or off: dust kicked up where characters "
                                            "walk and run on dusty ground, as part of particles");
    s = settingsGet("particles_footsteps");
    sc.dustPart = !(s != NULL && (strcmp(s, "off") == 0 || strcmp(s, "0") == 0));
    settingsDescribe("particles_place", "particles_place: off (default) or on: in some places the particles are the "
                                        "place's own (snow over snowfields, fireflies in forests at night, sand in the "
                                        "desert, spray round a ship at sea), as part of particles");
    sc.placePart = settingsBool("particles_place", 0);
    settingsDescribe("color_grade_area", "color_grade_area: on (default) or off: the colour grade also leans into the "
                                         "room's own colour (a sandy place warmer, a green one greener, a dark one bluer)");
    s = settingsGet("color_grade_area");
    sc.gradeAreaPart = !(s != NULL && (strcmp(s, "off") == 0 || strcmp(s, "0") == 0));
    settingsDescribe("particles", "particles: off (default), subtle, medium or strong: ambient particles in fields, "
                                  "battles and on the world map, dust where the place is lit and embers where it is dark "
                                  "(the Enhanced engine)");
    sc.particles = levelOf("particles");
    settingsDescribe("particle_size", "particle_size: small (default), medium or large: how big the ambient particles are");
    settingsDescribe("vignette", "vignette: off (default), subtle, medium or strong: the frame's edges a little darker in "
                                 "fields, battles and on the world map (the Enhanced engine)");
    sc.vignette = levelOf("vignette");
    settingsDescribe("contrast_keep", "contrast_keep: off (default), subtle, medium or strong: with scene effects on, "
                                      "the picture keeps the game's own range from dark to bright (the Enhanced engine)");
    sc.keep = levelOf("contrast_keep");
    settingsDescribe("true_blacks", "true_blacks: off (default), gentle or deep: darken the lowest shadow tones (Enhanced)");
    s = settingsGet("true_blacks");
    sc.trueBlacks = 0;
    for (int i = 0; s != NULL && i < 3; i++) if (!strcmp(s, blackNames[i])) sc.trueBlacks = i;
    /* Older settings and XG_MATTE apply to both until that side gets its own value.
     * Reading this fallback must not write a temporary override into settings.ini. */
    settingsDescribe("matte", "matte: fallback for matte_environments and matte_characters in older settings");
    settingsDescribe("matte_environments", "matte_environments: off (default), subtle, medium or strong: a matte finish "
                                           "on the scenery (the Enhanced engine)");
    settingsDescribe("matte_characters", "matte_characters: off (default), subtle, medium or strong: a matte finish "
                                         "on character sprites (the Enhanced engine)");
    sc.matte = levelOf(settingsGet("matte_environments") ? "matte_environments" : "matte");
    sc.matteCharacters = levelOf(settingsGet("matte_characters") ? "matte_characters" : "matte");
    settingsDescribe("film_grain", "film_grain: fallback for film_grain_environments and film_grain_characters in older settings");
    settingsDescribe("film_grain_environments", "film_grain_environments: matte (follow Matte environments, default), "
                                                "off, subtle, medium or strong: a still grain on scenery (Enhanced)");
    settingsDescribe("film_grain_characters", "film_grain_characters: matte (follow Matte characters, default), "
                                              "off, subtle, medium or strong: a still grain on character sprites (Enhanced)");
    sc.grain = grainLevel("film_grain_environments");
    sc.grainCharacters = grainLevel("film_grain_characters");
    settingsDescribe("bokeh", "bokeh: off (default), subtle, medium or strong: with the depth of field or the "
                              "tilt-shift on, lamps and sparks in the blurred parts of the picture open into soft "
                              "discs (the Enhanced engine)");
    sc.bokeh = levelOf("bokeh");
    settingsDescribe("metal_sheen", "metal_sheen: off (default), subtle, medium or strong: a highlight from the room's "
                                    "sun on what the game lights itself, Gears and ships (the Enhanced engine)");
    sc.sheen = levelOf("metal_sheen");
    settingsDescribe("water_glints", "water_glints: off (default), subtle, medium or strong: the open sea and pools "
                                     "sparkle toward the room's sun; at medium and strong the water also throws a "
                                     "moving light on the walls beside it, on a pool's bed and on characters who stand "
                                     "in it (the Enhanced engine)");
    sc.glints = levelOf("water_glints");
    settingsDescribe("reflections", "reflections: off (default), subtle, medium or strong: nearby objects reflected "
                                    "on selected water surfaces and polished floors (the Enhanced engine)");
    sc.reflections = levelOf("reflections");
    settingsDescribe("tilt_shift", "tilt_shift: off (default), subtle, medium or strong: the picture blurred toward "
                                   "its edges, in fields and on the world map (the Enhanced engine)");
    sc.tiltShift = levelOf("tilt_shift");
    settingsDescribe("light_shafts", "light_shafts: off (default), subtle, medium or strong: light spilling in shafts "
                                     "from windows and openings, and soft sunbeams, in rooms, woods and towns (the "
                                     "Enhanced engine)");
    sc.shafts = levelOf("light_shafts");
    settingsDescribe("cloud_shadows", "cloud_shadows: off (default), subtle, medium or strong: the soft shadows of "
                                      "clouds drifting over the ground, on the world map and in fields outdoors (the "
                                      "Enhanced engine)");
    sc.clouds = levelOf("cloud_shadows");
    settingsDescribe("leaf_shadows", "leaf_shadows: off (default), subtle, medium or strong: the shadows of leaves "
                                     "swaying and drifting over the ground in forests by day, in place of the clouds' "
                                     "shadows (the Enhanced engine)");
    sc.leaves = levelOf("leaf_shadows");
    settingsDescribe("lamp_halos", "lamp_halos: off (default), subtle, medium or strong: a small halo in the air round "
                                   "lamps, lit windows and fires, indoors, at night and in battles (the Enhanced engine)");
    sc.lampHalos = levelOf("lamp_halos");
    settingsDescribe("lamp_shadows", "lamp_shadows: off (default), subtle, medium or strong: a character's shadow "
                                     "falls away from a lamp or a fire near it, indoors, at night and in battles (the "
                                     "Enhanced engine)");
    sc.lampShadows = levelOf("lamp_shadows");
    s = settingsGet("particle_size");
    sc.particleSize = s != NULL && strcmp(s, "medium") == 0 ? 1 : s != NULL && strcmp(s, "large") == 0 ? 2 : 0;
    s = settingsGet("lighting_shade");
    sc.shadePart = !(s != NULL && (strcmp(s, "off") == 0 || strcmp(s, "0") == 0));
    s = settingsGet("lighting_bounce");
    sc.bouncePart = !(s != NULL && (strcmp(s, "off") == 0 || strcmp(s, "0") == 0));
    settingsDescribe("lighting_firelight", "lighting_firelight: on (default) or off: fires, torches and lamps flicker, "
                                           "and so do the light they cast and their glow, as part of lighting and glow");
    s = settingsGet("lighting_firelight");
    sc.firelightPart = !(s != NULL && (strcmp(s, "off") == 0 || strcmp(s, "0") == 0));
    settingsDescribe("lighting_characters", "lighting_characters: on (default) or off: the characters take the lighting "
                                            "too (the sun on their sunward side, shade at their feet, glow), as part of lighting");
    s = settingsGet("lighting_characters");
    sc.characterPart = !(s != NULL && (strcmp(s, "off") == 0 || strcmp(s, "0") == 0));
    long shown = envLevel("XG_LIGHT_DEBUG");
    sc.lightDebug = shown == 2 ? 2 : shown != 0;
    double gain = sceneEnvNumber(envNumber("XG_LIGHT_GAIN", -1.0), -1.0); /* NaN, inf, negative: unset */
    if (gain != -1.0) {
        sc.lightGain = (float)gain;
        sc.haveLightGain = 1;
    }
}

/* Each level setting's settings.ini key and where its level is kept. The getters below
 * (sceneDof, sceneGlow, ...) are what the scene draws: every level is 0 in the Original
 * engine. sceneLevelSetting is the level as set, in either engine: what the settings menu
 * shows, compares with a preset and keeps in My setup (ui/options.cpp, xg-89ft.27). */
static const struct {
    const char* key;
    int* level;
} levelKeys[] = {
    {"depth_of_field", &sc.level}, {"tilt_shift", &sc.tiltShift}, {"lighting", &sc.lighting},
    {"glow", &sc.glow},            {"shadows", &sc.shadows},      {"fog", &sc.fog},
    {"color_grade", &sc.grade},    {"sun_glare", &sc.glare},      {"particles", &sc.particles},
    {"vignette", &sc.vignette},    {"contrast_keep", &sc.keep},   {"true_blacks", &sc.trueBlacks},
    {"matte_environments", &sc.matte}, {"matte_characters", &sc.matteCharacters},
    {"film_grain_environments", &sc.grain}, {"film_grain_characters", &sc.grainCharacters},
    {"bokeh", &sc.bokeh},          {"metal_sheen", &sc.sheen},    {"reflections", &sc.reflections},
    {"water_glints", &sc.glints},  {"light_shafts", &sc.shafts},  {"cloud_shadows", &sc.clouds},
    {"leaf_shadows", &sc.leaves},  {"lamp_halos", &sc.lampHalos}, {"lamp_shadows", &sc.lampShadows},
};

#define LEVELS (int)(sizeof levelKeys / sizeof levelKeys[0])

/* One photo's own effects (sceneTryLevel). */
static struct {
    int level[LEVELS]; /* one more than the level, 0: as set */
    int on;            /* sc has these levels, heldSc the player's */
    int pictures;      /* drawn since something changed */
    int again;         /* sceneTrySettling asked for the next one */
    int preparing;     /* the last one came without effects: their shaders are being compiled */
    float moved;       /* how far the last one moved the contrast line */
} look;

static int levelIndex(const char* key) {
    load();
    for (int i = 0; i < LEVELS; i++) {
        if (strcmp(key, levelKeys[i].key) == 0) return i;
    }
    return -1;
}

static int strongest(int i) {
    const int* level = levelKeys[i].level;
    return level == &sc.trueBlacks ? 2 : level == &sc.grain || level == &sc.grainCharacters ? SCENE_GRAIN_MATTE : 3;
}

int sceneLevelSetting(const char* key) {
    int i = levelIndex(key);
    if (i < 0) return -1;
    if (!look.on) return *levelKeys[i].level;
    return *(const int*)((const char*)&heldSc + ((const char*)levelKeys[i].level - (const char*)&sc));
}

void sceneTryLevel(const char* key, int level) {
    if (key == NULL) {
        memset(look.level, 0, sizeof(look.level));
        return;
    }
    int i = levelIndex(key);
    if (i >= 0 && level >= -1 && level <= strongest(i)) look.level[i] = level + 1;
}

int sceneTriedLevel(const char* key) {
    int i = levelIndex(key);
    return i < 0 ? -1 : look.level[i] - 1;
}

int sceneDof(void) {
    load();
    return engineThis() == ENGINE_ENHANCED ? sc.level : 0;
}

void sceneSetDof(int level) {
    load();
    sc.level = level < 0 ? 0 : level > 3 ? 3 : level;
    settingsSet("depth_of_field", levelNames[sc.level]);
    settingsSave();
    hiresPrecisionTable(); /* the vertices' view depths, from now on */
}

int sceneDofFocus(void) {
    load();
    return sc.focus;
}

void sceneSetDofFocus(int range) {
    load();
    sc.focus = range < 0 ? 0 : range > 2 ? 2 : range;
    settingsSet("depth_of_field_focus", focusNames[sc.focus]);
    settingsSave();
}

int sceneDofDialogue(void) {
    load();
    return sc.dialogue;
}

void sceneSetDofDialogue(int on) {
    load();
    sc.dialogue = on != 0;
    settingsSet("depth_of_field_dialogue", sc.dialogue ? "on" : "off");
    settingsSave();
}

int sceneDofBattle(void) {
    load();
    return sc.battle;
}

void sceneSetDofBattle(int on) {
    load();
    sc.battle = on != 0;
    if (!on) sc.action = (BattleFocus){0};
    settingsSet("depth_of_field_battle", sc.battle ? "on" : "off");
    settingsSave();
}

const char* sceneDofStatus(void) {
    return sceneDof() ? sc.status : NULL;
}

int sceneLighting(void) {
    load();
    return engineThis() == ENGINE_ENHANCED ? sc.lighting : 0;
}

int sceneGlow(void) {
    load();
    return engineThis() == ENGINE_ENHANCED ? sc.glow : 0;
}

static void setLevel(const char* key, int* held, int level) {
    load();
    *held = level < 0 ? 0 : level > 3 ? 3 : level;
    settingsSet(key, levelNames[*held]);
    settingsSave();
    hiresPrecisionTable(); /* the vertices' view depths, from now on */
}

void sceneSetLevel(const char* key, int level) {
    int i = levelIndex(key);
    if (i >= 0 && strongest(i) == 3) setLevel(levelKeys[i].key, levelKeys[i].level, level);
}

int sceneShadows(void) {
    load();
    return engineThis() == ENGINE_ENHANCED ? sc.shadows : 0;
}

void sceneSetLighting(int level) { setLevel("lighting", &sc.lighting, level); }

int sceneLightCharacters(void) {
    load();
    return sc.characterPart;
}

void sceneSetLightCharacters(int on) {
    load();
    sc.characterPart = on != 0;
    settingsSet("lighting_characters", sc.characterPart ? "on" : "off");
    settingsSave();
}
void sceneSetGlow(int level) { setLevel("glow", &sc.glow, level); }
void sceneSetShadows(int level) { setLevel("shadows", &sc.shadows, level); }

int sceneFog(void) {
    load();
    return engineThis() == ENGINE_ENHANCED ? sc.fog : 0;
}

int sceneGrade(void) {
    load();
    return engineThis() == ENGINE_ENHANCED ? sc.grade : 0;
}

void sceneSetFog(int level) { setLevel("fog", &sc.fog, level); }
void sceneSetGrade(int level) { setLevel("color_grade", &sc.grade, level); }

int sceneSunGlare(void) {
    load();
    return engineThis() == ENGINE_ENHANCED ? sc.glare : 0;
}

void sceneSetSunGlare(int level) { setLevel("sun_glare", &sc.glare, level); }

int sceneFootstepDust(void) {
    load();
    return sc.dustPart;
}

void sceneSetFootstepDust(int on) {
    load();
    sc.dustPart = on != 0;
    if (!sc.dustPart) memset(&dust.gear, 0, sizeof(dust.gear));
    settingsSet("particles_footsteps", sc.dustPart ? "on" : "off");
    settingsSave();
}

int sceneParticlesPlace(void) {
    load();
    return sc.placePart;
}

void sceneSetParticlesPlace(int on) {
    load();
    sc.placePart = on != 0;
    settingsSet("particles_place", sc.placePart ? "on" : "off");
    settingsSave();
}

int sceneGradeArea(void) {
    load();
    return sc.gradeAreaPart;
}

void sceneSetGradeArea(int on) {
    load();
    sc.gradeAreaPart = on != 0;
    settingsSet("color_grade_area", sc.gradeAreaPart ? "on" : "off");
    settingsSave();
}

int sceneParticles(void) {
    load();
    return engineThis() == ENGINE_ENHANCED ? sc.particles : 0;
}

void sceneSetParticles(int level) {
    setLevel("particles", &sc.particles, level);
    if (!sc.particles) memset(&dust.gear, 0, sizeof(dust.gear));
}

int sceneVignette(void) {
    load();
    return engineThis() == ENGINE_ENHANCED ? sc.vignette : 0;
}

void sceneSetVignette(int level) { setLevel("vignette", &sc.vignette, level); }

int sceneContrastKeep(void) {
    load();
    return engineThis() == ENGINE_ENHANCED ? sc.keep : 0;
}

void sceneSetContrastKeep(int level) { setLevel("contrast_keep", &sc.keep, level); }

int sceneTrueBlacks(void) {
    load();
    return engineThis() == ENGINE_ENHANCED ? sc.trueBlacks : 0;
}

void sceneSetTrueBlacks(int level) {
    load();
    sc.trueBlacks = level < 0 ? 0 : level > 2 ? 2 : level;
    settingsSet("true_blacks", blackNames[sc.trueBlacks]);
    settingsSave();
    hiresPrecisionTable();
}

int sceneMatteEnvironments(void) {
    load();
    return engineThis() == ENGINE_ENHANCED ? sc.matte : 0;
}

void sceneSetMatteEnvironments(int level) { setLevel("matte_environments", &sc.matte, level); }

int sceneMatteCharacters(void) {
    load();
    return engineThis() == ENGINE_ENHANCED ? sc.matteCharacters : 0;
}

void sceneSetMatteCharacters(int level) { setLevel("matte_characters", &sc.matteCharacters, level); }

static float filmGrain(int characters) {
    load();
    if (engineThis() != ENGINE_ENHANCED) return 0;
    int level = characters ? sc.grainCharacters : sc.grain;
    if (level == SCENE_GRAIN_MATTE)
        return 0.014f * (characters ? characterMatteAmount[sc.matteCharacters] : matteAmount[sc.matte]);
    return grainAmount[level];
}

static void setGrain(const char* key, int* held, int level) {
    if (level != SCENE_GRAIN_MATTE) {
        setLevel(key, held, level);
        return;
    }
    load();
    *held = level;
    settingsSet(key, "matte");
    settingsSave();
    hiresPrecisionTable();
}

void sceneSetFilmGrainEnvironments(int level) { setGrain("film_grain_environments", &sc.grain, level); }

void sceneSetFilmGrainCharacters(int level) { setGrain("film_grain_characters", &sc.grainCharacters, level); }

int sceneBokeh(void) {
    load();
    return engineThis() == ENGINE_ENHANCED ? sc.bokeh : 0;
}

void sceneSetBokeh(int level) { setLevel("bokeh", &sc.bokeh, level); }

int sceneMetalSheen(void) {
    load();
    return engineThis() == ENGINE_ENHANCED ? sc.sheen : 0;
}

void sceneSetMetalSheen(int level) { setLevel("metal_sheen", &sc.sheen, level); }

int sceneWaterGlints(void) {
    load();
    return engineThis() == ENGINE_ENHANCED ? sc.glints : 0;
}

void sceneSetWaterGlints(int level) { setLevel("water_glints", &sc.glints, level); }

int sceneReflections(void) {
    load();
    return engineThis() == ENGINE_ENHANCED ? sc.reflections : 0;
}

void sceneSetReflections(int level) { setLevel("reflections", &sc.reflections, level); }

int sceneReflectionField(void) {
    return sc.viewArmed && sc.place == PC_SCENE_FIELD && sceneReflections() ? sc.sunRoomId : -1;
}

/* One frame's measure moves the line (called in frame order, rangeStep). */
static void rangeApply(const float m[RANGE_MEASURES], const float used[4], int impact) {
    float shown[3];
    SceneRange old = sc.range, *now = &sc.range;
    sceneRangeMove(now, m, used, impact, shown);
    look.moved = !old.valid ? 1.0f : fmaxf(fmaxf(fabsf(now->middle - old.middle), fabsf(now->target - old.target)),
                                           fmaxf(fabsf(now->dark - old.dark), fabsf(now->bright - old.bright)));
    if (sc.log)
        gpuLog("scene: range game %.4f..%.4f middle %.4f black %.3f shown %.4f..%.4f middle %.4f (measured %.4f..%.4f, %.4f, "
               "black %.3f) line middle %.4f to %.4f gains %.3f below, %.3f above%s",
               m[RANGE_GAME_DARK], m[RANGE_GAME_BRIGHT], m[RANGE_GAME_MIDDLE], m[RANGE_GAME_BLACK], shown[0], shown[1],
               shown[2], m[RANGE_SHOWN_DARK], m[RANGE_SHOWN_BRIGHT], m[RANGE_SHOWN_MIDDLE], m[RANGE_SHOWN_BLACK],
               sc.range.middle, sc.range.target, sc.range.dark, sc.range.bright, impact ? ", impact light" : "");
}

/* A frame's measure, whenever the device is done with it: kept until its turn. */
void sceneRangeMeasured(const float measured[RANGE_MEASURES], const float used[4], int gen, int seq) {
    if (gen != sc.rangeGen) return; /* a frame of the room before, or from before the line started over */
    if (seq <= sc.rangeApplied || seq - sc.rangeApplied > RANGE_RING) return;
    memcpy(sc.rangeRing[seq % RANGE_RING].measured, measured, RANGE_MEASURES * sizeof(float));
    memcpy(sc.rangeRing[seq % RANGE_RING].used, used, 4 * sizeof(float));
    sc.rangeRing[seq % RANGE_RING].have = 1;
}

/* From here on only new frames move the line. The count goes on after a
 * photo, so a late measure of one of its pictures is refused in the game. */
static void rangeRestart(void) {
    static int generations;
    generations = generations == INT_MAX ? 0 : generations + 1;
    sc.rangeGen = generations;
    sc.rangeSeq = sc.rangeApplied = 0;
    memset(sc.rangeRing, 0, sizeof(sc.rangeRing));
}

static void rangeStep(int keep) {
    uint32_t now = hwVSyncCount();
    if (!keep || sc.rangeRoomId != sc.sunRoomId || sc.rangePlace != sc.place ||
        now - sc.rangeVblank > RANGE_GAP || sc.rangeSeq == INT_MAX) {
        sc.range.valid = 0;
        rangeRestart();
    }
    sc.rangeRoomId = sc.sunRoomId;
    sc.rangePlace = sc.place;
    sc.rangeVblank = now;
    if (!keep) return;
    sc.rangeSeq++;
    /* The measures whose turn has come, in order. */
    while (sc.rangeApplied < sc.rangeSeq - RANGE_DELAY) {
        int turn = sc.rangeApplied + 1;
        if (!sc.rangeRing[turn % RANGE_RING].have) gvkSceneRangeFetch(sc.rangeGen, turn);
        sc.rangeApplied = turn; /* after the fetch: older measures are refused */
        if (sc.rangeRing[turn % RANGE_RING].have) {
            sc.rangeRing[turn % RANGE_RING].have = 0;
            rangeApply(sc.rangeRing[turn % RANGE_RING].measured, sc.rangeRing[turn % RANGE_RING].used,
                       sc.rangeRing[turn % RANGE_RING].impact);
        }
    }
}

int sceneTiltShift(void) {
    load();
    return engineThis() == ENGINE_ENHANCED ? sc.tiltShift : 0;
}

void sceneSetTiltShift(int level) { setLevel("tilt_shift", &sc.tiltShift, level); }

int sceneLightShafts(void) {
    load();
    return engineThis() == ENGINE_ENHANCED ? sc.shafts : 0;
}

void sceneSetLightShafts(int level) { setLevel("light_shafts", &sc.shafts, level); }

int sceneCloudShadows(void) {
    load();
    return engineThis() == ENGINE_ENHANCED ? sc.clouds : 0;
}

void sceneSetCloudShadows(int level) { setLevel("cloud_shadows", &sc.clouds, level); }

int sceneLeafShadows(void) {
    load();
    return engineThis() == ENGINE_ENHANCED ? sc.leaves : 0;
}

void sceneSetLeafShadows(int level) { setLevel("leaf_shadows", &sc.leaves, level); }

int sceneLampHalos(void) {
    load();
    return engineThis() == ENGINE_ENHANCED ? sc.lampHalos : 0;
}

void sceneSetLampHalos(int level) { setLevel("lamp_halos", &sc.lampHalos, level); }

int sceneLampShadows(void) {
    load();
    return engineThis() == ENGINE_ENHANCED ? sc.lampShadows : 0;
}

void sceneSetLampShadows(int level) { setLevel("lamp_shadows", &sc.lampShadows, level); }

int sceneFirelight(void) {
    load();
    return sc.firelightPart;
}

void sceneSetFirelight(int on) {
    load();
    sc.firelightPart = on != 0;
    settingsSet("lighting_firelight", sc.firelightPart ? "on" : "off");
    settingsSave();
}

int sceneParticleSize(void) {
    load();
    return sc.particleSize;
}

void sceneSetParticleSize(int size) {
    static const char* const names[] = {"small", "medium", "large"};
    load();
    sc.particleSize = size < 0 ? 0 : size > 2 ? 2 : size;
    settingsSet("particle_size", names[sc.particleSize]);
    settingsSave();
}

const char* sceneLightingStatus(void) {
    if (!sceneLighting() && !sceneGlow() && !sceneShadows() && !sceneFog() && !sceneGrade() && !sceneParticles() &&
        !sceneVignette() && !sceneMetalSheen() && !sceneWaterGlints() && !sceneLeafShadows() && !sceneLampHalos() &&
        !sceneLampShadows() && !sceneReflections())
        return NULL;
    return sc.status != NULL ? sc.status : sc.lightStatus;
}

/* A held key belongs to the player, outside the scene snapshot that a photo
 * or an interpolated frame can restore. Keep sceneWantsCopy() stable so a
 * comparison at 1x never changes the renderer or reallocates its targets. */
static int hideEffects;
int sceneEffectsHidden(void) { return hideEffects; }
void sceneHideEffects(int hidden) { hideEffects = hidden != 0; }

int sceneWantsCopy(void) {
    return sceneDof() != 0 || sceneLighting() != 0 || sceneGlow() != 0 || sceneShadows() != 0 || sceneFog() != 0 ||
           sceneGrade() != 0 || sceneParticles() != 0 || sceneVignette() != 0 || sceneTiltShift() != 0 ||
           sceneMetalSheen() != 0 || sceneWaterGlints() != 0 || sceneReflections() != 0 ||
           sceneLightShafts() != 0 || sceneCloudShadows() != 0 || sceneLeafShadows() != 0 || sceneLampHalos() != 0 ||
           sceneLampShadows() != 0 || sceneSunGlare() != 0 || sceneMatteEnvironments() != 0 ||
           sceneMatteCharacters() != 0 || filmGrain(0) > 0 || filmGrain(1) > 0 || sceneTrueBlacks() != 0;
}

const float* sceneUp(void) { return sc.viewArmed ? sc.up : NULL; }

int sceneIsBattle(void) { return sc.place == PC_SCENE_BATTLE; }

/* The original 48-unit oval is scaled to 36 in the field. Leave a
 * smaller contact with a soft edge where the single cast shadow starts.
 * No replacement on paintings, without a view, or in comparisons. */
float sceneFieldContact(void) {
    if (sc.place != PC_SCENE_FIELD || !sc.viewArmed || sc.screenZ <= 0 || !sc.sceneFigureCount ||
        hideEffects || !sceneShadows() || (sc.haveLightGain && sc.lightGain <= 0) || fieldPainted(sc.sunRoomId))
        return 0;
    return 12.0f * sc.viewScale;
}

void sceneBattleSpark(const SceneVertex v[4], int blend, int r, int g, int b) {
    battleSpark(&sc.hits, v, blend, r, g, b);
}

static void normalize3(float v[3]) {
    float length = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (length > 0) for (int i = 0; i < 3; i++) v[i] /= length;
}

/* Field Gears submit before pcSceneView. Wait for the first registered
 * scene after a load, so the old room's ground cannot seed the new one. */
int sceneGearSand(void) {
    return sc.sunSet && !sc.roomLoaded && sc.place == PC_SCENE_FIELD && sceneParticles() &&
           sceneFootstepDust() && fieldPlaceKind(sc.sunRoomId) == PLACE_SAND;
}

void sceneGearFeet(unsigned slot, unsigned model, const int root[3], int ground, float height, const GearSole soles[2]) {
    gearDustStep(&dust.gear, hwVSyncCount(), slot, model, root, ground, height, soles);
}

/* Over what the put-back brought. The contrast line goes on from one
 * picture of a look to the next, as it does from frame to frame in play. */
static void layLook(const struct Scene* last) {
    int was = look.on;
    look.on = 0;
    for (int i = 0; i < LEVELS; i++) {
        if (!look.level[i]) continue;
        *levelKeys[i].level = look.level[i] - 1;
        look.on = 1;
    }
    if (look.on && was) {
        sc.range = last->range;
        sc.rangeRoomId = last->rangeRoomId;
        sc.rangePlace = last->rangePlace;
        sc.rangeVblank = last->rangeVblank;
        sc.rangeGen = last->rangeGen;
        sc.rangeSeq = last->rangeSeq;
        sc.rangeApplied = last->rangeApplied;
        memcpy(sc.rangeRing, last->rangeRing, sizeof(sc.rangeRing));
    } else if (look.on) {
        rangeRestart();
    }
    if (look.on || was) hiresPrecisionTable();
    look.pictures = look.again && !look.preparing ? look.pictures + 1 : 1;
    look.again = look.preparing = 0;
    look.moved = 0;
}

#define LOOK_PICTURES 40

int sceneTrySettling(void) {
    if (!look.on) return 0;
    look.again = look.preparing || (sceneContrastKeep() && look.pictures < LOOK_PICTURES &&
                                    (look.pictures <= RANGE_DELAY || look.moved >= 0.01f));
    return look.again;
}

void sceneHold(int put) {
    if (!put) {
        gvkSceneFocusFetch();
        /* Collect the game's measures without moving the contrast line. */
        for (int seq = sc.rangeApplied; seq < sc.rangeSeq;) {
            seq++;
            if (!sc.rangeRing[seq % RANGE_RING].have) gvkSceneRangeFetch(sc.rangeGen, seq);
        }
        heldSc = sc;
        heldDust = dust;
        memset(&look, 0, sizeof(look));
    } else {
        struct Scene last = sc;
        sc = heldSc;
        dust = heldDust;
        layLook(&last);
        sceneWalkOn = sc.armed;
    }
}

int pcSceneBattleFocusWanted(void) {
    return sceneDof() && sc.battle;
}

void pcSceneBattleReach(unsigned fighter, float middle, float nearest, float farthest) {
    if (fighter >= BATTLE_FIGHTERS || !(nearest <= farthest)) return;
    BattleFocus* a = &sc.action;
    if (a->model[fighter].seen) {
        nearest = fminf(nearest, a->model[fighter].nearest);
        farthest = fmaxf(farthest, a->model[fighter].farthest);
    }
    a->model[fighter].seen = 1;
    a->model[fighter].nearest = nearest;
    a->model[fighter].farthest = farthest;
    if (middle > 0) a->model[fighter].middle = middle;
}

static float reachEase(float from, float to, float passed) {
    return from + fminf(passed / (to > from ? REACH_GROW : REACH_SHRINK), 1.0f) * (to - from);
}

static void battleReach(BattleFocus* a, const int depth[BATTLE_FIGHTERS], uint32_t now) {
    float passed = (float)(now - a->measured);
    float turned = a->facing[0] * sc.rot[2][0] + a->facing[1] * sc.rot[2][1] + a->facing[2] * sc.rot[2][2];
    if (passed > BATTLE_EASE || turned < REACH_CUT) passed = REACH_SHRINK;
    for (int i = 0; i < BATTLE_FIGHTERS; i++) {
        float z = a->depth[i] = depth[i] > 0 && a->model[i].middle > 0 ? a->model[i].middle : (float)depth[i];
        int solid = z > 0 && a->model[i].seen;
        a->nearer[i] = reachEase(a->nearer[i], solid ? fmaxf(z - a->model[i].nearest, 0) : 0, passed);
        a->farther[i] = reachEase(a->farther[i], solid ? fmaxf(a->model[i].farthest - z, 0) : 0, passed);
    }
    memcpy(a->facing, sc.rot[2], sizeof(a->facing));
    a->measured = now;
    memset(a->model, 0, sizeof(a->model));
}

void pcSceneBattleFocus(unsigned subjects, const int depth[BATTLE_FIGHTERS]) {
    BattleFocus* a = &sc.action;
    uint32_t now = hwVSyncCount();
    for (int i = 0; i < BATTLE_FIGHTERS; i++)
        if ((subjects & (1u << i)) && depth[i] <= 0) subjects = 0;
    if (subjects & ~0x7ffu) subjects = 0;
    if (subjects != a->to) {
        a->from = a->blend < 0.5f ? a->from : a->to;
        a->to = subjects;
        a->start = now;
    }
    uint32_t elapsed = now - a->start;
    if (look.on && !heldSc.level) elapsed = BATTLE_EASE; /* a photo's clock stands still: no time to ease */
    if (elapsed >= BATTLE_EASE) a->from = a->to;
    float t = elapsed >= BATTLE_EASE ? 1.0f : (float)elapsed / BATTLE_EASE;
    a->blend = t * t * (3.0f - 2.0f * t);
    battleReach(a, depth, now);
    a->given = 1;
}

typedef struct { float focus, band; } BattleLens;

static BattleLens battleLens(unsigned subjects, BattleLens camera) {
    if (!subjects) return camera;
    float lo = INFINITY, hi = 0, nearest = INFINITY, farthest = 0;
    for (int i = 0; i < BATTLE_FIGHTERS; i++) {
        if (!(subjects & (1u << i))) continue;
        float z = sc.action.depth[i];
        if (z <= 0) return camera;
        lo = fminf(lo, z);
        hi = fmaxf(hi, z);
        nearest = fminf(nearest, z - sc.action.nearer[i]);
        farthest = fmaxf(farthest, z + sc.action.farther[i]);
    }
    /* A wing beside the eye must not take the whole scene into the range. */
    nearest = fminf(lo, fmaxf(nearest, farthest * 0.25f));
    /* Equal relative blur on each side in dof.comp when nearest/f =
     * f/farthest. Halve the usual range, widening it to fit the fighters'
     * middles plus a small margin for the depth steps of their drawing, and
     * the edges of a large one to where the blur has only just begun. */
    float f = sqrtf(nearest * farthest);
    float middles = fmaxf(1.0f - f / hi, 1.0f - lo / f) + 0.02f, edges = 1.0f - f / farthest - BATTLE_SOFT;
    return (BattleLens){f, fmaxf(camera.band * 0.5f, fmaxf(middles, edges))};
}

void sceneParams(SceneParams* p) {
    int photo = pcPhotoDrawing();
    p->measureFocus = sc.focusCentre && !photo;
    p->centreX = sc.centerX;
    p->centreY = sc.centerY;
    p->cover = (SceneCover){0}; /* showCover's, for smooth motion */
    DofParams* d = &p->dof;
    d->focus = (float)sc.focusZ;
    d->band = sc.haveBand ? sc.bandOverride : focusBand[sc.focus];
    /* Dialogue focus: toward the speaker's depth, the sharp range narrowed,
     * eased (the lighting keeps the camera's focus: only the blur moves). */
    if (sc.speakerBlend > 0 && sc.speakerLast > 0 && !sc.focusCentre) {
        float k = sc.speakerBlend * sc.speakerBlend * (3.0f - 2.0f * sc.speakerBlend);
        d->focus += k * ((float)sc.speakerLast - d->focus);
        d->band *= 1.0f + k * (DIALOGUE_BAND - 1.0f);
    }
    if ((sc.action.from || sc.action.to) && pcSceneBattleFocusWanted()) {
        BattleLens camera = {(float)sc.focusZ, d->band};
        BattleLens a = battleLens(sc.action.from, camera), b = battleLens(sc.action.to, camera);
        d->focus = a.focus + sc.action.blend * (b.focus - a.focus);
        d->band = a.band + sc.action.blend * (b.band - a.band);
    }
    d->gain = sc.gainOverride >= 0 ? sc.gainOverride : DOF_GAIN;
    d->radius = sceneDof() ? (sc.radiusOverride >= 0 ? sc.radiusOverride : levelRadius[sc.level]) : 0;
    d->debug = sceneDof() ? sc.debug : 0;
    /* The sprites' share of sharpness, in 256ths: all of it when they stay in
     * focus; in a scripted shot as far as it has eased in. */
    float held = sc.scriptedBlend * sc.scriptedBlend * (3.0f - 2.0f * sc.scriptedBlend);
    d->figures = sc.figures == 1 ? 256 : sc.figures == 2 ? 0 : (int)(held * 256.0f + 0.5f);
    /* The tilt-shift: fields and the world map (xg-rgcf.5.14). */
    d->tilt = sc.place == PC_SCENE_FIELD || sc.place == PC_SCENE_WORLDMAP ? tiltRadius[sceneTiltShift()] : 0;
    if (d->tilt > 0 && sc.tiltOverride >= 0) d->tilt = sc.tiltOverride;
    /* The display shows its rows from the top of the frame (the game's
     * display and drawing environments start at the same row). */
    int shown = gpuDisplay()->h;
    d->tiltHidden = shown > 0 && sc.frameRows > shown ? sc.frameRows - shown : 0;
    /* Bokeh: where there is a blur for it. */
    d->bokeh = d->radius > 0 || d->tilt > 0 ? bokehStrength[sceneBokeh()] : 0;

    LightParams* l = &p->light;
    memset(l, 0, sizeof(*l));
    /* Film (xg-rgcf.5.41): everywhere a scene is, with or without the lighting
     * (vk.c sceneFilm needs no view). */
    l->matte = matteAmount[sceneMatteEnvironments()];
    l->matteCharacters = characterMatteAmount[sceneMatteCharacters()];
    l->grain = filmGrain(0);
    l->grainCharacters = filmGrain(1);
    l->trueBlacks = sceneTrueBlacks();
    int lighting = sceneLighting(), glow = sceneGlow(), shadows = sceneShadows(), fog = sceneFog(), grade = sceneGrade();
    int vignette = sceneVignette();
    /* Particles: fields, battles and the world map (xg-rgcf.5.11), not Battling. */
    int particles = sc.place == PC_SCENE_BATTLING ? 0 : sceneParticles();
    /* Light shafts: fields (xg-rgcf.5.16), but not those under the wide open sky, nor the world map
     * (xg-rgcf.5.47). */
    int shafts = sc.place == PC_SCENE_FIELD && !fieldOpenSky(sc.sunRoomId) ? sceneLightShafts() : 0;
    /* Cloud shadows: the world map, and the fields outdoors (xg-rgcf.5.17;
     * a field's room is its number, pcSceneView). */
    int outdoors = sc.place == PC_SCENE_WORLDMAP || (sc.place == PC_SCENE_FIELD && fieldOutdoors(sc.sunRoomId));
    int painted = sc.place == PC_SCENE_FIELD && fieldPainted(sc.sunRoomId); /* no ground there for a shadow to lie on */
    /* Leaf shadows: the forests, in place of the clouds' (xg-rgcf.5.36). */
    int leaves = sc.place == PC_SCENE_FIELD && fieldForest(sc.sunRoomId) ? sceneLeafShadows() : 0;
    int clouds = outdoors && !painted && !leaves ? sceneCloudShadows() : 0;
    sc.lightStatus = NULL;
    /* Only where it is dim: fields indoors or at night (not on the outdoor
     * list, which is by day) and battles. In daylight a warm, bright surface
     * (Lahan's roofs and sunlit walls on the world map) would pass for a
     * flame, and a fire's flicker would not show in the sun anyway. */
    int dim = sc.place != PC_SCENE_WORLDMAP && !(sc.place == PC_SCENE_FIELD && fieldOutdoors(sc.sunRoomId));
    /* Firelight: it flickers the bounce light and the glow, so it goes with
     * them, as deep as the stronger of the two is set. */
    int firelight = dim && sceneFirelight() ? (lighting > glow ? lighting : glow) : 0;
    /* Lamp halos (xg-rgcf.5.37) and lamp shadows (xg-rgcf.5.38): only where the firelight runs. */
    int halos = dim ? sceneLampHalos() : 0;
    int lampShadows = dim ? sceneLampShadows() : 0;
    /* Sun glare: outdoors by day (the world map and the outdoor fields). */
    int glare = sc.place == PC_SCENE_WORLDMAP || (sc.place == PC_SCENE_FIELD && fieldOutdoors(sc.sunRoomId)) ? sceneSunGlare() : 0;
    /* Metal sheen: wherever the game lights a model. Water glints: fields and the world map. */
    int sheen = sceneMetalSheen();
    int glints = sc.place == PC_SCENE_FIELD || sc.place == PC_SCENE_WORLDMAP ? sceneWaterGlints() : 0;
    int surfaces;
    const Reflector* reflector = fieldReflectors(sceneReflectionField(), &surfaces);
    /* The open sea: where nothing is drawn below the horizon, but only on the
     * world map and in a field outdoors whose fill is a sea. Below Shevat's
     * walkways the fill is the sky, as blue as a sea (xg-hya0). */
    int glintSea = sc.place == PC_SCENE_WORLDMAP ||
                   (sc.place == PC_SCENE_FIELD && fieldOutdoors(sc.sunRoomId) && !fieldNoSea(sc.sunRoomId));
    /* The sky keeps its colour: fields outdoors (xg-rgcf.5.34), and battles, where it is the flat backdrop in the
     * table's farthest slot (that slot's depth, less one slot). */
    int keepSky = 0;
    if (sc.place == PC_SCENE_FIELD && fieldOutdoors(sc.sunRoomId)) keepSky = fieldPainted(sc.sunRoomId) ? 2 : 1;
    if (sc.place == PC_SCENE_BATTLE) keepSky = (sc.count[0] - 2) * sc.zPerSlot;
    if (!lighting && !glow && !shadows && !fog && !grade && !particles && !vignette && !shafts && !clouds && !leaves &&
        !halos && !lampShadows && !glare && !sheen && !glints && !reflector)
        return;
    if (!sc.viewArmed || sc.screenZ <= 0) {
        sc.lightStatus = "the game gave no view for this scene";
        return;
    }
    float gain = sc.haveLightGain ? sc.lightGain : 1.0f;
    l->on = 1;
    l->all = sc.haveLightGain || sc.lightDebug == 1;
    l->top = lightTop[lighting] * gain * sc.lightingTimes;
    l->shade = sc.shadePart ? lightShade[lighting] * gain * sc.lightingTimes : 0;
    l->bounce = sc.bouncePart ? lightBounce[lighting] * gain * sc.lightingTimes : 0;
    l->figureLight = lighting && sc.characterPart && l->top > 0;
    l->glow = glowGain[glow] * gain * sc.glowTimes;
    if (sceneIsBattle() && l->top > 0 && l->glow > 0 && !settingsBool("disable_battle_flashes", 0))
        battleLight(l->battleLight, &sc.hits, sc.centerX, sc.centerY, sc.screenZ,
                    fminf(l->top / lightTop[2], l->glow / glowGain[2]));
    l->shadow = shadowDark[shadows] * gain;
    l->fogMost = fogMost[fog] * gain;
    l->fogDensity = fogDensity[fog];
    /* Battles: their flat backdrop shares the arena's farthest slot, so the
     * fog stops thickening at twice the focus distance (the backdrop takes
     * the far arena's haze, not a wall of it). The world map has its own
     * depth fog: this one is half as thick on top of it (xg-rgcf.5.3). */
    if (sc.place == PC_SCENE_BATTLE || sc.place == PC_SCENE_BATTLING) l->fogCap = 1.0f;
    if (sc.place == PC_SCENE_WORLDMAP) l->fogDensity *= 0.5f;
    l->grade = gradeAmount[grade] * gain;
    l->gradeArea = sc.gradeAreaPart ? gradeAmount[grade] * gain : 0;
    l->vignette = vignetteAmount[vignette];
    l->sheen = sheenStrength[sheen];
    l->glints = glintStrength[glints];
    if (reflector) {
        static const float water[] = {0, 0.20f, 0.36f, 0.55f};
        static const float floor[] = {0, -0.10f, -0.20f, -0.32f};
        l->reflections = (reflector->kind == MIRROR_FLOOR ? floor : water)[sc.reflections];
        l->reflectionLevel = gp0SceneWater();
        l->reflectionSea = reflector->kind == MIRROR_SEA;
    }
    l->glintSea = glintSea;
    l->keepSky = keepSky;
    l->glintDensity = glintDensity[glints];
    l->surfaceTime = (float)(hwVSyncCount() % 216000u) / 60.0f; /* seconds, over an hour that repeats */
    /* The light water throws: fields (there is no room on the world map to
     * lay its pattern in, nor a list of its waters). */
    if (sc.place == PC_SCENE_FIELD) {
        float character = DUST_HEIGHT * sc.viewScale; /* one's height in view units */
        l->waterLight = fieldDry(sc.sunRoomId) ? 0 : waterLightAmount[glints] * gain * sc.waterTimes;
        l->waterCell = sc.waterCell / WATER_CHARACTER * character;
        l->waterReach = sc.waterReach * character;
        l->waterTall = character;
        l->waterDay = outdoors;
        l->waterSea = fieldSeaRoom(sc.sunRoomId);
        l->waterFigures = sc.characterPart; /* 'Light on characters' */
    }
    /* Keep contrast: this frame is measured, and shown with the line so far. */
    if (look.on && !hiresPhotoActive()) photo = 0; /* its line moves too (layLook) */
    int keep = sceneContrastKeep();
    if (!photo) {
        rangeStep(keep);
        sc.rangeRing[sc.rangeSeq % RANGE_RING].impact = l->battleLight[1][3] > 0;
    }
    if (keep) {
        l->rangeMeasure = !hiresPhotoActive(); /* a larger photo uses the screen's line */
        l->rangeGen = photo ? -1 : sc.rangeGen;
        l->rangeSeq = sc.rangeSeq;
        if (sc.range.valid) {
            float share = keepShare[keep];
            l->rangeOn = 1;
            l->rangeMiddle = sc.range.middle;
            l->rangeTarget = sc.range.middle + share * (sc.range.target - sc.range.middle);
            l->rangeDark = 1.0f + share * (sc.range.dark - 1.0f);
            l->rangeBright = 1.0f + share * (sc.range.bright - 1.0f);
        }
    }
    l->shafts = shaftAmount[shafts] * sc.shaftsTimes;
    l->shaftTime = (float)(hwVSyncCount() % 216000u) / 60.0f; /* seconds, over an hour that repeats */
    int lampLevel = halos > lampShadows ? halos : lampShadows;
    int lampFire = lampLevel && sceneFirelight() ? lampLevel : 0;
    if (firelight || lampFire) {
        l->flickerTime = (float)(hwVSyncCount() % 216000u) / 60.0f;
        l->flickerSpeed = FLICKER_SPEED;
        l->flickerIrregular = FLICKER_IRREGULAR;
    }
    if (firelight) l->flicker = flickerDepth[firelight];
    if (halos || lampShadows) {
        l->lampHalo = lampHaloGain[halos] * gain;
        l->lampShadow = lampDark[lampShadows] * gain;
        l->lampPool = lampPoolGain[lampShadows] * gain;
        l->lampFlicker = lampFire ? flickerDepth[lampFire] : 0;
        /* In fields a character's height comes from the view's scale; in battles
         * pass 45 measures the sprites themselves (0 tells lampPool to use those). */
        l->lampHeight = sc.place == PC_SCENE_FIELD ? DUST_HEIGHT * sc.viewScale : 0.0f;
        /* Both placed and detected room lights follow Lighting and Lamp
         * shadows. Keep special views outside the 730 field archives out. */
        if (sc.place == PC_SCENE_FIELD && (unsigned)sc.sunRoomId < 730 && l->lampShadow > 0 && l->top > 0) {
            l->fixtureRoom = sc.sunRoomId;
            l->fixtureScale = sc.viewScale / 3.0f;
            l->fixtureGain = fminf(l->top / lightTop[2], l->lampShadow / lampDark[2]);
        }
    }
    if (clouds || leaves) {
        /* A cloud's or a leaf's size from the focus as the room starts
         * (CLOUD_SETTLE), then kept, so a moving camera does not change it. */
        uint32_t now = hwVSyncCount();
        if (!sc.cloudSizeSet || sc.cloudRoomId != sc.sunRoomId) {
            sc.cloudRoomId = sc.sunRoomId;
            sc.cloudSizeSet = 1;
            sc.cloudRoomStart = now;
        }
        if (now - sc.cloudRoomStart < CLOUD_SETTLE) {
            sc.cloudFocus = (float)(sc.focusZ > 0 ? sc.focusZ : 3000);
            sc.cloudScreen = sc.screenZ;
        }
        double seconds = (double)now / 60.0;
        l->clouds = (leaves ? leafDark[leaves] : cloudDark[clouds]) * gain;
        l->cloudSize = (leaves ? LEAF_PICTURE : CLOUD_PICTURE) * sc.cloudFocus / sc.cloudScreen;
        l->cloudDrift[0] = (float)fmod(seconds * (leaves ? LEAF_DRIFT_ALONG : CLOUD_DRIFT_ALONG), CLOUD_PERIOD);
        l->cloudDrift[1] = (float)fmod(seconds * (leaves ? LEAF_DRIFT_ACROSS : CLOUD_DRIFT_ACROSS), CLOUD_PERIOD);
        l->cloudFar = sc.place == PC_SCENE_FIELD; /* a field's far backdrop is a painting */
        l->leaves = leaves != 0;
    }
    if (sc.sunSet) {
        /* The room's sun in this frame's view. */
        for (int i = 0; i < 3; i++)
            l->sun[i] = sc.rot[i][0] * sc.sunRoom[0] + sc.rot[i][1] * sc.sunRoom[1] + sc.rot[i][2] * sc.sunRoom[2];
        normalize3(l->sun);
    } else {
        memcpy(l->sun, sc.up, sizeof(l->sun));
    }
    /* This scene's actors' ground points, in view space. */
    for (int k = 0; k < sc.sceneFigureCount; k++) {
        const float* r = sc.sceneFigure[k];
        for (int i = 0; i < 3; i++)
            l->figure[k][i] = (sc.matrix[i][0] * r[0] + sc.matrix[i][1] * r[1] + sc.matrix[i][2] * r[2]) / 4096.0f + sc.trans[i];
        l->figure[k][3] = sc.sceneLift[k] * sc.viewScale;
    }
    l->figures = sc.sceneFigureCount;
    l->fieldContact = sceneFieldContact();
    l->glare = glareAmount[glare];
    l->dustSize = DUST_SIZE * DUST_HEIGHT * sc.viewScale;
    l->dustCover = DUST_COVER;
    /* Footstep dust: the live puffs, in this frame's view, at the level of Particles. */
    l->dustCount = 0;
    int dustLevel = sceneFootstepDust() ? particles : 0;
    for (int i = 0; dustLevel && i < SCENE_DUST; i++) {
        uint32_t age = hwVSyncCount() - dust.puff[i].born;
        if (dust.puff[i].strength <= 0 || age >= DUST_LIFE) continue;
        const float r[3] = {dust.puff[i].map[0] - sc.origin[0], dust.puff[i].map[1], dust.puff[i].map[2] - sc.origin[1]};
        float* q = l->dust[l->dustCount++];
        for (int c = 0; c < 3; c++)
            q[c] = (sc.matrix[c][0] * r[0] + sc.matrix[c][1] * r[1] + sc.matrix[c][2] * r[2]) / 4096.0f + sc.trans[c];
        q[3] = (float)age / (float)DUST_LIFE;
        q[4] = dust.puff[i].strength * dustAmount[dustLevel];
        q[5] = dust.puff[i].seed;
        q[6] = 0;
    }
    if (sceneGearSand()) {
        for (int i = 0; i < DUST_PLANTS && l->dustCount < SCENE_DUST; i++) {
            uint32_t age = hwVSyncCount() - dust.gear.plant[i].born;
            if (dust.gear.plant[i].radius <= 0 || age >= DUST_LIFE) continue;
            const float* r = dust.gear.plant[i].room;
            float* q = l->dust[l->dustCount++];
            for (int c = 0; c < 3; c++)
                q[c] = (sc.matrix[c][0] * r[0] + sc.matrix[c][1] * r[1] + sc.matrix[c][2] * r[2]) / 4096.0f + sc.trans[c];
            q[3] = (float)age / (float)DUST_LIFE;
            q[4] = dustAmount[dustLevel];
            q[5] = dust.gear.plant[i].seed;
            q[6] = dust.gear.plant[i].radius * sc.viewScale;
        }
    }
    if (particles) {
        /* The box they wrap in: from the focus when the room starts, then
         * kept, so a moving camera does not stretch it. */
        if (!sc.particleBoxSet || sc.particleRoomId != sc.sunRoomId) {
            sc.particleRoomId = sc.sunRoomId;
            sc.particleBoxSet = 1;
            sc.particleBox = 2.5f * (float)(sc.focusZ > 0 ? sc.focusZ : 3000);
        }
        static const float sizes[] = {0.45f, 0.75f, 1.1f};
        l->particles = particles;
        l->particleSize = sizes[sc.particleSize];
        /* Seconds, over an hour that repeats (a float keeps them fine). */
        l->particleTime = (float)(hwVSyncCount() % 216000u) / 60.0f;
        l->particleBox = sc.particleBox;
        l->blurBand = d->band;
        l->blurGain = d->gain;
        l->blurRadius = d->radius;
        l->blurTilt = d->tilt;
        l->blurTiltHidden = d->tiltHidden;
        if (sc.placePart && sc.place == PC_SCENE_FIELD) l->placeKind = fieldPlaceKind(sc.sunRoomId);
        if (sc.placePart && sc.place == PC_SCENE_WORLDMAP) {
            l->placeKind = PLACE_SNOW;
            l->placeMeasure = 1;
        }
        /* On the world map roomTrans already carries the map's origin (xg-rgcf.5.53),
         * so placeOrigin stays 0 here. */
    }
    memcpy(l->up, sc.up, sizeof(l->up));
    /* The room in this view: the clouds' shadows, the water's glints, the firelight's rhythm and the particles keep
     * their places in it. In every lit scene, so a picture between two (vk_interpolation.c) can move it. On the world
     * map the render origin follows the player (pcSceneOrigin), so take the map's own origin turned into view space
     * instead and keep the player's offset for the sky dome's reach. */
    memcpy(l->roomRot, sc.rot, sizeof(l->roomRot));
    memcpy(l->roomTrans, sc.trans, sizeof(l->roomTrans));
    if (sc.place == PC_SCENE_WORLDMAP) {
        for (int i = 0; i < 3; i++) {
            l->roomOffset[i] = (sc.matrix[i][0] * sc.origin[0] + sc.matrix[i][2] * sc.origin[1]) / 4096.0f;
            l->roomTrans[i] = sc.trans[i] - l->roomOffset[i];
        }
    }
    l->screenZ = sc.screenZ;
    l->centerX = sc.centerX;
    l->centerY = sc.centerY;
    l->focus = (float)sc.focusZ;
    l->debug = sc.lightDebug;
}

void sceneFocusMeasured(float z) {
    /* One read after the view went back to the game's belongs to no scene. */
    if (!(z > 0) || !sc.autoValid) return;
    /* Eased, as a camera's focus moves: a third of the way each time. */
    sc.autoFocus += (z - sc.autoFocus) / 3.0f;
}

void pcScenePlace(int place) { sc.placeGiven = place; }

void pcSceneSpeaker(int focusZ) { sc.speakerGiven = focusZ > 0 ? focusZ : 0; }

/* The dialogue's ease toward the speaker, measured once per scene: toward 1
 * while someone speaks (and dialogue focus is on), back toward 0 after, by
 * the vblanks passed (a smoothstep of it is used). */
static void speakerEase(void) {
    uint32_t now = hwVSyncCount();
    float passed = (float)(now - sc.speakerVblank);
    sc.speakerVblank = now;
    if (passed > DIALOGUE_EASE || passed < 0) passed = DIALOGUE_EASE; /* a scene after a pause starts settled */
    int on = sc.dialogue && sc.speakerZ > 0 && sc.place == PC_SCENE_FIELD;
    if (on) sc.speakerLast = sc.speakerZ;
    float step = passed / DIALOGUE_EASE;
    sc.speakerBlend = on ? fminf(sc.speakerBlend + step, 1.0f) : fmaxf(sc.speakerBlend - step, 0.0f);
    if (sc.speakerLast <= 0) sc.speakerBlend = 0;
}

void pcSceneScripted(int scripted) { sc.scriptedGiven = scripted != 0; }

void pcSceneOrigin(int x, int z) {
    sc.originGiven[0] = (float)x / 4096.0f;
    sc.originGiven[1] = (float)z / 4096.0f;
}

/* The sprites' hold in a scripted shot, measured once per scene: toward 1
 * while the script holds a field's scene and nobody speaks, back toward 0
 * otherwise, by the vblanks passed. */
static void scriptedEase(void) {
    uint32_t now = hwVSyncCount();
    float passed = (float)(now - sc.scriptedVblank);
    sc.scriptedVblank = now;
    if (passed > SCRIPTED_EASE || passed < 0) passed = SCRIPTED_EASE; /* a scene after a pause starts settled */
    int on = sc.scripted && sc.speakerZ <= 0 && sc.place == PC_SCENE_FIELD;
    float step = passed / SCRIPTED_EASE;
    sc.scriptedBlend = on ? fminf(sc.scriptedBlend + step, 1.0f) : fmaxf(sc.scriptedBlend - step, 0.0f);
}

/* The longest a frame takes, in vblanks (a 15 Hz room): older points are stale. */
#define FIGURE_STALE 4u

static int registerFigure(int x, int y, int z, float lift) {
    uint32_t vblank = hwVSyncCount();
    /* Points given long before (no scene registered since: a menu, a
     * movie) are not this frame's. */
    if (vblank - sc.figureVblank > FIGURE_STALE) sc.figureCount = 0;
    sc.figureVblank = vblank;
    for (int k = 0; k < sc.figureCount; k++) {
        if (sc.figureRoom[k][0] == (float)x && sc.figureRoom[k][1] == (float)y && sc.figureRoom[k][2] == (float)z) {
            /* An actor on the ground still makes contact under a jumping one. */
            sc.figureLift[k] = fminf(sc.figureLift[k], lift);
            return 1;
        }
    }
    if (sc.figureCount >= SCENE_FIGURES) return 0;
    sc.figureRoom[sc.figureCount][0] = (float)x;
    sc.figureRoom[sc.figureCount][1] = (float)y;
    sc.figureRoom[sc.figureCount][2] = (float)z;
    sc.figureLift[sc.figureCount] = lift;
    sc.figureCount++;
    return 1;
}

void pcSceneFigure(int x, int y, int z) {
    registerFigure(x, y, z, 0);
}

void pcSceneFieldShadow(void* prim, int x, int groundY, int z, int actorY) {
    float lift = fmaxf(0, (float)groundY - (float)actorY);
    if (registerFigure(x, groundY, z, lift)) pcGeometryPrim(prim, PC_GEOMETRY_FIELD_SHADOW);
}

/* The room's sun from this view: SUN_ELEVATION above the ground, from the
 * camera's left and a little from beyond the scene, kept in room space. */
static void setSun(void) {
    float target[3] = {-0.7071f, 0.0f, 0.7071f}; /* left and away from the camera, in view space */
    float d = target[0] * sc.up[0] + target[1] * sc.up[1] + target[2] * sc.up[2];
    float h[3] = {target[0] - d * sc.up[0], target[1] - d * sc.up[1], target[2] - d * sc.up[2]};
    normalize3(h);
    float e = SUN_ELEVATION * 3.14159265f / 180.0f;
    float sun[3];
    for (int i = 0; i < 3; i++) sun[i] = sc.up[i] * sinf(e) + h[i] * cosf(e);
    /* View to room: the rotation's transpose. */
    for (int j = 0; j < 3; j++) sc.sunRoom[j] = sc.rot[0][j] * sun[0] + sc.rot[1][j] * sun[1] + sc.rot[2][j] * sun[2];
    normalize3(sc.sunRoom);
    sc.sunSet = 1;
}

void pcSceneView(const short rotation[3][3], const int translation[3], int screenZ, int centerX, int centerY, int room) {
    sc.viewGiven = 0;
    if (rotation == NULL || translation == NULL || screenZ <= 0) return;
    /* The room's up (its y axis points down, as the PS1's does) in view
     * space: minus the matrix's second column, made unit length (the
     * field's matrix is a rotation times 3). light.comp's top light keeps
     * the agreed response of 3 on its own. */
    float up[3] = {-(float)rotation[0][1], -(float)rotation[1][1], -(float)rotation[2][1]};
    float length = sqrtf(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
    if (length <= 0) return;
    for (int i = 0; i < 3; i++) sc.up[i] = up[i] / length;
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            sc.matrix[i][j] = (float)rotation[i][j];
            sc.rot[i][j] = (float)rotation[i][j] / length; /* the columns share the scale */
        }
        sc.trans[i] = (float)translation[i];
    }
    sc.viewScale = length / 4096.0f;
    sc.screenZ = (float)screenZ;
    sc.centerX = (float)centerX;
    sc.centerY = (float)centerY;
    sc.viewGiven = 1;
    room = sceneRoom(room, sc.sunRoomId, sc.sunSet, &sc.roomLoaded);
    if (!sc.sunSet || room != sc.sunRoomId) {
        sc.sunRoomId = room;
        setSun();
    }
}

void pcSceneLoaded(void) {
    sc.roomLoaded = 1;
    memset(&dust.gear, 0, sizeof(dust.gear));
}

void pcSceneDepth(const void* mainOt, int mainCount, const void* groundOt, int groundCount, int zPerSlot,
                  const void* uiTag, int focusZ, int pictureSlot) {
    sc.armed = 0;
    /* The actors' points given since the last registration are this scene's. */
    sc.sceneFigureCount = hwVSyncCount() - sc.figureVblank > FIGURE_STALE ? 0 : sc.figureCount;
    memcpy(sc.sceneFigure, sc.figureRoom, (size_t)sc.sceneFigureCount * sizeof(sc.sceneFigure[0]));
    memcpy(sc.sceneLift, sc.figureLift, (size_t)sc.sceneFigureCount * sizeof(sc.sceneLift[0]));
    sc.figureCount = 0;
    sc.place = sc.placeGiven; /* for this scene only, as the view */
    sc.placeGiven = PC_SCENE_FIELD;
    if (!sc.action.given || sc.place != PC_SCENE_BATTLE) sc.action = (BattleFocus){0};
    sc.action.given = 0;
    sc.speakerZ = sc.speakerGiven; /* for this scene only too */
    sc.speakerGiven = 0;
    sc.scripted = sc.scriptedGiven;
    sc.scriptedGiven = 0;
    memcpy(sc.origin, sc.originGiven, sizeof(sc.origin));
    memset(sc.originGiven, 0, sizeof(sc.originGiven));
    if (sceneFootstepDust() && sceneParticles())
        dustStep(&dust, hwVSyncCount(), sc.sunRoomId, (const float (*)[3])sc.sceneFigure, sc.sceneFigureCount, sc.origin);
    /* The view is for this scene only: a scene registered without one is not lit. */
    sc.viewArmed = sc.viewGiven;
    sc.viewGiven = 0;
    if (hideEffects || !sceneWantsCopy() || gpuCapturing()) return;
    if (mainOt == NULL || mainCount <= 0 || uiTag == NULL || zPerSlot <= 0) return;
    sc.focusCentre = focusZ == PC_SCENE_FOCUS_CENTRE;
    if (sc.focusCentre) {
        /* From where the game's view last focused, eased to what the centre holds. */
        if (!sc.autoValid) sc.autoFocus = sc.lastFocus > 0 ? (float)sc.lastFocus : 3000.0f;
        sc.autoValid = 1;
        focusZ = (int)(sc.autoFocus + 0.5f);
    } else {
        sc.autoValid = 0;
        if (focusZ > 0) sc.lastFocus = focusZ;
    }
    sc.table[0] = mainOt;
    sc.count[0] = mainCount;
    sc.table[1] = groundOt;
    sc.count[1] = groundOt != NULL ? groundCount : 0;
    sc.zPerSlot = zPerSlot;
    sc.uiTag = uiTag;
    sc.focusZ = focusZ;
    speakerEase();
    scriptedEase();
    sc.pictureSlot = pictureSlot;
    sc.armed = 1;
    sceneWalkOn = 1;
}

/* The walk starts: the device takes the scene, or the frame is drawn as
 * without the option. */
/* A walk DrawOTagEnv starts at its draw environment's packet (libgpu.c): the
 * scene's frame is the area that packet sets, so the scene starts at the next
 * tag, once it is drawn (Battling: its two display buffers alternate, and the
 * area before the packet is the other buffer's). */
const void* sceneWalkEnvTag;
static const void* walkEnvTag;
static int walkPending;

static void walkStart(void);

void sceneWalkBegin(void) {
    if (!sc.armed) {
        sceneWalkOn = 0;
        return;
    }
    sc.armed = 0;
    sc.drawing = 0;
    sc.status = NULL;
    walkEnvTag = sceneWalkEnvTag;
    walkPending = walkEnvTag != NULL;
    if (!walkPending) walkStart();
}

static SceneArea paintingPicture(void);

static void walkStart(void) {
    walkPending = 0;
    sc.hits = (BattleImpacts){0};
    if (sc.focusZ <= 0) {
        /* The look-at point is behind the view, or the game gave none. */
        sc.status = "no focus point in this view";
    } else if (wideBlockReasons() & PC_WIDE_BLOCK_MOVIE) {
        sc.status = "a movie-backed scene";
    } else {
        VRect narrow, wide;
        int inset[2] = {0, 0};
        int rects = gp0SceneRects(&narrow, &wide, inset);
        sc.frameRows = rects ? narrow.y1 - narrow.y0 + 1 : 0;
        sc.frameWide = rects == 2;
        if (rects) sc.frameNarrow = narrow;
        if (rects == 2) {
            sc.frameWideRect = wide;
            sc.frameInset = inset[0];
            sc.frameInsetY = inset[1];
        }
        if (rects == 0) {
            sc.status = "no frame";
        } else {
            gp0Flush(); /* what was drawn before the scene has no depth */
            if (gvkSceneBegin(narrow, rects == 2 ? &wide : NULL, inset[0], inset[1])) {
                sc.drawing = 1;
            } else {
                look.preparing = gvkScenePreparing();
                sc.status = look.preparing      ? "being prepared (shaders compiling)"
                            : gvkHiScale() == 0 ? "no display copy yet"
                                                : "not available on this device, or without memory for it";
            }
        }
    }
    if (!sc.drawing) {
        sceneWalkOn = 0;
        if (sc.log) gpuLog("scene: not drawn: %s", sc.status);
        return;
    }
    gp0ScenePicture(paintingPicture(), sc.frameWide);
    gp0SceneDepth(1, SCENE_Z_NONE);
}

/* A view with nothing at its look-at point (xg-8eua): Lahan's painted
 * overview (field 4) is one flat picture well past the point the script
 * aims the camera at, so by the look-at point's depth all of it was out of
 * focus and in the fog, a blurred grey rectangle on the black around it
 * (whose own fade to black along its lower edge then showed as an edge).
 * When everything a field draws lies beyond the look-at point, the focus is
 * the nearest of it: a flat picture is then sharp and clear all over, and a
 * view past a ledge focuses on the ledge. Rooms with anything at or before
 * the point (the floor under the camera's target, in every walked room) are
 * as before, and the two meet without a step. In a painted view, in a frame of
 * any width, only what is in its picture counts (scene_span.h sceneFocus):
 * something nearer beside it or off the screen, as the crane of Dazil's dig
 * (field 39), would put the painting out of focus (xg-2vsas). The game drops
 * most of that itself in a frame that is not wide, but smooth motion records
 * what is off the screen, and its depth counts for `all`. painting: this
 * scene's (paintedView). */
static void focusOnNearest(const SceneDepths* all, const SceneSpan* span, int painting) {
    sc.focusRaised = 0;
    if (sc.place != PC_SCENE_FIELD || sc.focusCentre || sc.lookAtZ <= 0 || sc.lookAtOnly) return;
    float focus = sceneFocus(span, painting, all->nearest, (float)sc.lookAtZ);
    if (focus <= (float)sc.lookAtZ) return;
    sc.focusRaised = sc.lookAtZ;
    sc.focusZ = (int)(focus + 0.5f);
}

/* A painted view narrower than the wide frame (xg-omkz): as its shot starts,
 * Lahan's overview covers the PS1's picture from side to side but not the
 * wide one (a twentieth of a 16:9 frame's width is black on each side, with
 * a hard edge, until the camera has zoomed in). The scene of such a frame is
 * scaled up about the frame's centre until what it shows from side to side
 * fills the frame, its top and bottom cut by the frame: never past the
 * painting's side edges, so no black is beside it, and never less than the
 * 4:3 picture. Only the scene: it is done as the scene ends (showCover),
 * before the text boxes, portraits and narration are drawn, which keep their
 * size and place (scaled with it, Dazil's dig, field 39, had its text box cut
 * by the screen's edge: xg-2vsas).
 *
 * On a frame wider than 16:9 (xg-y112) a painted view is the 16:9 picture,
 * whole, in the middle of the frame, for all of its shot: the painting was
 * made for a 4:3 picture and ends not far beyond a 16:9 one (a 32:9 frame it
 * never covers). Its scale is then the one a 16:9 frame has, 1 once the
 * painting covers that, and the scene's sides beyond the 16:9 picture are
 * made black with it. The interface may lie over that black: the field moves
 * a text box as far out as the whole frame goes.
 *
 * A painted view is a scripted field shot of one flat picture, alone or with
 * figures in front of it: scene_span.h scenePainted says which. Only what is
 * in the picture it fills counts: scenery drawn beside it, on a wider frame or
 * off the screen (the crane at the right of Dazil's dig), says nothing about
 * it. Figures are scaled with it, as one scene. The room's number tells
 * nothing: it is already the next room's for the last second of Lahan's
 * painting. Its
 * side edges run between the corners gp0 found; over the frame's rows, the
 * point of each farthest in is as far as it reaches, less COVER_MARGIN
 * pixels (a picture between two frames moves a fraction of one). */
#define COVER_MARGIN 1.0f

/* Half the width of the picture a painted view fills, about the frame's
 * centre, in the frame's pixels: the frame's (what was drawn, when the margin
 * is capped short of it), or the 16:9 picture's in the middle of a wider one. */
static float paintingHalf(float drawn, int* middle) {
    int aw = 0, ah = 0;
    presentAspect(&aw, &ah);
    float frame = wideFrameHalf(aw, ah), wide169 = wideFrameHalf(16, 9);
    if (frame <= 0 || frame > drawn) frame = drawn;
    *middle = wide169 > 0 && frame > wide169 + 0.5f;
    return *middle ? wide169 : frame;
}

/* The scene's frame where its polygons are measured (scene_span.h
 * sceneSpanPass): in the wide target, or in VRAM when it is not wide. */
static VRect measuredFrame(void) { return sc.frameWide ? sc.frameWideRect : sc.frameNarrow; }

static SceneArea frameArea(void) {
    VRect r = measuredFrame();
    return (SceneArea){(float)r.x0, (float)r.y0, (float)r.x1 + 1.0f, (float)r.y1 + 1.0f};
}

/* That picture, for gp0's span of the scene now starting, and COVER_MARGIN
 * more on each side: what touches the picture's side is in it, and a painting
 * made of several polygons is known as far out as coverPainting needs it.
 * A frame that is not wide is all picture: nothing is scaled in it, and only
 * the focus asks. */
static SceneArea paintingPicture(void) {
    SceneArea frame = frameArea();
    if (!sc.frameWide) return scenePicture(frame, 0);
    int middle;
    return scenePicture(frame, paintingHalf(0.5f * (frame.x1 - frame.x0), &middle) + COVER_MARGIN);
}

/* Where the edge from a to b lies within rows y0..y1, at the end farther
 * along `inward` (+1 right, -1 left); 0 when it crosses none of them. */
static int edgeWithin(const float* a, const float* b, float y0, float y1, float inward, float* x) {
    if (a[1] > b[1]) {
        const float* t = a;
        a = b;
        b = t;
    }
    float from = fmaxf(a[1], y0), to = fminf(b[1], y1);
    if (from > to || b[1] - a[1] <= 0) return 0;
    float xa = a[0] + (b[0] - a[0]) * (from - a[1]) / (b[1] - a[1]);
    float xb = a[0] + (b[0] - a[0]) * (to - a[1]) / (b[1] - a[1]);
    *x = (xa - xb) * inward > 0 ? xa : xb;
    return 1;
}

/* The 4:3 picture's place in the wide frame, or the whole of one that is not wide. */
static SceneArea narrowPicture(void) {
    if (!sc.frameWide) return frameArea();
    float x = (float)(sc.frameWideRect.x0 + sc.frameInset), y = (float)(sc.frameWideRect.y0 + sc.frameInsetY);
    return (SceneArea){x, y, x + (float)(sc.frameNarrow.x1 - sc.frameNarrow.x0 + 1),
                       y + (float)(sc.frameNarrow.y1 - sc.frameNarrow.y0 + 1)};
}

/* What this scene is (scenePainted), asked once as it ends and before its
 * focus and its scale, which depend on it. In a frame of any width:
 * sc.painting is the scene's before it, wide or not, so a view goes on as what
 * it was when the player changes the picture's shape in a shot, and nothing is
 * left of a shot seen before the last change. */
static int paintedView(const SceneSpan* span) {
    int shot = sc.place == PC_SCENE_FIELD && sc.scripted && !sc.focusCentre && sc.lookAtZ > 0;
    sc.painting = shot ? scenePainted(span, narrowPicture(), (float)sc.lookAtZ, sc.painting) : SCENE_NOT_PAINTED;
    return sc.painting;
}

static void coverPainting(const SceneSpan* span, int painting) {
    sc.cover = sc.coverHalf = 0;
    if (!sc.frameWide) return;
    float left, right;
    float x0 = (float)sc.frameWideRect.x0, x1 = (float)sc.frameWideRect.x1 + 1.0f;
    float y0 = (float)sc.frameWideRect.y0, y1 = (float)sc.frameWideRect.y1 + 1.0f;
    SceneArea narrowArea = narrowPicture();
    float inner0 = narrowArea.x0, inner1 = narrowArea.x1;
    if (painting && presentAspect(NULL, NULL) == PRESENT_ASPECT_WIDE &&
        edgeWithin(span->corner[0], span->corner[3], y0, y1, 1.0f, &left) &&
        edgeWithin(span->corner[2], span->corner[1], y0, y1, -1.0f, &right) && left <= inner0 && right >= inner1) {
        /* Half widths about the frame's centre, in the frame's pixels: the
         * 4:3 picture, the painting, and the picture it is to fill. */
        float centre = 0.5f * (x0 + x1), narrow = 0.5f * (inner1 - inner0);
        float reach = fminf(centre - left, right - centre) - COVER_MARGIN;
        int middle; /* the frame is wider than 16:9: the 16:9 picture in the middle */
        float fill = paintingHalf(0.5f * (x1 - x0), &middle), show = fill;
        if (show > reach) show = reach;
        if (show < narrow) show = narrow;
        sc.cover = fill / show;
        if (sc.cover <= 1.0005f) sc.cover = middle ? 1.0f : 0;
        if (middle) sc.coverHalf = fill;
    }
}

/* The painted view's scale, once the scene is drawn and has its effects and
 * before anything of the interface is: in the wide target and its copy, and
 * at the same point of smooth motion's pictures. Where the device cannot, the
 * present pass scales the finished frame, interface and all (present.c
 * coverLayout). One or the other: a frame scaled here has no scale left for
 * the present pass. */
static void showCover(void) {
    if (!sc.frameWide) return;
    VRect r = sc.frameWideRect;
    int rows = r.y1 - r.y0 + 1, shown = gpuDisplay()->h;
    /* The rows below those the display shows; with expanded framing the wide
     * frame has more rows than VRAM's, and the screen shows them all. */
    int expanded = rows != sc.frameNarrow.y1 - sc.frameNarrow.y0 + 1;
    SceneCover cover = {sc.cover, sc.coverHalf, !expanded && shown > 0 && rows > shown ? rows - shown : 0};
    int scaled = sc.cover > 0 && gvkSceneCover(&cover);
    if (scaled) {
        wideSceneScaled(sc.frameNarrow.x0, sc.frameNarrow.y0, r, &cover);
        interpolationSceneCover(&cover, r);
    }
    wideSceneCover(sc.frameNarrow.x0, sc.frameNarrow.y0, scaled ? 0 : sc.cover);
}

static void finish(int reached) {
    if (!sc.drawing) return;
    sc.drawing = 0;
    sceneWalkOn = 0;
    gp0Flush(); /* the scene's last batch writes its depth before the blur reads it */
    gp0SceneDepth(0, SCENE_Z_NONE);
    SceneDepths all;
    SceneSpan span;
    gp0SceneSpan(&all, &span);
    sc.lookAtZ = sc.focusZ;
    int painting = paintedView(&span);
    focusOnNearest(&all, &span, painting);
    coverPainting(&span, painting);
    SceneParams p;
    sceneParams(&p);
    if (reached && p.light.leaves) sceneTintAhead(sc.uiTag, p.light.leafTint);
    /* A walk that never reached the UI tag drew something else: no effect. */
    gvkSceneEnd(reached ? &p : NULL);
    interpolationSceneEnd(reached ? &p : NULL);
    showCover();
    sc.scenes++;
    if (sc.log) {
        gpuLog("scene: %u focus %d%s band %.3f radius %.2f%s", sc.scenes, sc.focusZ, sc.focusCentre ? " (centre)" : "",
               p.dof.band, p.dof.radius, reached ? "" : " (no UI tag: not blurred)");
        if (sc.focusRaised) gpuLog("scene: %u focus on the nearest drawn (the look-at point is at %d)", sc.scenes, sc.focusRaised);
        VRect frame = measuredFrame();
        if (span.corners)
            gpuLog("scene: %u depths %.0f to %.0f, in the picture %.0f to %.0f (scenery %.0f to %.0f), corners %.1f,%.1f %.1f,%.1f %.1f,%.1f %.1f,%.1f in %d..%d x %d..%d, shown at %.4f%s",
                   sc.scenes, all.nearest, all.farthest, span.nearest, span.farthest, span.sceneryNearest,
                   span.sceneryFarthest, span.corner[0][0], span.corner[0][1],
                   span.corner[2][0], span.corner[2][1], span.corner[3][0], span.corner[3][1], span.corner[1][0], span.corner[1][1],
                   frame.x0, frame.x1, frame.y0, frame.y1,
                   sc.cover > 0 ? sc.cover : 1.0f, sc.painting == SCENE_PAINTED ? " (a painted view)" : sc.painting ? " (a painted view behind figures)" : "");
        if (sc.speakerBlend > 0)
            gpuLog("scene: %u speaker %d blend %.2f focus %.0f", sc.scenes, sc.speakerLast, sc.speakerBlend, p.dof.focus);
        if (sc.action.from || sc.action.to)
            gpuLog("scene: %u battle focus %x to %x blend %.2f focus %.0f", sc.scenes, sc.action.from, sc.action.to,
                   sc.action.blend, p.dof.focus);
        if (sc.scripted || sc.scriptedBlend > 0)
            gpuLog("scene: %u scripted %d blend %.2f sprites sharp %d/256 (vblank %u)", sc.scenes, sc.scripted, sc.scriptedBlend,
                   p.dof.figures, hwVSyncCount());
        if (p.dof.tilt > 0) gpuLog("scene: %u tilt-shift %.1f, %d rows not shown", sc.scenes, p.dof.tilt, p.dof.tiltHidden);
        if (p.light.on)
            gpuLog("scene: %u light top %.2f shade %.2f bounce %.2f glow %.2f fog %.2f grade %.2f up %.3f %.3f %.3f screen %.0f figures %d room %d",
                   sc.scenes, p.light.top, p.light.shade, p.light.bounce, p.light.glow, p.light.fogMost, p.light.grade,
                   p.light.up[0], p.light.up[1], p.light.up[2], p.light.screenZ, p.light.figures, sc.sunRoomId);
        if (p.light.shafts > 0) gpuLog("scene: %u light shafts %.2f time %.2f", sc.scenes, p.light.shafts, p.light.shaftTime);
        if (p.light.reflections != 0)
            gpuLog("scene: %u reflections on %s %.2f, half transparent water %.0f below%s", sc.scenes,
                   p.light.reflections > 0 ? "water" : "floor", fabsf(p.light.reflections), p.light.reflectionLevel,
                   p.light.reflectionSea ? " (open sea)" : "");
        if (p.light.waterLight > 0)
            gpuLog("scene: %u light from water %.2f cell %.0f reach %.0f character %.0f%s%s%s", sc.scenes, p.light.waterLight,
                   p.light.waterCell, p.light.waterReach, p.light.waterTall, p.light.waterDay ? " by day" : "",
                   p.light.waterSea ? " at sea" : "", p.light.waterFigures ? " on characters" : "");
        if (sceneFilmOn(&p.light))
            gpuLog("scene: %u film matte %.2f characters %.2f grain %.3f characters %.3f true blacks %s", sc.scenes,
                   p.light.matte, p.light.matteCharacters, p.light.grain, p.light.grainCharacters,
                   blackNames[p.light.trueBlacks]);
        if (sceneFootstepDust() && sceneParticles())
            gpuLog("scene: %u footstep dust %d puffs, %d feet, fastest %.4f, first %.0f %.0f %.0f, scale %.2f", sc.scenes,
                   p.light.dustCount, dust.count, dust.fastest, dust.count ? dust.foot[0][0] : 0.0, dust.count ? dust.foot[0][1] : 0.0,
                   dust.count ? dust.foot[0][2] : 0.0, sc.viewScale);
        if (sceneFootstepDust() && p.light.dustCount > 0) {
            const float* q = p.light.dust[0];
            gpuLog("scene: %u puff 0 view %.0f %.0f %.0f age %.2f strength %.2f screen %.1f %.1f (centre %.0f %.0f, screenZ %.0f)",
                   sc.scenes, q[0], q[1], q[2], q[3], q[4], q[2] > 0 ? q[0] * sc.screenZ / q[2] + sc.centerX : -1.0,
                   q[2] > 0 ? q[1] * sc.screenZ / q[2] + sc.centerY : -1.0, sc.centerX, sc.centerY, sc.screenZ);
        }
        if (p.light.clouds > 0)
            gpuLog("scene: %u %s shadows %.2f size %.0f drift %.3f %.3f", sc.scenes, p.light.leaves ? "leaf" : "cloud",
                   p.light.clouds, p.light.cloudSize, p.light.cloudDrift[0], p.light.cloudDrift[1]);
        if (p.light.leaves)
            gpuLog("scene: %u the game's tint takes %.2f %.2f %.2f", sc.scenes, p.light.leafTint[0], p.light.leafTint[1],
                   p.light.leafTint[2]);
        if (p.light.lampHalo > 0)
            gpuLog("scene: %u lamp halos %.3f flicker %.2f", sc.scenes, p.light.lampHalo, p.light.lampFlicker);
        if (p.light.lampShadow > 0)
            gpuLog("scene: %u lamp shadows %.2f pool %.2f height %.1f flicker %.2f", sc.scenes, p.light.lampShadow,
                   p.light.lampPool, p.light.lampHeight, p.light.lampFlicker);
        if (p.light.particles > 0)
            gpuLog("scene: %u particles %d size %.2f time %.2f box %.0f blur %.3f %.2f %.2f place %d%s", sc.scenes,
                   p.light.particles, p.light.particleSize, p.light.particleTime, p.light.particleBox, p.light.blurBand,
                   p.light.blurGain, p.light.blurRadius, p.light.placeKind, p.light.placeMeasure ? " (measure snow)" : "");
    }
}

int sceneWalkFast(const void** envTag, const void** uiTag, const void* table[2], size_t bytes[2]) {
    if (!sceneWalkOn) return 0;
    *envTag = walkPending ? walkEnvTag : NULL;
    *uiTag = sc.uiTag;
    table[0] = sc.table[0];
    bytes[0] = sc.table[0] != NULL ? (size_t)sc.count[0] * sizeof(OTag) : 0;
    table[1] = sc.table[1];
    bytes[1] = sc.table[1] != NULL ? (size_t)sc.count[1] * sizeof(OTag) : 0;
    return 1;
}

void sceneWalkTag(const void* tag) {
    if (walkPending) {
        if (tag == walkEnvTag) return; /* its packet, the area, is written after this */
        walkStart();
    }
    if (!sc.drawing) return;
    const OTag* t = tag;
    if (t == sc.uiTag) {
        finish(1);
        return;
    }
    for (int k = 0; k < TABLES; k++) {
        /* A packet and the ordering tables can be separate C objects. */
        uintptr_t offset = (uintptr_t)t - (uintptr_t)sc.table[k];
        if (sc.table[k] != NULL && offset < (size_t)sc.count[k] * sizeof(OTag) && offset % sizeof(OTag) == 0) {
            int slot = (int)(offset / sizeof(OTag));
            /* The middle of the slot; slot 0 is the nearest and still a depth. */
            float z = k == 1 && slot == sc.pictureSlot ? SCENE_Z_SHARP : (float)slot * (float)sc.zPerSlot + 0.5f * (float)sc.zPerSlot;
            gp0SceneDepth(1, z);
            return;
        }
    }
}

void sceneWalkEnd(void) {
    if (walkPending) {
        walkPending = 0;
        sceneWalkOn = 0; /* a walk of the environment's packet alone: no scene in it */
        return;
    }
    finish(0);
    sceneWalkOn = 0;
}
