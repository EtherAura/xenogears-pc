/* Compare the two display copies with independent draws, lighting, depth
 * of field and particles. Read the complete words, including coverage,
 * mask and the pixels just outside the inset. */
#include <math.h>
#include <stdlib.h>

#include "common.h"
#include "psyq.h"
#include "pc_interpolation.h"
#include "pc_scene.h"
#include "gte_pc.h"
#include "gpu/field_places.h"
#include "gpu/gear_contact.h"
#include "gpu/vk_internal.h"
#include "gpu/interpolation.h"
#include "system/env.h"
#include "system/photo.h"
#include "system/settings.h"
#include "system/speedup.h"
#include "test/env.h"
static int checks;
#include "test/check.h"

/* An odd width leaves half a 24-column block at 12x. */
enum { GRID = 16, SIDE = GRID * 2, MARGIN = 8, WIDTH = SIDE + 2 * MARGIN + 1, MAX_SCALE = 12 };
typedef struct {
    uint32_t narrow[SIDE * SIDE * MAX_SCALE * MAX_SCALE];
    uint32_t wide[WIDTH * SIDE * MAX_SCALE * MAX_SCALE];
} Picture;

extern int testPhoto;
extern uint32_t testVblank;

static void viewParams(SceneParams* p, int room, int focus, int shift) {
    static const short identity[3][3] = {{4096, 0, 0}, {0, 4096, 0}, {0, 0, 4096}};
    static OTag table[2], ui;
    pcSceneView(identity, (int[3]){shift, 0, 0}, 40, SIDE / 2 + shift, SIDE / 2, room);
    pcSceneDepth(table, 2, NULL, 0, 16, &ui, focus, -1);
    sceneParams(p);
}

static int fieldShadowContact(void) {
    int shadows = sceneShadows();
    SceneParams p;
    sceneSetShadows(2);
    pcSceneFieldShadow(NULL, 0, 10, 100, -14);
    pcSceneFieldShadow(NULL, 40, 10, 100, 10);
    pcSceneFieldShadow(NULL, 40, 10, 100, -8);
    viewParams(&p, 17, 100, 0);
    CHECK(p.light.fieldContact > 0 && p.light.fieldContact < 18);
    CHECK(p.light.figures == 2);
    CHECK(p.light.figure[0][1] == 10 && p.light.figure[0][3] == 24);
    CHECK(p.light.figure[1][3] == 0);
    pcSceneFieldShadow(NULL, 0, 10, 100, 10);
    viewParams(&p, 17, 100, 0);
    CHECK(p.light.figures == 1 && p.light.figure[0][3] == 0);
    sceneHideEffects(1);
    CHECK(sceneFieldContact() == 0);
    sceneHideEffects(0);
    pcScenePlace(PC_SCENE_BATTLE);
    pcSceneFigure(0, 0, 100);
    viewParams(&p, 0x10000, 100, 0);
    CHECK(p.light.fieldContact == 0);
    sceneSetShadows(0);
    pcSceneFigure(0, 0, 100);
    viewParams(&p, 17, 100, 0);
    CHECK(p.light.fieldContact == 0);
    sceneSetShadows(shadows);
    return 0;
}

static void battleView(SceneParams* p, uint32_t vb, unsigned subjects, const int depth[11], int camera) {
    testVblank = vb;
    pcSceneBattleFocus(subjects, depth);
    pcScenePlace(PC_SCENE_BATTLE);
    viewParams(p, 0x10000, camera, 0);
}

/* The sharp range follows the acting pair through a camera cut. The
 * lighting, idle views and scenes without a turn still use the camera. */
static int battleFocus(void) {
    int dof = sceneDof(), range = sceneDofFocus(), battle = sceneDofBattle(), lighting = sceneLighting();
    SceneParams p;
    int depth[11] = {100, 144, 120, 200};
    sceneSetLighting(1);
    sceneSetDof(2);
    sceneSetDofFocus(0);
    sceneSetDofBattle(1);
    CHECK(pcSceneBattleFocusWanted());
    battleView(&p, 100, 7, depth, 150);
    CHECK(p.dof.focus == 150 && p.dof.band == 0.18f);
    depth[0] = 200;
    depth[1] = 288;
    depth[2] = 240;
    battleView(&p, 106, 7, depth, 300);
    CHECK(p.dof.focus == 270 && p.light.focus == 300);
    battleView(&p, 112, 7, depth, 300);
    CHECK(p.dof.focus == 240 && p.light.focus == 300);
    CHECK(p.dof.band >= 1.0f - 200.0f / p.dof.focus && p.dof.band >= 1.0f - p.dof.focus / 288.0f);
    battleView(&p, 114, 9, depth, 300);
    battleView(&p, 120, 9, depth, 300);
    CHECK(p.dof.focus == 220);
    battleView(&p, 126, 9, depth, 300);
    CHECK(p.dof.focus == 200 && p.dof.band == 0.09f);
    battleView(&p, 128, 0, depth, 300);
    battleView(&p, 134, 0, depth, 300);
    CHECK(p.dof.focus == 250);
    battleView(&p, 140, 0, depth, 300);
    CHECK(p.dof.focus == 300 && p.dof.band == 0.18f);
    battleView(&p, 142, 17, depth, 300); /* missing target */
    battleView(&p, 154, 17, depth, 300);
    CHECK(p.dof.focus == 300 && p.dof.band == 0.18f);
    battleView(&p, 156, 9, depth, 300);
    battleView(&p, 168, 9, depth, 300);
    viewParams(&p, 5, 180, 0);
    CHECK(p.dof.focus == 180 && p.dof.band == 0.18f);
    sceneSetDof(0);
    CHECK(!pcSceneBattleFocusWanted());
    sceneSetDofBattle(0);
    sceneSetDof(2);
    CHECK(!pcSceneBattleFocusWanted());
    sceneSetLighting(lighting);
    sceneSetDofBattle(battle);
    sceneSetDofFocus(range);
    sceneSetDof(dof);
    testVblank = 0;
    pcSceneDepth(NULL, 0, NULL, 0, 0, NULL, 0, -1);
    sceneWalkBegin();
    return 0;
}

/* A fighter is as deep as its model. Both ends of a large one stay as good
 * as sharp, an ordinary one changes next to nothing, and a wing beside the
 * eye still leaves the scene behind it its blur. */
static int battleReach(void) {
    int dof = sceneDof(), range = sceneDofFocus(), battle = sceneDofBattle();
    int depth[BATTLE_FIGHTERS] = {2120, 0, 0, 1965};
    SceneParams p;
    sceneSetDof(2);
    sceneSetDofFocus(0);
    sceneSetDofBattle(1);
    battleView(&p, 1000, 9, depth, 2000);
    battleView(&p, 1012, 9, depth, 2000);
    float flat = p.dof.focus;
    CHECK(fabsf(flat - sqrtf(2120.0f * 1965.0f)) < 0.01f && p.dof.band == 0.09f);
    /* After a pause, as after a cut, it is taken as it is. */
    pcSceneBattleReach(3, 1965, 1694, 3000);
    pcSceneBattleReach(3, 0, 2400, 5398); /* a part of its own on one of its bones */
    battleView(&p, 1100, 9, depth, 2000);
    float whole = p.dof.focus;
    CHECK(fabsf(whole - sqrtf(1694.0f * 5398.0f)) < 0.01f);
    CHECK(1.0f - whole / 5398.0f < p.dof.band + 0.041f && 1.0f - 1694.0f / whole < p.dof.band + 0.041f);
    CHECK(1.0f - 1965.0f / whole < p.dof.band - 0.019f && p.dof.band < 0.41f);
    /* From one frame to the next it shrinks slowly and grows fast. */
    pcSceneBattleReach(3, 1965, 1865, 2065);
    battleView(&p, 1101, 9, depth, 2000);
    CHECK(p.dof.focus < whole && p.dof.focus > whole * 0.96f);
    for (int i = 0; i < 200; i++) {
        pcSceneBattleReach(0, 2120, 2020, 2220);
        pcSceneBattleReach(3, 1965, 1865, 2065);
        battleView(&p, 1102 + i, 9, depth, 2000);
    }
    CHECK(fabsf(p.dof.focus / flat - 1.0f) < 0.01f && p.dof.band == 0.09f);
    for (int i = 0; i < 16; i++) {
        pcSceneBattleReach(3, 1965, 1694, 5398);
        battleView(&p, 1302 + i, 9, depth, 2000);
        CHECK(p.dof.focus < whole && (i || p.dof.focus < flat * 1.25f));
    }
    CHECK(p.dof.focus > whole * 0.99f);
    /* The model's own middle is where the fighter was drawn. */
    pcSceneBattleReach(3, 2165, 2165, 2165);
    battleView(&p, 1400, 9, depth, 2000);
    CHECK(fabsf(p.dof.focus - sqrtf(2120.0f * 2165.0f)) < 0.01f);
    /* Calls that name no fighter or no depths, and a fighter not in the turn. */
    pcSceneBattleReach(BATTLE_FIGHTERS, 100, 10, 90000);
    pcSceneBattleReach(0, 1500, 3000, 100);
    pcSceneBattleReach(5, 1500, 10, 90000);
    battleView(&p, 1500, 9, depth, 2000);
    CHECK(p.dof.focus == flat && p.dof.band == 0.09f);
    pcSceneBattleReach(3, 1965, -50, 5398);
    battleView(&p, 1600, 9, depth, 2000);
    CHECK(p.dof.focus > 2120 && p.dof.focus < 5398 && p.dof.band < 0.5f);
    sceneSetDofBattle(battle);
    sceneSetDofFocus(range);
    sceneSetDof(dof);
    testVblank = 0;
    pcSceneDepth(NULL, 0, NULL, 0, 0, NULL, 0, -1);
    sceneWalkBegin();
    return 0;
}

static const float contrast[RANGE_MEASURES] = {0.1f, 0.9f, 0.3f, 0.7f, 0.35f, 0.5f};

/* A Gear's print stays in the room when the eye moves. Neither loading
 * the same room again nor switching dust off and on brings it back. */
static int gearContact(void) {
    int particles = sceneParticles(), steps = sceneFootstepDust();
    SceneParams p;
    sceneSetParticles(1);
    sceneSetFootstepDust(1);
    pcSceneLoaded();
    testVblank = 100;
    viewParams(&p, 7, 120, 0);
    CHECK(!sceneGearSand());
    pcSceneLoaded();
    CHECK(!sceneGearSand());
    viewParams(&p, 184, 120, 0);
    CHECK(sceneGearSand());
    for (int i = 0; i < 3; i++) {
        int root[3] = {0, 30, 100};
        GearSole soles[2] = {{.gap = 10, .seen = 1}};
        sceneGearFeet(0, 1, root, 30, 100, soles);
        viewParams(&p, 184, 120, 0);
        testVblank++;
        for (int k = 0; k < 4; k++)
            gearSolePoint(soles, k & 1 ? 12 : -8, 0, k & 2 ? 90 : 110, 100);
        sceneGearFeet(0, 1, root, 30, 100, soles);
        viewParams(&p, 184, 120, 0);
        CHECK(p.light.dustCount == 1 && p.light.dust[0][0] == 2 && p.light.dust[0][6] == 18);
        testVblank++;
        viewParams(&p, 184, 120, 6);
        CHECK(p.light.dustCount == 1 && p.light.dust[0][0] == 8 && p.light.dust[0][3] > 0);
        if (!i) pcSceneLoaded();
        else if (i == 1) sceneSetFootstepDust(0);
        else sceneSetParticles(0);
        CHECK(!sceneGearSand());
        sceneSetParticles(1);
        sceneSetFootstepDust(1);
        viewParams(&p, 184, 120, 0);
        CHECK(!p.light.dustCount);
    }
    pcSceneLoaded();
    sceneSetParticles(particles);
    sceneSetFootstepDust(steps);
    testVblank = 0;
    pcSceneDepth(NULL, 0, NULL, 0, 0, NULL, 0, -1);
    sceneWalkBegin();
    return 0;
}

/* Completed readbacks still in their frame contexts, before device startup.
 * Two centre reads straddle the end of the queue. Their order matters. */
static int photoMeasures(void) {
    int lighting = sceneLighting(), keep = sceneContrastKeep();
    int particles = sceneParticles(), dust = sceneFootstepDust();
    sceneSetLighting(2);
    sceneSetContrastKeep(3);
    sceneSetParticles(3);
    sceneSetFootstepDust(1);
    testVblank = 60;
    SceneParams game, photo;
    viewParams(&game, 7, 120, 0);
    CHECK(game.light.rangeMeasure && game.light.rangeGen >= 0 && game.light.rangeSeq == 1);
    int gen = game.light.rangeGen;
    sceneRangeMeasured(contrast, (float[4]){0}, gen, 1);
    for (int i = 0; i < 3; i++) {
        testVblank += 2;
        pcSceneFigure(-60 + 30 * i, 18, 90);
        viewParams(&game, 7, PC_SCENE_FOCUS_CENTRE, 0);
    }
    CHECK(game.measureFocus && game.dof.focus == 120 && game.light.rangeOn);
    CHECK(game.light.dustCount == 1);
    float puff[6];
    memcpy(puff, game.light.dust[0], sizeof puff);
    float target = game.light.rangeTarget;
    vk.cur = FRAMES - 1;
    FrameCtx* first = frame();
    FrameCtx* second = &vk.frames[0];
    uint32_t depths[2][FOCUS_SPAN * FOCUS_SPAN] = {{300 * 16}, {600 * 16}};
    first->focusRead.map = (uint8_t*)depths[0];
    second->focusRead.map = (uint8_t*)depths[1];
    first->focusPending = second->focusPending = first->focusN = second->focusN = 1;
    first->rangePending = 1;
    first->rangeGen = gen;
    first->rangeSeq = 2;
    first->spans.map = (uint8_t*)contrast;
    sceneHold(0);
    CHECK(!first->focusPending && !second->focusPending && !first->rangePending);
    first->focusRead.map = second->focusRead.map = first->spans.map = NULL;
    vk.cur = 0;
    testPhoto = 1;
    for (int i = 0; i < 10; i++) {
        pcSceneLoaded();
        sceneHold(1);
        CHECK(sceneWalkOn);
        pcSceneLoaded();
        if (i & 1) hiresPhoto(2);
        viewParams(&photo, 9, PC_SCENE_FOCUS_CENTRE, 4);
        CHECK(!photo.measureFocus && photo.centreX == 20 && photo.centreY == 16);
        CHECK(photo.dof.focus == 320); /* 120 -> 180 -> 320 */
        CHECK(photo.light.rangeOn && photo.light.rangeTarget == target);
        CHECK(photo.light.rangeMeasure == !(i & 1) && photo.light.rangeGen == -1);
        if (i & 1) hiresPhoto(0);
        CHECK(photo.light.rangeSeq == game.light.rangeSeq && !photo.light.dustCount);
        sceneFocusMeasured(900);
        sceneWalkOn = 0;
    }
    testPhoto = 0;
    pcSceneLoaded();
    sceneHold(1);
    CHECK(sceneWalkOn);
    /* The next room's number is already given, but no room has loaded.
     * A late photo measure would change the line again on frame seven. */
    sceneRangeMeasured(contrast, (float[4]){0}, photo.light.rangeGen, photo.light.rangeSeq);
    viewParams(&game, 9, PC_SCENE_FOCUS_CENTRE, 0);
    CHECK(game.measureFocus && game.dof.focus == 320);
    CHECK(game.light.dustCount == 1 && !memcmp(puff, game.light.dust[0], sizeof puff));
    CHECK(game.light.rangeGen == gen && game.light.rangeSeq == 5 && game.light.rangeTarget < target);
    target = game.light.rangeTarget;
    viewParams(&game, 9, 120, 0);
    viewParams(&game, 9, 120, 0);
    CHECK(game.light.rangeSeq == 7 && game.light.rangeTarget == target);
    pcSceneLoaded();
    viewParams(&game, 9, 120, 0);
    CHECK(game.light.rangeGen != gen && game.light.rangeSeq == 1 && !game.light.rangeOn);
    sceneSetFootstepDust(dust);
    sceneSetParticles(particles);
    sceneSetContrastKeep(keep);
    sceneSetLighting(lighting);
    testVblank = 0;
    pcSceneDepth(NULL, 0, NULL, 0, 0, NULL, 0, -1);
    sceneWalkBegin();
    return 0;
}

/* One photo's own effects: each asks for what the same level as set does, in
 * every picture, and nothing of it is left afterwards. */
static void setEffect(const char* key, int level) {
    if (!strcmp(key, "true_blacks")) sceneSetTrueBlacks(level);
    else if (!strcmp(key, "film_grain_environments")) sceneSetFilmGrainEnvironments(level);
    else if (!strcmp(key, "film_grain_characters")) sceneSetFilmGrainCharacters(level);
    else sceneSetLevel(key, level);
}

static void roomParams(SceneParams* p, int room) {
    memset(p, 0, sizeof *p);
    viewParams(p, room, 120, 0);
    p->light.rangeGen = p->light.rangeSeq = 0;
}

static int triedEffects(void) {
    static const char* const keys[] = {
        "depth_of_field", "tilt_shift", "bokeh", "lighting", "glow", "lamp_halos", "shadows", "lamp_shadows",
        "cloud_shadows", "leaf_shadows", "light_shafts", "sun_glare", "fog", "color_grade", "vignette", "contrast_keep",
        "true_blacks", "matte_environments", "matte_characters", "film_grain_environments", "film_grain_characters",
        "metal_sheen", "water_glints", "reflections", "particles"};
    SceneParams none, set, tried;
    testVblank = 60;
    for (size_t k = 0; k < SDL_arraysize(keys); k++) {
        const char* key = keys[k];
        int own = sceneLevelSetting(key), level = strcmp(key, "true_blacks") ? 3 : 2, room = -1;
        if (!strcmp(key, "bokeh")) sceneSetDof(1); /* it needs a blur */
        if (!strcmp(key, "contrast_keep")) sceneSetLighting(1); /* and this one any other effect */
        do { /* some need a kind of room */
            CHECK(++room < 730);
            pcSceneLoaded();
            setEffect(key, level);
            roomParams(&set, room);
            setEffect(key, own);
            roomParams(&none, room);
        } while (!memcmp(&none, &set, sizeof none));
        unsigned settings = settingsRevision();
        sceneHold(0);
        testPhoto = 1;
        sceneTryLevel(key, level);
        for (int i = 0; i < 3; i++) {
            sceneHold(1);
            roomParams(&tried, room);
            CHECK(!memcmp(&tried, &set, sizeof set));
            CHECK(sceneTriedLevel(key) == level && sceneLevelSetting(key) == own);
        }
        sceneTryLevel(NULL, -1);
        sceneHold(1);
        testPhoto = 0;
        CHECK(sceneTriedLevel(key) == -1 && sceneLevelSetting(key) == own && settingsRevision() == settings);
        roomParams(&tried, room);
        CHECK(!memcmp(&tried, &none, sizeof none));
        sceneSetDof(0);
        sceneSetLighting(0);
    }
    /* No such effect and no such level. A new moment starts from the settings. */
    sceneHold(0);
    static const struct { const char* key; int level; } wrong[] = {
        {"no_such_effect", 1}, {"glow", 4}, {"glow", -2}, {"true_blacks", 3}, {"film_grain_characters", 5}};
    for (size_t i = 0; i < SDL_arraysize(wrong); i++) {
        sceneTryLevel(wrong[i].key, wrong[i].level);
        CHECK(sceneTriedLevel(wrong[i].key) == -1);
    }
    sceneTryLevel("glow", 2);
    CHECK(sceneTriedLevel("glow") == 2);
    sceneHold(0);
    CHECK(sceneTriedLevel("glow") == -1);
    sceneHold(1);
    CHECK(!sceneGlow() && !sceneTrySettling());
    testVblank = 0;
    pcSceneDepth(NULL, 0, NULL, 0, 0, NULL, 0, -1);
    sceneWalkBegin();
    return 0;
}

/* One picture of the room, measured as `m`. */
static void measured(SceneParams* p, const float m[RANGE_MEASURES]) {
    viewParams(p, 7, 120, 0);
    sceneRangeMeasured(m, (float[4]){0}, p->light.rangeGen, p->light.rangeSeq);
}

static int triedContrast(void) {
    static const float bright[RANGE_MEASURES] = {0.1f, 0.9f, 0.5f, 1.0f, 0.35f, 0.8f};
    int keep = sceneContrastKeep();
    SceneParams game, next, photo, after;
    sceneSetContrastKeep(3);
    testVblank = 60;
    for (int i = 0; i < 50; i++) measured(&game, contrast);
    sceneHold(0);
    sceneHold(1);
    viewParams(&next, 7, 120, 0);
    testPhoto = 1;
    sceneHold(1);
    viewParams(&photo, 7, 120, 0);
    CHECK(photo.light.rangeTarget == game.light.rangeTarget && !sceneTrySettling());

    /* It moves until it stands, also when another picture never lets it. */
    int pictures = 0;
    sceneTryLevel("glow", 3);
    do {
        sceneHold(1);
        measured(&photo, bright);
    } while (++pictures < 99 && sceneTrySettling());
    CHECK(pictures > 3 && pictures < 40);
    float target = photo.light.rangeTarget;
    CHECK(fabsf(target - game.light.rangeTarget) > 0.1f);
    for (int i = 0; i < 40; i++) {
        sceneHold(1);
        measured(&photo, bright);
    }
    CHECK(fabsf(photo.light.rangeTarget - target) < 0.05f);
    target = photo.light.rangeTarget;
    for (int i = 0; i < 40; i++) {
        sceneHold(1);
        measured(&photo, bright);
    }
    CHECK(fabsf(photo.light.rangeTarget - target) < 0.001f);
    pictures = 0;
    do {
        sceneHold(1);
        measured(&photo, pictures & 1 ? bright : contrast);
    } while (++pictures < 99 && sceneTrySettling());
    CHECK(pictures == 40);

    /* A larger picture has the line as it is, though it was still moving. */
    hiresPhoto(2);
    sceneHold(1);
    viewParams(&after, 7, 120, 0);
    hiresPhoto(0);
    CHECK(after.light.rangeMiddle == photo.light.rangeMiddle && !after.light.rangeMeasure);

    /* The game goes on with its own line, and a late measure changes nothing. */
    sceneTryLevel(NULL, -1);
    sceneHold(1);
    testPhoto = 0;
    sceneRangeMeasured(bright, (float[4]){0}, photo.light.rangeGen, photo.light.rangeSeq);
    viewParams(&after, 7, 120, 0);
    CHECK(!memcmp(&after.light, &next.light, sizeof after.light));
    viewParams(&after, 8, 120, 0);
    CHECK(after.light.rangeGen != photo.light.rangeGen && !after.light.rangeOn);
    sceneSetContrastKeep(keep);
    testVblank = 0;
    pcSceneDepth(NULL, 0, NULL, 0, 0, NULL, 0, -1);
    sceneWalkBegin();
    return 0;
}

/* A blur that only the photo has is on the fighters at once. */
static int triedBattle(void) {
    int depth[BATTLE_FIGHTERS] = {200, 0, 0, 200}, battle = sceneDofBattle();
    SceneParams p;
    sceneSetDofBattle(1);
    testVblank = 100;
    pcScenePlace(PC_SCENE_BATTLE);
    viewParams(&p, 0x10000, 300, 0);
    sceneHold(0);
    testPhoto = 1;
    sceneTryLevel("depth_of_field", 2);
    for (int i = 0; i < 2; i++) {
        sceneHold(1);
        CHECK(pcSceneBattleFocusWanted());
        battleView(&p, 100, 9, depth, 300);
        CHECK(p.dof.focus == 200 && p.dof.radius > 0);
    }
    sceneTryLevel(NULL, -1);
    sceneHold(1);
    testPhoto = 0;
    CHECK(!pcSceneBattleFocusWanted());
    sceneSetDofBattle(battle);
    testVblank = 0;
    pcSceneDepth(NULL, 0, NULL, 0, 0, NULL, 0, -1);
    sceneWalkBegin();
    return 0;
}

static void square(int x, int y, int offset, int index, int wide, int different) {
    static const int corners[6][2] = {{0, 0}, {2, 0}, {0, 2}, {2, 0}, {2, 2}, {0, 2}};
    HiVertex v[6];
    for (int i = 0; i < 6; i++) {
        v[i] = (HiVertex){
            .x = x + corners[i][0] + (wide ? offset : 0), .y = y + corners[i][1],
            .r = (index * 31) & 255, .g = (index * 91) & 255, .b = (index * 53) & 255,
            .mode = DRAW_SURFACE | DRAW_PRECISE | DRAW_DITHER,
            .clipMax = (wide ? WIDTH - 1 : SIDE - 1) | (SIDE - 1) << 16,
            .rasterShift = wide ? 0 : (uint32_t)offset, .w = 1.0f, .z = index % 3 ? 200.0f : 50.0f
        };
        /* Both puffs start on muted ground. Saturated tiles reject dust. */
        if (x >= 8 && x < 26 && y >= 20 && y < 28) v[i].r = v[i].g = v[i].b = 150;
        if (x == 12 && y < 12) v[i].z = -100; /* sprite next to a depth edge */
        if (different == 1) v[i].mode |= DRAW_SET_MASK;
        if (different == 2) v[i].r = 255.0f - v[i].r;
        if (different == 3) v[i].z = SCENE_Z_SHARP;
    }
    if (wide) gvkHiDrawWide(v, 6);
    else gvkHiDraw(v, 6);
}

enum { PHOTO_SCALE = 2, PHOTO_SIDE = SIDE * PHOTO_SCALE };
typedef uint32_t PhotoPixels[PHOTO_SIDE * PHOTO_SIDE];

static int picture(const SceneParams* p, PhotoPixels pixels) {
    CHECK(gvkSceneBegin((VRect){0, 0, SIDE - 1, SIDE - 1}, NULL, 0, 0));
    for (int i = 0; i < GRID * GRID; i++) square(i % GRID * 2, i / GRID * 2, 0, i, 0, testPhoto ? 2 : 0);
    gvkSceneEnd(p);
    CHECK(gvkHiRead(0, pixels, 0, 0, PHOTO_SIDE, PHOTO_SIDE));
    return 0;
}

/* A running foot has raised dust. The speaker is coming into focus and
 * the contrast line is still moving. Compare both following pictures. */
static int heldPictures(void) {
    int lighting = sceneLighting(), keep = sceneContrastKeep(), dof = sceneDof();
    int particles = sceneParticles(), dust = sceneFootstepDust(), dialogue = sceneDofDialogue();
    hiresSetUpscale(PHOTO_SCALE);
    hiresSetColor(HIRES_COLOR_TRUE);
    CHECK(gvkHiConfigure(PHOTO_SCALE, HIRES_COLOR_TRUE) == PHOTO_SCALE);
    sceneSetLighting(2);
    sceneSetContrastKeep(3);
    sceneSetDof(3);
    sceneSetDofDialogue(1);
    sceneSetParticles(3);
    sceneSetFootstepDust(1);
    SceneParams p, effects;
    PhotoPixels control[2], pixels;
    pcSceneLoaded();
    for (int i = 0; i < 4; i++) {
        testVblank = 100 + i * 2;
        pcSceneFigure(i < 2 ? -60 + 30 * i : 0, 18, 90);
        viewParams(&p, 7, 120, 0);
        sceneRangeMeasured(contrast, (float[4]){0}, p.light.rangeGen, p.light.rangeSeq);
    }
    sceneHold(0);
    for (int run = 0; run < 2; run++) {
        if (run) {
            testPhoto = 1;
            testVblank = 120;
            for (int i = 0; i < 10; i++) {
                pcSceneLoaded();
                sceneHold(1);
                pcSceneLoaded();
                pcSceneScripted(1);
                viewParams(&p, 9, PC_SCENE_FOCUS_CENTRE, i + 1);
                CHECK(!p.measureFocus && p.light.rangeGen == -1 && !p.light.dustCount);
                CHECK(!picture(&p, pixels));
                CHECK(memcmp(pixels, control[0], sizeof pixels));
            }
            testPhoto = 0;
            pcSceneLoaded();
            sceneHold(1);
        }
        for (int i = 0; i < 2; i++) {
            testVblank = 120 + i * 2;
            pcSceneSpeaker(80);
            viewParams(&p, 7, 120, 0);
            CHECK(p.light.rangeOn && p.light.dustCount == 1 && p.dof.focus < 120);
            CHECK(!picture(&p, pixels));
            if (!run) {
                if (!i) effects = p;
                memcpy(control[i], pixels, sizeof pixels);
            } else CHECK(!memcmp(control[i], pixels, sizeof pixels));
            gvkSceneRangeFetch(p.light.rangeGen, p.light.rangeSeq);
        }
    }
    CHECK(memcmp(control[0], control[1], sizeof pixels));
    /* Each effect under test has to contribute pixels. */
    effects.light.rangeMeasure = 0;
    for (int i = 0; i < 5; i++) {
        p = effects;
        if (i == 0) p.light.dustCount = 0;
        if (i == 1) p.light.rangeOn = 0;
        if (i == 2) p.light.particles = 0;
        if (i == 3) p.dof.focus = 120;
        if (i == 4) p.light.top = p.light.shade = p.light.bounce = 0;
        CHECK(!picture(&p, pixels));
        CHECK(memcmp(control[0], pixels, sizeof pixels));
    }
    sceneSetFootstepDust(dust);
    sceneSetParticles(particles);
    sceneSetDofDialogue(dialogue);
    sceneSetDof(dof);
    sceneSetContrastKeep(keep);
    sceneSetLighting(lighting);
    testVblank = 0;
    pcSceneDepth(NULL, 0, NULL, 0, 0, NULL, 0, -1);
    sceneWalkBegin();
    return 0;
}

/* For the light water throws: level ground over the squares, below the horizon (the picture's middle) and WATER_EYE
 * under the eye, a pool on it, and a wall and a sprite that stand in the pool. */
enum { WATER_EYE = 25, WATER_PIECES = 4, WATER_FOOT = 27 };
static float waterDepth(int y) { return (float)(WATER_EYE * 40) / (float)(y - SIDE / 2); }
static void waterPiece(int piece, int offset, int wide) {
    /* Span the wide frame with the ground and pool so the 8x8 water map sees enough unobstructed
     * wet samples (water > 0.3) for wallOverWater to light the wall beside the pool. */
    const struct { int x0, y0, x1, y1; float top, bottom; uint8_t rgb[3]; uint32_t mode; } pieces[WATER_PIECES] = {
        {wide ? -offset : 0, 19, wide ? WIDTH - offset : SIDE, SIDE, waterDepth(19), waterDepth(SIDE), {110, 100, 80}, 0},
        {wide ? 2 - offset : 2, 20, wide ? WIDTH - 2 - offset : SIDE - 2, 31, waterDepth(20) * SCENE_Z_WET, waterDepth(31) * SCENE_Z_WET, {20, 120, 220}, DRAW_SEMI},
        {6, 12, 12, 25, waterDepth(25), waterDepth(25), {130, 130, 130}, 0},
        {17, 16, 20, WATER_FOOT, -waterDepth(WATER_FOOT), -waterDepth(WATER_FOOT), {160, 128, 96}, 0}
    }, *p = &pieces[piece];
    static const int corners[6][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 0}, {1, 1}, {0, 1}};
    HiVertex v[6];
    for (int i = 0; i < 6; i++) {
        v[i] = (HiVertex){
            .x = (corners[i][0] ? p->x1 : p->x0) + (wide ? offset : 0), .y = corners[i][1] ? p->y1 : p->y0,
            .r = p->rgb[0], .g = p->rgb[1], .b = p->rgb[2], .mode = DRAW_SURFACE | DRAW_PRECISE | p->mode,
            .clipMax = (wide ? WIDTH - 1 : SIDE - 1) | (SIDE - 1) << 16,
            .rasterShift = wide ? 0 : (uint32_t)offset, .w = 1.0f, .z = corners[i][1] ? p->bottom : p->top
        };
    }
    if (wide) gvkHiDrawWide(v, 6);
    else gvkHiDraw(v, 6);
}

/* water: < 0 no pool, else the strength of the light it throws. place: PLACE_* (0: dust and embers). */
static int render(int n, int offset, int paired, int particles, int dust, int leaves, float water, float halos,
                  float lampShadows, int place, Picture* result) {
    VRect narrow = {0, 0, SIDE - 1, SIDE - 1}, wide = {0, 0, WIDTH - 1, SIDE - 1};
    uint16_t zero[WIDTH * SIDE] = {0};
    gvkUpload(narrow, zero, WIDTH);
    gvkUploadWide(wide, zero, WIDTH);
    gvkHiLoad(narrow, zero, WIDTH, HI_LOAD_REPLICATE, 0, NULL, 0);
    CHECK(gvkSceneBegin(narrow, &wide, offset, 0));
    CHECK(vk.scene.targets == 2);
    FrameCtx* ctx = frame();
    uint32_t start = ctx->queryUsed;
    for (int i = 0; i < GRID * GRID; ++i) {
        int x = (i % GRID) * 2, y = (i / GRID) * 2;
        if (paired) gvkHiPacketBegin();
        /* In the last three squares, only the mask, colour or depth differs. */
        square(x, y, offset, i, 0, i - (GRID * GRID - 4));
        square(x, y, offset, i, 1, 0);
        if (paired) gvkHiPacketEnd();
    }
    for (int i = 0; water >= 0 && i < WATER_PIECES; i++) {
        if (paired) gvkHiPacketBegin();
        waterPiece(i, offset, 0);
        waterPiece(i, offset, 1);
        if (paired) gvkHiPacketEnd();
    }
    /* Cover the last column of the wide target, outside the inset. */
    square(WIDTH - 2, 0, 0, 7, 1, 0);
    VkPipeline blur = vk.scene.dofPair, particle = vk.scene.particlePair, particlePlace = vk.scene.particlePairPlace;
    VkPipeline filmPair = vk.scene.filmPair;
    VkPipeline light = vk.scene.lightPair, dusty = vk.scene.lightDustPair, wet = vk.scene.lightWaterPair;
    VkPipeline lampPair = vk.scene.lightLampPair, lampDust = vk.scene.lightLampDustPair, wetLamp = vk.scene.lightWaterLampPair;
    if (!paired) {
        vk.scene.dofPair = vk.scene.particlePair = vk.scene.particlePairPlace = vk.scene.filmPair = VK_NULL_HANDLE;
        vk.scene.lightPair = vk.scene.lightDustPair = vk.scene.lightWaterPair = VK_NULL_HANDLE;
        vk.scene.lightLampPair = vk.scene.lightLampDustPair = vk.scene.lightWaterLampPair = VK_NULL_HANDLE;
    }
    SceneParams scene = {
        .dof = {.focus = 100, .gain = 2, .radius = 2, .tilt = 1, .bokeh = 0.5f},
        .light = {.on = 1, .up = {0, -1, 0}, .screenZ = 40, .centerX = SIDE / 2, .centerY = SIDE / 2,
                  .sun = {0.6f, -0.8f, 0}, .shadow = 0.4f, .top = 0.3f, .shade = 0.5f, .figureLight = 1,
                  .focus = 100, .particles = particles, .particleSize = 1, .particleTime = 1, .particleBox = 250,
                  .placeKind = place,
                  /* Overlapping puffs from both words of the visibility mask. */
                  .dustCount = dust ? 33 : 0, .dustSize = 48, .dustCover = 0.9f,
                  .dust = {{-12, 15, 90, 0.3f, 1, 0.2f}, [32] = {15, 20, 95, 0.4f, 1, 0.7f}},
                  .clouds = leaves ? 0.62f : 0, .cloudSize = 55, .cloudFar = 1, .leaves = leaves, .surfaceTime = 1,
                  .figures = lampShadows > 0 ? 1 : 0, .figure = {{(12.0f - SIDE / 2.0f) * 100.0f / 40.0f, (12.0f - SIDE / 2.0f) * 100.0f / 40.0f, 100.0f}},
                  .lampHalo = halos, .lampShadow = lampShadows, .lampPool = lampShadows > 0 ? 0.35f : 0,
                  .lampHeight = lampShadows > 0 ? 30.0f : 0, .lampFlicker = (halos > 0 || lampShadows > 0) ? 0.4f : 0,
                  .flickerTime = 1.0f, .flickerSpeed = 1.8f, .flickerIrregular = 0.6f,
                  .roomRot = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}}
    };
    if (dust == 2) scene.light.dust[32][6] = 11; /* a Gear among the character puffs */
    if (!particles && !dust) {
        /* Cast shadows also run alone, without the surface passes. */
        scene.light.top = scene.light.shade = 0;
        scene.light.figureLight = 0;
    }
    if (water > 0) {
        const float foot = waterDepth(WATER_FOOT);
        scene.light.waterLight = water;
        scene.light.waterCell = 12; scene.light.waterReach = 60; scene.light.waterTall = 30;
        scene.light.waterFigures = 1;
        scene.light.surfaceTime = 1;
        scene.light.figures = 1;
        scene.light.figure[0][0] = 2.5f * foot / 40;
        scene.light.figure[0][1] = WATER_EYE;
        scene.light.figure[0][2] = foot;
    }
    gvkSceneEnd(&scene);
    vk.scene.dofPair = blur;
    vk.scene.particlePair = particle;
    vk.scene.particlePairPlace = particlePlace;
    vk.scene.filmPair = filmPair;
    vk.scene.lightPair = light;
    vk.scene.lightDustPair = dusty;
    vk.scene.lightWaterPair = wet;
    vk.scene.lightLampPair = lampPair;
    vk.scene.lightLampDustPair = lampDust;
    vk.scene.lightWaterLampPair = wetLamp;
    /* A shared triangle is submitted once for two targets. Check the
     * accounting on devices with timestamps, including the ordered path. */
    if (frame() == ctx && ctx->queryUsed > start) {
        uint32_t total = 0;
        for (uint32_t q = start; q < ctx->queryUsed; q += 2) {
            int kind = ctx->queryKind[q / 2];
            if (kind != GT_HIRES && kind != GT_HIWIDE) continue;
            const HiPassStats* stats = &ctx->passStats[q / 2];
            CHECK(stats->tris && stats->pairs <= stats->tris);
            CHECK(!stats->pairs || (paired && stats->interlock && !stats->ordered));
            CHECK(!stats->native || vk.hiColor == HIRES_COLOR_TRUE);
            total += stats->tris + stats->pairs;
        }
        CHECK(total == 4 * (GRID * GRID + (water >= 0 ? WATER_PIECES : 0)) + 2);
    }
    CHECK(gvkHiRead(0, result->narrow, 0, 0, SIDE * n, SIDE * n));
    CHECK(gvkHiRead(1, result->wide, 0, 0, WIDTH * n, SIDE * n));
    return 0;
}

/* The pictures that differed from the independent draws': one run names them all, then fails. */
static int unequal;
static int samePictures(int n, const Picture* want, const Picture* got, const char* scene, const char* what) {
    int all = 0;
    for (int wide = 0; wide < 2; wide++) {
        const uint32_t *a = wide ? want->wide : want->narrow, *b = wide ? got->wide : got->narrow;
        const int w = (wide ? WIDTH : SIDE) * n, count = w * SIDE * n;
        int differ = 0, first = 0, upper = 0, most = 0;
        for (int i = 0; i < count; i++) {
            if (a[i] == b[i]) continue;
            if (!differ++) first = i;
            upper += (a[i] ^ b[i]) >> 24 != 0;
            for (int c = 0; c < 24; c += 8) most = SDL_max(most, abs((int)(a[i] >> c & 255) - (int)(b[i] >> c & 255)));
        }
        if (differ) fprintf(stderr, "%s, %s, %s: %d of %d pixels differ, by up to %d, %d in the upper byte; %d,%d is %08x, not %08x\n",
                            scene, wide ? "wide" : "narrow", what, differ, count, most, upper, first % w, first / w, b[first], a[first]);
        all += differ;
    }
    return !all;
}

/* The general and specialized shaders must agree with independent draws (the light water throws has one). Where one does
 * not: whether the shader with a single copy of the lighting math would, and whether the independent draws repeat. */
static int compareLight(int n, int offset, int particles, int dust, int leaves, float water, float halos,
                        float lampShadows, int place, const Picture* reference, Picture* paired) {
    VkPipeline clear = vk.scene.lightClearPair, lampClear = vk.scene.lightLampClearPair;
    char scene[160];
    snprintf(scene, sizeof(scene), "%dx, colour %d, offset %d, particles %d, dust %d, leaves %d, water %g, halos %g, lamp shadows %g, place %d",
             n, hiresColor(), offset, particles, dust, leaves, water, halos, lampShadows, place);
    for (int full = 0; full <= (water <= 0); ++full) {
        if (full) vk.scene.lightClearPair = vk.scene.lightLampClearPair = VK_NULL_HANDLE;
        CHECK(render(n, offset, 1, particles, dust, leaves, water, halos, lampShadows, place, paired) == 0);
        checks++;
        if (samePictures(n, reference, paired, scene, full ? "without the clear shader" : "paired")) continue;
        static Picture again;
        VkPipeline pair = vk.scene.lightPair, lampPair = vk.scene.lightLampPair;
        /* Without paired lighting there is no such shader: the same draws again. */
        const char* once = vk.noLightPair ? "the same draws again" : "with one copy of the math";
        unequal++;
        vk.scene.lightPair = vk.scene.lightDustPair;
        vk.scene.lightLampPair = vk.scene.lightLampDustPair;
        CHECK(render(n, offset, 1, particles, dust, leaves, water, halos, lampShadows, place, &again) == 0);
        vk.scene.lightPair = pair;
        vk.scene.lightLampPair = lampPair;
        if (samePictures(n, reference, &again, scene, once)) fprintf(stderr, "%s: equal %s\n", scene, once);
        CHECK(render(n, offset, 0, particles, dust, leaves, water, halos, lampShadows, place, &again) == 0);
        if (samePictures(n, reference, &again, scene, "independent again")) fprintf(stderr, "%s: the independent draws repeat\n", scene);
    }
    vk.scene.lightClearPair = clear;
    vk.scene.lightLampClearPair = lampClear;
    return 0;
}

static int compare(int n, int color, int offset) {
    static Picture reference, paired;
    hiresSetColor(color);
    hiresSetUpscale(n);
    CHECK(gvkHiConfigure(n, color) == n);
    CHECK(render(n, offset, 0, 1, 2, 0, -1, 0, 0, 0, &reference) == 0);
    CHECK(compareLight(n, offset, 1, 2, 0, -1, 0, 0, 0, &reference, &paired) == 0);
    CHECK(render(n, offset, 0, 1, 1, 0, -1, 0, 0, 0, &reference) == 0);
    CHECK(memcmp(reference.narrow, paired.narrow, SIDE * SIDE * n * n * sizeof(uint32_t)));
    CHECK(compareLight(n, offset, 1, 1, 0, -1, 0, 0, 0, &reference, &paired) == 0);
    CHECK(paired.narrow[(SIDE - 2) * n * SIDE * n + (SIDE - 6) * n] & 0x1000000u);
    if (color == HIRES_COLOR_TRUE) {
        CHECK(render(n, offset, 0, 0, 1, 0, -1, 0, 0, 0, &reference) == 0);
        CHECK(memcmp(reference.narrow, paired.narrow, SIDE * SIDE * n * n * sizeof(uint32_t)));
        CHECK(render(n, offset, 0, 1, 0, 0, -1, 0, 0, 0, &reference) == 0);
        CHECK(memcmp(reference.narrow, paired.narrow, SIDE * SIDE * n * n * sizeof(uint32_t)));
        CHECK(compareLight(n, offset, 1, 0, 0, -1, 0, 0, 0, &reference, &paired) == 0);
        /* Particles by place: snow, fireflies, sand and spray, paired vs apart. */
        static Picture plainParticles;
        CHECK(render(n, offset, 0, 3, 0, 0, -1, 0, 0, 0, &plainParticles) == 0);
        for (int kind = PLACE_SNOW; kind <= PLACE_SPRAY; kind++) {
            CHECK(render(n, offset, 0, 3, 0, 0, -1, 0, 0, kind, &reference) == 0);
            CHECK(memcmp(plainParticles.narrow, reference.narrow, SIDE * SIDE * n * n * sizeof(uint32_t)));
            CHECK(compareLight(n, offset, 3, 0, 0, -1, 0, 0, kind, &reference, &paired) == 0);
        }
        CHECK(render(n, offset, 0, 0, 0, 0, -1, 0, 0, 0, &reference) == 0);
        CHECK(compareLight(n, offset, 0, 0, 0, -1, 0, 0, 0, &reference, &paired) == 0);
        /* Leaf shadows, alone over the cast ones, then under the dust. */
        CHECK(render(n, offset, 0, 0, 0, 1, -1, 0, 0, 0, &reference) == 0);
        CHECK(memcmp(reference.narrow, paired.narrow, SIDE * SIDE * n * n * sizeof(uint32_t)));
        CHECK(compareLight(n, offset, 0, 0, 1, -1, 0, 0, 0, &reference, &paired) == 0);
        CHECK(render(n, offset, 0, 0, 1, 1, -1, 0, 0, 0, &reference) == 0);
        CHECK(compareLight(n, offset, 0, 1, 1, -1, 0, 0, 0, &reference, &paired) == 0);
        /* Lamp halos and lamp shadows: paired and unpaired agree, with and without dust. */
        CHECK(render(n, offset, 0, 0, 0, 0, -1, 0.11f, 0, 0, &reference) == 0);
        CHECK(compareLight(n, offset, 0, 0, 0, -1, 0.11f, 0, 0, &reference, &paired) == 0);
        CHECK(render(n, offset, 0, 0, 1, 0, -1, 0.11f, 0, 0, &reference) == 0);
        CHECK(compareLight(n, offset, 0, 1, 0, -1, 0.11f, 0, 0, &reference, &paired) == 0);
        CHECK(render(n, offset, 0, 0, 0, 0, -1, 0, 0.6f, 0, &reference) == 0);
        CHECK(compareLight(n, offset, 0, 0, 0, -1, 0, 0.6f, 0, &reference, &paired) == 0);
        CHECK(render(n, offset, 0, 0, 1, 0, -1, 0.11f, 0.6f, 0, &reference) == 0);
        CHECK(compareLight(n, offset, 0, 1, 0, -1, 0.11f, 0.6f, 0, &reference, &paired) == 0);
        /* The light water throws: on the pool, on the wall and on the sprite,
         * and combined with lamp halos, lamp shadows and place particles on the same frame. */
        CHECK(render(n, offset, 0, 1, 1, 0, 1, 0, 0, 0, &reference) == 0);
        CHECK(compareLight(n, offset, 1, 1, 0, 1, 0, 0, 0, &reference, &paired) == 0);
        CHECK(render(n, offset, 0, 3, 1, 0, 1, 0.11f, 0.6f, PLACE_SPRAY, &reference) == 0);
        CHECK(compareLight(n, offset, 3, 1, 0, 1, 0.11f, 0.6f, PLACE_SPRAY, &reference, &paired) == 0);
        CHECK(render(n, offset, 0, 0, 0, 0, 1, 0, 0, 0, &reference) == 0);
        CHECK(compareLight(n, offset, 0, 0, 0, 1, 0, 0, 0, &reference, &paired) == 0);
        CHECK(render(n, offset, 0, 0, 0, 0, 0, 0, 0, 0, &reference) == 0);
        /* Pool, wall, sprite: each must receive genuine water light (>= 8 RGB levels),
         * not just a 1-LSB blur bleed from the nearby pool. */
        static const int lit[][2] = {{13, 22}, {9, 16}, {17, 22}};
        for (int i = 0; i < 3; i++) {
            int differ = 0, maxDelta = 0;
            for (int y = lit[i][1] * n; y < (lit[i][1] + 5) * n; y++)
                for (int x = lit[i][0] * n; x < (lit[i][0] + 3) * n; x++) {
                    uint32_t a = reference.narrow[y * SIDE * n + x], b = paired.narrow[y * SIDE * n + x];
                    if (a != b) {
                        differ++;
                        for (int c = 0; c < 24; c += 8) {
                            int d = abs((int)((a >> c) & 255) - (int)((b >> c) & 255));
                            if (d > maxDelta) maxDelta = d;
                        }
                    }
                }
            CHECK(differ > 0 && maxDelta >= 8);
        }
    }
    return 0;
}

/* Move the layer grid one PS1 pixel under a fixed highlight. It lands
 * first at the start of a tile, then at the end of the preceding tile.
 * Both frames have partial edge tiles. Compare their common interior. */
enum { LENS_N = 4, LENS_SIDE = 64, CROP = 40 * LENS_N };
static void lensSquare(int start, int size, float z, int grey) {
    static const int corners[6][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 0}, {1, 1}, {0, 1}};
    HiVertex v[6];
    for (int i = 0; i < 6; i++) {
        v[i] = (HiVertex){
            .x = start + size * corners[i][0], .y = start + size * corners[i][1],
            .r = grey, .g = grey, .b = grey, .w = 1, .z = z,
            .mode = DRAW_SURFACE | DRAW_PRECISE,
            .clipMax = (LENS_SIDE - 1) | (LENS_SIDE - 1) << 16
        };
    }
    gvkHiDraw(v, 6);
}

static int highlight(int shift, int near, float radius, float bokeh, uint32_t* pixels) {
    VRect rect = {shift, shift, LENS_SIDE - 2 + shift, LENS_SIDE - 2 + shift};
    CHECK(gvkSceneBegin(rect, NULL, 0, 0));
    lensSquare(0, LENS_SIDE, near ? 100 : 200, 0);
    lensSquare(LENS_SIDE / 2, 1, near ? 50 : 200, 255);
    SceneParams p = {.dof = {.focus = 100, .gain = 2, .radius = radius, .bokeh = bokeh}};
    gvkSceneEnd(&p);
    int start = (LENS_SIDE * LENS_N - CROP) / 2;
    CHECK(gvkHiRead(0, pixels, start, start, CROP, CROP));
    return 0;
}

/* The same line of point lights in front of and behind the focus. Each
 * panel moves 1/8 farther in relative depth, from the sharp band through
 * four equal steps of the ramp, then beyond the maximum. A focus of 840
 * gives integer depths on both sides, including the reciprocal far side. */
static int depthRamp(void) {
    enum { N = LENS_N, SIDE_N = LENS_SIDE * N, FOCUS = 840 };
    static uint32_t pixels[SIDE_N * SIDE_N];
    /* In the shader's debug view the difference of red and blue is the
     * signed radius, scaled by 0.55 * 255. The four steps reach 7/64,
     * 3/8, 45/64 and 1 of the full radius. */
    static const int radius[] = {0, 0, 15, 53, 99, 140, 140};
    VRect rect = {0, 0, LENS_SIDE - 1, LENS_SIDE - 1};
    hiresSetColor(HIRES_COLOR_TRUE);
    hiresSetUpscale(N);
    CHECK(gvkHiConfigure(N, HIRES_COLOR_TRUE) == N);
    for (int near = 0; near <= 1; ++near) for (int debug = 0; debug <= 1; ++debug) {
        CHECK(gvkSceneBegin(rect, NULL, 0, 0));
        lensSquare(0, LENS_SIDE, FOCUS, 0);
        for (int i = 0; i < (int)SDL_arraysize(radius); ++i) {
            int z = near ? FOCUS * (8 - i) / 8 : FOCUS * 8 / (8 - i);
            lensSquare(i * 8, 8, z, 0);
            lensSquare(i * 8 + 4, 1, z, 255);
        }
        SceneParams p = {.dof = {.focus = FOCUS, .band = 0.125f, .gain = 2, .radius = 2, .debug = debug}};
        gvkSceneEnd(&p);
        CHECK(gvkHiRead(0, pixels, 0, 0, SIDE_N, SIDE_N));
        int previous = 255;
        for (int i = 0; i < (int)SDL_arraysize(radius); ++i) {
            int at = ((i * 8 + 4) * N + N / 2) * (SIDE_N + 1);
            if (debug) {
                uint32_t dark = pixels[at - 2 * N];
                int signedRadius = (int)(dark & 255) - (int)((dark >> 16) & 255);
                CHECK(abs(signedRadius - (near ? -radius[i] : radius[i])) <= 1);
            } else {
                /* The first softening is visible at a texel's edge
                 * even while the centre is still full white. */
                int value = pixels[at - N / 2] & 255;
                if (i <= 1) CHECK(value == 255 && !(pixels[at + N] & 255));
                else if (i <= 5) CHECK(value < previous);
                else CHECK(value == previous && (pixels[at + N] & 255));
                previous = value;
            }
        }
    }
    return 0;
}

/* Keep the exact pixel check. A phone log is often the only result we
 * can get back, so record the location, values and extent of a mismatch. */
static int sameHighlight(const uint32_t* a, const uint32_t* b) {
    int different = 0, rgb = 0, largest = 0;
    for (int i = 0; i < CROP * CROP; ++i) {
        if (a[i] == b[i]) continue;
        if (!different) fprintf(stderr, "highlight at %d,%d: %08x vs %08x\n", i % CROP, i / CROP, a[i], b[i]);
        ++different;
        if ((a[i] ^ b[i]) & 0xFFFFFFu) ++rgb;
        for (int shift = 0; shift < 24; shift += 8) {
            int delta = abs((int)(a[i] >> shift & 255) - (int)(b[i] >> shift & 255));
            if (delta > largest) largest = delta;
        }
    }
    if (different) fprintf(stderr, "highlight: %d of %d differ, %d RGB, largest channel delta %d\n",
                           different, CROP * CROP, rgb, largest);
    return different == 0;
}

static int blurTiles(void) {
    static uint32_t plain[CROP * CROP], lit[CROP * CROP], shifted[CROP * CROP];
    hiresSetColor(HIRES_COLOR_TRUE);
    hiresSetUpscale(LENS_N);
    CHECK(gvkHiConfigure(LENS_N, HIRES_COLOR_TRUE) == LENS_N);
    CHECK(highlight(0, 0, 2, 0, plain) == 0);
    CHECK(highlight(0, 0, 2, 1, lit) == 0);
    CHECK(memcmp(plain, lit, sizeof(lit))); /* the disc really lit the background */
    CHECK(highlight(1, 0, 2, 1, shifted) == 0);
    CHECK(sameHighlight(lit, shifted));
    /* At two layer pixels per PS1 pixel the disc reaches 13 pixels.
     * A pair of diagonal steps can each round up. Probe beyond the
     * ordinary blur on both diagonals and where they meet below. */
    CHECK(highlight(0, 0, 3.25f, 0, plain) == 0);
    CHECK(highlight(0, 0, 3.25f, 1, lit) == 0);
    CHECK(highlight(1, 0, 3.25f, 1, shifted) == 0);
    CHECK(sameHighlight(lit, shifted));
    int middle = CROP / 2 + LENS_N / 2;
    for (int side = -1; side <= 1; ++side) {
        int at = (middle + (side ? 10 : 20)) * CROP + middle + side * 18;
        CHECK(!(plain[at] & 0xFFFFFFu));
        CHECK(lit[at] & 0xFFFFFFu);
    }
    /* Near over sharp ground, reusing scratch last filled by the discs. */
    CHECK(highlight(0, 1, 2, 0, plain) == 0);
    CHECK(plain[(CROP / 2 - 1) * CROP + CROP / 2 - 1] & 0xFFFFFFu);
    CHECK(highlight(1, 1, 2, 0, shifted) == 0);
    CHECK(sameHighlight(plain, shifted));
    /* An earlier, larger frame can leave the same grid in a padded image.
     * Changing the backing dimensions must not move either blur layer. */
    CHECK(sceneWorkImages(vk.scene.workW + 3, vk.scene.workH + 5, 1));
    CHECK(highlight(0, 1, 2, 0, shifted) == 0);
    CHECK(sameHighlight(plain, shifted));
    CHECK(highlight(0, 0, 3.25f, 1, shifted) == 0);
    CHECK(sameHighlight(lit, shifted));
    return 0;
}

/* Independent reference for the true-colour mean of the PS1 dither
 * pattern. Each offset occurs twice in the 4x4 matrix. */
static uint32_t meanChannel(int v) {
    int sum = 0;
    for (int d = -4; d <= 3; ++d) {
        int c = v + d;
        int level = (c < 0 ? 0 : c > 255 ? 255 : c) >> 3;
        sum += (level << 3) + (level >> 2);
    }
    return (sum + 4) >> 3;
}

static int ditherRamp(void) {
    enum { N = 2, STRIDE = N * SIDE };
    uint32_t pixels[STRIDE * STRIDE];
    hiresSetColor(HIRES_COLOR_TRUE);
    hiresSetUpscale(N);
    CHECK(gvkHiConfigure(N, HIRES_COLOR_TRUE) == N);
    for (int i = 0; i < 256; ++i) {
        HiVertex v[3];
        for (int j = 0; j < 3; ++j) {
            v[j] = (HiVertex){
                .x = 2 * (i % GRID + (j == 1)), .y = 2 * (i / GRID + (j == 2)), .w = 1,
                .r = i, .g = 255 - i, .b = (73 * i) & 255,
                .mode = DRAW_SURFACE | DRAW_PRECISE | DRAW_DITHER,
                .clipMax = (SIDE - 1) | (SIDE - 1) << 16
            };
        }
        gvkHiDraw(v, 3);
        gvkHiDrawWide(v, 3);
        /* Small disjoint runs, one row at a time. */
        if (i % GRID == GRID - 1) gvkBarrier();
    }
    for (int wide = 0; wide < 2; ++wide) {
        CHECK(gvkHiRead(wide, pixels, 0, 0, STRIDE, STRIDE));
        for (int i = 0; i < 256; ++i) {
            uint32_t rgb = meanChannel(i) | meanChannel(255 - i) << 8 | meanChannel((73 * i) & 255) << 16;
            CHECK(pixels[(i / GRID * STRIDE + i % GRID) * 2 * N] == (rgb | 0x02000000u));
        }
    }
    return 0;
}

/* Submit one triangle at a time for the reference. The batched draws
 * include a fill, overlapping fades, a clipped rectangle and a mask.
 * Read outside the rectangle too, to catch a shifted edge or overdraw. */
static int flatLayers(void) {
    enum { N = 4, SIZE = 72, STRIDE = N * SIZE };
    static uint32_t pixels[2][STRIDE * STRIDE];
    const uint32_t fade = DRAW_SEMI | (2u << DRAW_SEMI_SHIFT);
    hiresSetUpscale(N);
    hiresSetColor(HIRES_COLOR_TRUE);
    CHECK(gvkHiConfigure(N, HIRES_COLOR_TRUE) == N);
    for (int wide = 0; wide <= 1; ++wide) {
        for (int batched = 0; batched <= 1; ++batched) {
            for (int i = 0; i < 7; ++i) {
                int x0 = i == 0 ? 0 : i == 3 ? 6 : 2;
                int y0 = i == 0 ? 0 : 3;
                int side = i == 0 ? SIZE : 64;
                HiVertex v[6];
                for (int k = 0; k < 6; ++k) v[k] = (HiVertex){
                    .x = x0 + (k & 1) * side, .y = y0 + (k == 2 || k >= 4) * side,
                    .w = 1, .r = i < 2 ? 235 : 97, .g = i < 2 ? 210 : 26, .b = 17,
                    .mode = i == 0 ? DRAW_FILL : i == 1 ? DRAW_SURFACE | DRAW_SET_MASK :
                            i == 6 ? DRAW_CHECK_MASK | DRAW_SET_MASK : fade,
                    .rasterShift = wide ? 0 : MARGIN,
                    .clipMin = i == 5 ? 31 : i == 6 ? 48 : 0, .clipMax = (SIZE - 1) | (SIZE - 1) << 16
                };
                for (int j = 0; j < 6; j += batched ? 6 : 3) {
                    if (wide) gvkHiDrawWide(v + j, batched ? 6 : 3);
                    else gvkHiDraw(v + j, batched ? 6 : 3);
                    if (!batched || i == 1) gvkBarrier();
                }
            }
            CHECK(gvkHiRead(wide, pixels[batched], 0, 0, STRIDE, STRIDE));
        }
        CHECK(!memcmp(pixels[0], pixels[1], sizeof(pixels[0])));
        /* Five-bit green expands to 214. Three layers each remove 24. */
        CHECK(pixels[1][12 * N * STRIDE + 12 * N] == (0x02000000u | (142u << 8)));
    }
    return 0;
}

/* Copy a band upward with a partial last step. Compare the entire
 * enhanced image, including the borders and the source left at the end. */
static int moveUp(void) {
    enum { N = 3, SIZE = 64, STRIDE = N * SIZE };
    static uint16_t words[SIZE * SIZE];
    static uint32_t before[STRIDE * STRIDE], after[STRIDE * STRIDE];
    VRect r = {0, 0, SIZE - 1, SIZE - 1};
    int saved = vk.moveUp;
    hiresSetUpscale(N);
    CHECK(gvkHiConfigure(N, HIRES_COLOR_TRUE) == N);
    for (int i = 0; i < SIZE * SIZE; ++i) words[i] = (uint16_t)(i * 49157u);
    vk.moveUp = 1;
    for (int wide = 0; wide <= 1; ++wide) {
        if (wide) gvkUploadWide(r, words, SIZE);
        else gvkHiLoad(r, words, SIZE, HI_LOAD_REPLICATE, 0, NULL, 0);
        CHECK(gvkHiRead(wide, before, 0, 0, STRIDE, STRIDE));
        CHECK(before[4 * N * STRIDE + 3 * N] != before[11 * N * STRIDE + 3 * N]);
        if (wide) gvkCopy(1, 3, 11, 1, 3, 4, 53, 47);
        else {
            VPiece src = {.r = {3, 11, 55, 57}}, dst = {.r = {3, 4, 55, 50}};
            gvkHiMove(&src, 1, &dst, 1, 53, 47, 0, 0);
        }
        CHECK(gvkHiRead(wide, after, 0, 0, STRIDE, STRIDE));
        for (int y = 4 * N; y < 51 * N; ++y)
            memcpy(before + y * STRIDE + 3 * N, before + (y + 7 * N) * STRIDE + 3 * N, 53 * N * sizeof(*before));
        CHECK(!memcmp(before, after, sizeof(before)));
    }
    vk.moveUp = saved;
    return 0;
}

/* A painted view scaled up at its scene's end (scene.c coverPainting): four
 * flat colours in the middle of a frame of the wide target, the scale, then a
 * box drawn over them. The target round the frame holds other pictures. */
enum { COVER_X = 8, COVER_Y = 5, COVER_W = 64, COVER_H = 40, COVER_HIDDEN = 4, COVER_TW = 88, COVER_TH = 56, COVER_N = 4 };
enum { PAINT_X0 = 12, PAINT_X1 = 52, PAINT_Y0 = 8, PAINT_Y1 = 28, BOX_X0 = 4, BOX_X1 = 21, BOX_Y0 = 2, BOX_Y1 = 11 };
typedef struct {
    uint32_t hi[COVER_TW * COVER_TH * COVER_N * COVER_N];
    uint16_t native[COVER_TW * COVER_TH];
} CoverPicture;

/* The painting at a point of the frame (its middle is at 32, 18): 15-bit words, black round it. */
static uint16_t painting(float x, float y) {
    if (x < PAINT_X0 || x >= PAINT_X1 || y < PAINT_Y0 || y >= PAINT_Y1) return 0;
    return x < 32 ? (y < 18 ? 0x001F : 0x03E0) : (y < 18 ? 0x7C1F : 0x03FF);
}

static uint32_t expand(uint16_t c) {
    return ((c & 31u) * 255u / 31u) | ((c >> 5 & 31u) * 255u / 31u) << 8 | ((c >> 10 & 31u) * 255u / 31u) << 16;
}

static void coverSquare(int x0, int y0, int x1, int y1, uint32_t rgb) {
    HiVertex v[6];
    for (int i = 0; i < 6; i++) {
        v[i] = (HiVertex){
            .x = COVER_X + ((i & 1) ? x1 : x0), .y = COVER_Y + (i == 2 || i >= 4 ? y1 : y0), .w = 1, .z = 100,
            .r = rgb & 255, .g = rgb >> 8 & 255, .b = rgb >> 16 & 255, .mode = DRAW_SURFACE | DRAW_PRECISE,
            .clipMin = COVER_X | COVER_Y << 16, .clipMax = (COVER_X + COVER_W - 1) | (COVER_Y + COVER_H - 1) << 16
        };
    }
    gvkHiDrawWide(v, 6);
}

static int coverRender(int n, const SceneCover* cover, const SceneParams* effects, int box, CoverPicture* out) {
    static uint16_t words[COVER_TW * COVER_TH];
    VRect narrow = {0, 0, COVER_W - 17, COVER_H - 1};
    VRect wide = {COVER_X, COVER_Y, COVER_X + COVER_W - 1, COVER_Y + COVER_H - 1};
    for (int y = 0; y < COVER_TH; y++) for (int x = 0; x < COVER_TW; x++) {
        int fx = x - COVER_X, fy = y - COVER_Y, in = fx >= 0 && fy >= 0 && fx < COVER_W && fy < COVER_H;
        words[y * COVER_TW + x] = in ? painting(fx, fy) : (uint16_t)((y * COVER_TW + x) * 49157u);
    }
    gvkUploadWide((VRect){0, 0, COVER_TW - 1, COVER_TH - 1}, words, COVER_TW);
    CHECK(gvkSceneBegin(narrow, &wide, 8, 0));
    CHECK(vk.scene.targets == 2);
    /* One part drawn by the scene itself, still pending when it ends. */
    coverSquare(PAINT_X0, PAINT_Y0, 32, 18, expand(painting(PAINT_X0, PAINT_Y0)));
    gvkSceneEnd(effects);
    if (cover) CHECK(gvkSceneCover(cover));
    if (box) coverSquare(BOX_X0, BOX_Y0, BOX_X1, BOX_Y1, 0xFF0000u);
    memset(out, 0, sizeof(*out)); /* a smaller scale fills less of it than the one before */
    CHECK(gvkHiRead(1, out->hi, 0, 0, COVER_TW * n, COVER_TH * n));
    gvkReadWide(out->native, 0, 0, COVER_TW, COVER_TH);
    return 0;
}

/* Whether a pixel lies beside an edge of the painting's colours, where the scale mixes two of them. */
static int coverEdge(float x, float y, float by) {
    const float ex[3] = {PAINT_X0, 32, PAINT_X1}, ey[3] = {PAINT_Y0, 18, PAINT_Y1};
    for (int i = 0; i < 3; i++) if (fabsf(x - ex[i]) <= by || fabsf(y - ey[i]) <= by) return 1;
    return 0;
}

static int coverScene(int n, int color) {
    static CoverPicture plain, one, scaled, boxed, middle;
    const float zoom = 1.25f;
    const SceneParams none = {0};
    hiresSetColor(color);
    hiresSetUpscale(n);
    CHECK(gvkHiConfigure(n, color) == n);
    CHECK(coverRender(n, NULL, NULL, 0, &plain) == 0);
    /* No painted view and a scale of 1 leave every word as it was. */
    CHECK(coverRender(n, &(SceneCover){0, 0, COVER_HIDDEN}, NULL, 0, &one) == 0);
    CHECK(!memcmp(&plain, &one, sizeof(plain)));
    CHECK(coverRender(n, &(SceneCover){1, 0, COVER_HIDDEN}, NULL, 0, &one) == 0);
    CHECK(!memcmp(&plain, &one, sizeof(plain)));
    /* The scale does not ask which effects are on. */
    CHECK(coverRender(n, &(SceneCover){zoom, 0, COVER_HIDDEN}, NULL, 1, &boxed) == 0);
    CHECK(coverRender(n, &(SceneCover){zoom, 0, COVER_HIDDEN}, &none, 1, &scaled) == 0);
    CHECK(!memcmp(&boxed, &scaled, sizeof(boxed)));
    CHECK(coverRender(n, &(SceneCover){zoom, 0, COVER_HIDDEN}, NULL, 0, &scaled) == 0);
    /* The 40 columns in the middle shown, black beside them. */
    CHECK(coverRender(n, &(SceneCover){zoom, 20, COVER_HIDDEN}, NULL, 0, &middle) == 0);
    int sure = 0;
    for (int py = 0; py < COVER_TH * n; py++) for (int px = 0; px < COVER_TW * n; px++) {
        int at = py * COVER_TW * n + px;
        float x = ((float)px + 0.5f) / (float)n - COVER_X, y = ((float)py + 0.5f) / (float)n - COVER_Y;
        if (x < 0 || y < 0 || x > COVER_W || y > COVER_H) {
            CHECK(boxed.hi[at] == plain.hi[at] && scaled.hi[at] == plain.hi[at] && middle.hi[at] == plain.hi[at]);
            continue;
        }
        if (x > BOX_X0 && x < BOX_X1 && y > BOX_Y0 && y < BOX_Y1) CHECK((boxed.hi[at] & 0xFFFFFFu) == 0xFF0000u);
        else CHECK(boxed.hi[at] == scaled.hi[at]);
        CHECK(middle.hi[at] == (x > 12 && x < 52 ? scaled.hi[at] : 0));
        float sx = 32 + (x - 32) / zoom, sy = 18 + (y - 18) / zoom;
        if (coverEdge(sx, sy, 1.01f / (float)n)) continue;
        CHECK((scaled.hi[at] & 0xFFFFFFu) == expand(painting(sx, sy)));
        sure++;
    }
    CHECK(sure > COVER_W * COVER_H * n * n / 2);
    /* The 1x target, which a saved state keeps: the same scale, whole words. */
    for (int y = 0; y < COVER_TH; y++) for (int x = 0; x < COVER_TW; x++) {
        int at = y * COVER_TW + x, fx = x - COVER_X, fy = y - COVER_Y;
        if (fx < 0 || fy < 0 || fx >= COVER_W || fy >= COVER_H) {
            CHECK(scaled.native[at] == plain.native[at] && middle.native[at] == plain.native[at]);
            continue;
        }
        CHECK(middle.native[at] == (fx >= 12 && fx < 52 ? scaled.native[at] : 0));
        float sx = 32 + ((float)fx + 0.5f - 32) / zoom, sy = 18 + ((float)fy + 0.5f - 18) / zoom;
        if (!coverEdge(sx, sy, 0.01f)) CHECK(scaled.native[at] == painting(sx, sy));
    }
    return 0;
}

/* A frame of a painted view for smooth motion: a red square, the scene's end
 * with its scale, then a blue box of the interface. */
static void coverFrame(int x, float zoom) {
    static int owner;
    static POLY_F4 scene, box;
    SceneCover cover = {zoom, 0, 0};
    RECT r = {0, 0, 320, 224};
    pcInterpolationFrameBegin(8, 0, 0, 320, 224);
    ClearImage(&r, 0, 0, 0);
    SetPolyF4(&scene);
    setRGB0(&scene, 248, 0, 0);
    setXYWH(&scene, x, 40, 20, 20);
    pcInterpolationObject(&owner, &scene);
    pcInterpolationModel(&scene);
    pcInterpolationPrim(&scene);
    DrawPrim(&scene);
    pcInterpolationObject(NULL, NULL);
    interpolationSceneEnd(NULL);
    interpolationSceneCover(&cover, (VRect){0, 0, 319, 223});
    SetPolyF4(&box);
    setRGB0(&box, 0, 0, 248);
    setXYWH(&box, 150, 10, 20, 10);
    DrawPrim(&box);
    pcInterpolationFrameEnd();
    interpolationPacketsDone();
}

/* The picture between two such frames has the scale between theirs, about the
 * frame's middle, and the box where it was drawn. */
enum { BETWEEN_AT = 60100, BETWEEN_N = 2 };
static int coverBetween(const char* directory) {
    static const struct { int x, y, red, blue; } points[] = {
        /* The square, at 105 to 125 and 40 to 60, scaled by 1.3: 88.5 to 114.5 and 18.4 to 44.4. */
        {90, 20, 1, 0}, {100, 30, 1, 0}, {113, 43, 1, 0}, {87, 30, 0, 0}, {116, 30, 0, 0}, {100, 17, 0, 0}, {115, 55, 0, 0},
        {151, 11, 0, 1}, {168, 18, 0, 1}, {148, 15, 0, 0}, {171, 15, 0, 0}, {160, 8, 0, 0}, {160, 21, 0, 0}
    };
    GpuDisplay display = {.w = 320, .h = 224, .enabled = 1};
    DRAWENV env;
    char path[1200];
    int before, after;
    double alpha;
    testSetEnv("XG_SPEEDUP", "1");
    speedupRefresh();
    CHECK(presentSetAspectText("1:1"));
    presentSetExpandedVertical(0);
    hiresSetColor(HIRES_COLOR_TRUE);
    hiresSetUpscale(BETWEEN_N);
    CHECK(gvkHiConfigure(BETWEEN_N, HIRES_COLOR_TRUE) == BETWEEN_N);
    interpolationSetEnabled(1);
    SetDefDrawEnv(&env, 0, 0, 320, 224);
    PutDrawEnv(&env);
    coverFrame(100, 1.2f);
    coverFrame(100, 1.2f);
    gvkPresent(&display, BETWEEN_AT);
    coverFrame(110, 1.4f);
    gvkPresent(&display, BETWEEN_AT + 2);
    CHECK(interpolationPicture(&display, BETWEEN_AT + 3, &before, &after, &alpha) && alpha == 0.5);
    gvkPresent(&display, BETWEEN_AT + 3);
    snprintf(path, sizeof(path), "%spresent_%06d.png", directory, BETWEEN_AT + 3);
    SDL_Surface* picture = SDL_LoadPNG(path);
    for (int i = 0; i < 4; i++) {
        snprintf(path, sizeof(path), "%spresent_%06d.png", directory, BETWEEN_AT + i);
        SDL_RemovePath(path);
    }
    CHECK(picture && picture->w >= 320 && picture->h >= 224);
    /* The frame fitted into the picture, in its middle. */
    float fit = fminf((float)picture->w / 320.0f, (float)picture->h / 224.0f);
    float left = 0.5f * ((float)picture->w - 320.0f * fit), top = 0.5f * ((float)picture->h - 224.0f * fit);
    for (size_t i = 0; i < sizeof(points) / sizeof(points[0]); i++) {
        Uint8 r, g, b, a;
        int px = (int)(left + ((float)points[i].x + 0.5f) * fit), py = (int)(top + ((float)points[i].y + 0.5f) * fit);
        CHECK(SDL_ReadSurfacePixel(picture, px, py, &r, &g, &b, &a));
        CHECK((r > 200) == points[i].red && (b > 200) == points[i].blue && g < 8);
    }
    SDL_DestroySurface(picture);
    interpolationSetEnabled(0);
    return 0;
}

/* At 2x the lighting and blur share an extent. Take the smaller layers
 * first and check that neither can borrow the integer depth images. */
static int preparedSceneLayers(void) {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    uint64_t end = SDL_GetTicks() + 10000;
    do {
        hiRecoverImages();
        if (takeSceneLayer(108, 56, &image, &memory, &view)) break;
        SDL_Delay(1);
    } while (SDL_GetTicks() < end);
    CHECK(image && memory && view);
    destroyImage(&image, &memory, &view);
    CHECK(!takeSceneLayer(640, 448, &image, &memory, &view));
    for (int i = 1; i < SCENE_LIGHT_IMAGES - SCENE_LIGHT_GRID; ++i) {
        CHECK(takeSceneLayer(108, 56, &image, &memory, &view));
        destroyImage(&image, &memory, &view);
    }
    CHECK(!takeSceneLayer(108, 56, &image, &memory, &view));
    for (int i = 0; i < SCENE_LIGHT_GRID + 5; ++i) {
        CHECK(takeSceneLayer(432, 224, &image, &memory, &view));
        destroyImage(&image, &memory, &view);
    }
    /* The last unused layer is disposable under memory pressure. */
    testSetEnv("XG_TEST_HI_HEAP_PERCENT", "95");
    for (int i = 0; i < 60; ++i) hiRecoverImages();
    CHECK(!takeSceneLayer(432, 224, &image, &memory, &view));
    return 0;
}

/* A capture retires a canvas referenced by all three frame contexts.
 * The depth and scratch images can be replaced before the strips. */
static int captureImages(int n, int split, int rows) {
    int columns = split ? 512 : 640;
    const int sizes[][2] = {{320, 224}, {432, 224}, {320, 256}};
    const int order[] = {1, 0, 2};
    VkImage images[3];
    VkDeviceMemory memories[3];
    VkImageView views[3];
    const char* env = getenv("XG_TEST_HI_HEAP_PERCENT");
    char* saved = SDL_strdup(env ? env : "-1");
    testSetEnv("XG_TEST_HI_HEAP_PERCENT", split ? "72" : "10");
    char aspect[64];
    snprintf(aspect, sizeof(aspect), "%s", presentAspectText());
    if (vk.earlyCapture) {
        CHECK(presentSetAspectText("16:9"));
        gvkHiConfigure(0, HIRES_COLOR_TRUE);
        gvkRestoreWideWidth(0);
    }
    CHECK(gvkHiConfigure(n, HIRES_COLOR_TRUE) == n);
    VkImage capture = VK_NULL_HANDLE;
    if (vk.earlyCapture) {
        uint64_t end = SDL_GetTicks() + 10000;
        do {
            hiRecoverImages();
            capture = hiPreparedCapture(columns);
            if (!capture) SDL_Delay(1);
        } while (!capture && SDL_GetTicks() < end);
        CHECK(capture != VK_NULL_HANDLE && !vk.hiWide);
        /* Longer than one prediction window in total, with a confirmed
         * display between the two waits. No second allocation is needed. */
        for (int i = 0; i < 180; ++i) hiRecoverImages();
        int w = wideStartupWidth();
        CHECK(w > 320 && gvkWidePictureBegin(w, 240));
        gvkWidePictureEnd(0, 0, 320, 240, (w - 320) / 2);
        gvkWideTouch(split ? 431 : 639);
        CHECK(gvkHiWideWidth() == columns && gvkHiWideHeight() == VRAM_H);
        for (int i = 0; i < 240; ++i) hiRecoverImages();
        CHECK(hiPreparedCapture(columns) == capture);
        if (!vk.recycleWide) {
            /* The guessed field is still private before capture. */
            CHECK(!takeSceneLayer(108, 56, &images[0], &memories[0], &views[0]));
        }
        CHECK(presentSetAspectText(aspect));
    }
    VkDeviceMemory previous = vk.hiWideMemory;
    CHECK(previous != VK_NULL_HANDLE);
    gvkPrepareWideCapture(432, WIDE_SLOT_Y + WIDE_SLOT_H, 320, rows);
    if (capture) CHECK(vk.hiWide == capture && !hiPreparedCapture(columns));
    if (!vk.recycleWide) {
        /* Long enough to expire an unconfirmed startup prediction. */
        for (int i = 0; i < 120; ++i) hiRecoverImages();
        if (rows == 224) {
            CHECK(preparedSceneLayers() == 0);
        } else {
            /* An unfinished worker can still own the old field. In that
             * case the real capture allocates on demand. Either way, the
             * predicted layers must never escape to the wrong scene. */
            CHECK(!takeSceneLayer(108, 56, &images[0], &memories[0], &views[0]));
            CHECK(acquireImage32(&images[0], &memories[0], &views[0], 320 * n, rows * n));
            destroyImage(&images[0], &memories[0], &views[0]);
            CHECK(takeSceneLayer(108, rows / 4, &images[0], &memories[0], &views[0]) ||
                  makeSceneLayer(108, rows / 4, 1, 0, &images[0], &memories[0], &views[0]));
            destroyImage(&images[0], &memories[0], &views[0]);
        }
        gvkHiConfigure(0, HIRES_COLOR_TRUE);
        testSetEnv("XG_TEST_HI_HEAP_PERCENT", saved);
        SDL_free(saved);
        return 0;
    }
    /* Loading can go several vblanks without a new submission. */
    for (int i = 0; i < FRAMES + 2; i++) hiRecoverImages();
    CHECK(!vk.sceneBlock);
    for (int i = 0; i < FRAMES; i++) {
        recording();
        submitFrame(NULL, NULL);
    }
    CHECK(vk.sceneBlock == previous);
    if (split) {
        CHECK(vk.sceneBlockUsers == 4 && vk.hiWideH == WIDE_SLOT_Y + 2 * WIDE_SLOT_H);
        /* The wave follows the whole captures by nearly four seconds. */
        for (int i = 0; i < 230; i++) hiRecoverImages();
        gvkWideTouch(487);
        gvkPrepareWideCapture(WIDE_STRIP_W, vk.hiWideH + WIDE_SLOT_H, 0, WIDE_STRIP_H);
        CHECK(vk.hiWide == capture && vk.hiWideTailMemory == previous);
        CHECK(vk.hiWideTailW == WIDE_STRIP_W && gvkHiWideHeight() == WIDE_VIEW_Y);
    }
    for (int i = 0; i < 3; i++) {
        CHECK(acquireImage32(&images[i], &memories[i], &views[i], sizes[i][0] * n, sizes[i][1] * n));
        CHECK(memories[i] == previous);
    }
    for (int i = 0; i < 3; i++) {
        int k = order[i];
        CHECK(vk.sceneBlock == previous && vk.sceneBlockUsers == 3u + split - i);
        destroyImage(&images[k], &memories[k], &views[k]);
    }
    if (split) {
        CHECK(vk.sceneBlock == previous && vk.sceneBlockUsers == 1);
        gvkHiConfigure(0, HIRES_COLOR_TRUE);
    }
    CHECK(!vk.sceneBlock && !vk.sceneBlockUsers);
    testSetEnv("XG_TEST_HI_HEAP_PERCENT", saved);
    SDL_free(saved);
    return 0;
}

/* World map cloud shadows (xg-rgcf.5.53): draw the ground and a distant sky
 * panel through scene.c (pcSceneView, pcSceneOrigin, pcScenePlace, DrawOTag)
 * from two player places, unrotated and rotated, and find the cloud's edge at
 * the same place on the ground while the sky panel stays unshadowed. */
enum { WM_W = 320, WM_H = 224, WM_N = 2, WM_HORIZON = 60, WM_SCREEN = 256, WM_FLOOR = 320, WM_STRIPS = 8 };
static int worldCloudsDraw(const short rot[3][3], int ox, int oz, uint32_t* out) {
    static OTag ot[16];
    static POLY_F4 ground[WM_STRIPS], sky;
    const int trans[3] = {0, 0, 1500};
    DRAWENV env;
    SetDefDrawEnv(&env, 0, 0, WM_W, WM_H);
    PutDrawEnv(&env);
    RECT clear = {0, 0, WM_W, WM_H};
    ClearImage(&clear, 0, 0, 0);
    ClearOTagR(ot, 16);
    /* Horizon sky panel 4200 view units in front of the player (> CLOUD_AWAY). */
    SetPolyF4(&sky);
    setRGB0(&sky, 80, 140, 220);
    s16* sxy[] = {&sky.x0, &sky.x1, &sky.x2, &sky.x3};
    for (int k = 0; k < 4; k++) {
        sxy[k][0] = (s16)((k & 1) ? WM_W : 0);
        sxy[k][1] = (s16)(k < 2 ? 10 : 44);
        GtePrecise at = {.valid = 1, .x = (double)sxy[k][0], .y = (double)sxy[k][1], .z = 5700.0};
        memcpy(&at.word, sxy[k], sizeof(at.word));
        gtePrecisionRecord(sxy[k], &at);
    }
    AddPrim(&ot[12], &sky);
    /* Level ground at y = WM_FLOOR in horizontal strips with exact view depths. */
    for (int i = 0; i < WM_STRIPS; i++) {
        POLY_F4* p = &ground[i];
        SetPolyF4(p);
        setRGB0(p, 180, 180, 180);
        int y0 = 100 + i * 15, y1 = y0 + 15;
        s16* xy[] = {&p->x0, &p->x1, &p->x2, &p->x3};
        for (int k = 0; k < 4; k++) {
            int row = k < 2 ? y0 : y1;
            xy[k][0] = (s16)((k & 1) ? WM_W : 0);
            xy[k][1] = (s16)row;
            GtePrecise at = {.valid = 1, .x = (double)xy[k][0], .y = (double)row,
                             .z = (double)(WM_FLOOR * WM_SCREEN) / (double)(row - WM_HORIZON)};
            memcpy(&at.word, xy[k], sizeof(at.word));
            gtePrecisionRecord(xy[k], &at);
        }
        AddPrim(&ot[4], p);
    }
    pcSceneView(rot, trans, WM_SCREEN, WM_W / 2, WM_HORIZON, 0x20000);
    pcSceneOrigin(ox << 12, oz << 12);
    pcScenePlace(PC_SCENE_WORLDMAP);
    pcSceneDepth(ot, 16, NULL, 0, 16, &ot[0], 1500, -1);
    DrawOTag(&ot[15]);
    DrawSync(0);
    CHECK(gvkHiRead(0, out, 0, 0, WM_W * WM_N, WM_H * WM_N));
    return 0;
}

static float worldSample(const uint32_t* img, float x, float y) {
    int px = (int)floorf(x * WM_N), py = (int)floorf(y * WM_N);
    if (px < 0) px = 0;
    if (px >= WM_W * WM_N) px = WM_W * WM_N - 1;
    if (py < 0) py = 0;
    if (py >= WM_H * WM_N) py = WM_H * WM_N - 1;
    uint32_t w = img[py * (WM_W * WM_N) + px];
    return ((float)(w & 255u) + (float)(w >> 8 & 255u) + (float)(w >> 16 & 255u)) / 3.0f;
}

static int worldClouds(void) {
    static uint32_t picA[WM_W * WM_H * WM_N * WM_N], picB[WM_W * WM_H * WM_N * WM_N];
    int savedClouds = sceneCloudShadows(), savedPrec = hiresPrecision();
    /* Two yaw views: straight ahead (0 deg) and turned (~35 deg). */
    const short rots[2][3][3] = {
        {{4096, 0, 0}, {0, 4096, 0}, {0, 0, 4096}},
        {{3355, 0, 2349}, {0, 4096, 0}, {-2349, 0, 3355}},
    };
    hiresSetColor(HIRES_COLOR_TRUE);
    hiresSetUpscale(WM_N);
    hiresSetPrecision(1);
    CHECK(gvkHiConfigure(WM_N, HIRES_COLOR_TRUE) == WM_N);
    sceneSetCloudShadows(3);
    CHECK(sceneCloudShadows() == 3);
    for (int v = 0; v < 2; v++) {
        /* Locate a realistic large world-map origin with a strong cloud edge on the ground. */
        int ox = 15000, oz = -10000;
        float spread = 0;
        for (int tries = 0; tries < 20; tries++, ox += 350) {
            CHECK(worldCloudsDraw(rots[v], ox, oz, picA) == 0);
            float lo = 255.0f, hi = 0.0f;
            for (int y = 115; y <= 205; y += 6) for (int x = 20; x <= 300; x += 8) {
                float s = worldSample(picA, (float)x + 0.5f, (float)y + 0.5f);
                if (s < lo) lo = s;
                if (s > hi) hi = s;
            }
            spread = hi - lo;
            if (spread >= 45.0f) break;
        }
        CHECK(spread >= 45.0f);
        /* Move the player along both X and Z on the map and draw again. */
        const int dx = 220, dz = 110;
        CHECK(worldCloudsDraw(rots[v], ox + dx, oz + dz, picB) == 0);
        /* Both frames' sky horizon panels keep their exact 5-bit blue (cloudReach stays centred on the player). */
        for (int f = 0; f < 2; f++) {
            const uint32_t* img = f ? picB : picA;
            for (int y = 18; y <= 36; y += 6) for (int x = 32; x <= 288; x += 16) {
                uint32_t w = img[(y * WM_N + 1) * (WM_W * WM_N) + (x * WM_N + 1)];
                CHECK(abs((int)(w & 255u) - 82) <= 1 && abs((int)(w >> 8 & 255u) - 140) <= 1 &&
                      abs((int)(w >> 16 & 255u) - 222) <= 1);
            }
        }
        /* Compare each ground point (mx, mz) at its projected pixel in A vs B, and against staying put on screen. */
        float c = (float)rots[v][0][0] / 4096.0f, s = (float)rots[v][0][2] / 4096.0f;
        float sumA = 0, sumB = 0;
        int count = 0;
        struct { float ax, ay, bx, by, sA, sB; } samples[512];
        for (int y = 116; y <= 206; y += 6) for (int x = 24; x <= 296; x += 12) {
            float vzA = (float)(WM_FLOOR * WM_SCREEN) / ((float)y + 0.5f - (float)WM_HORIZON);
            float vxA = ((float)x + 0.5f - (float)(WM_W / 2)) * vzA / (float)WM_SCREEN;
            float rxA = c * vxA - s * (vzA - 1500.0f);
            float rzA = s * vxA + c * (vzA - 1500.0f);
            /* The same map point after the player stepped by (dx, dz): room -= (dx, dz). */
            float rxB = rxA - (float)dx, rzB = rzA - (float)dz;
            float vxB = c * rxB + s * rzB;
            float vzB = -s * rxB + c * rzB + 1500.0f;
            if (vzB < 400.0f) continue;
            float bx = (float)(WM_W / 2) + vxB * (float)WM_SCREEN / vzB;
            float by = (float)WM_HORIZON + (float)(WM_FLOOR * WM_SCREEN) / vzB;
            if (bx < 12.0f || bx > WM_W - 12.0f || by < 108.0f || by > 214.0f) continue;
            float sa = worldSample(picA, (float)x + 0.5f, (float)y + 0.5f);
            float sb = worldSample(picB, bx, by);
            samples[count].ax = (float)x + 0.5f; samples[count].ay = (float)y + 0.5f;
            samples[count].bx = bx; samples[count].by = by;
            samples[count].sA = sa; samples[count].sB = sb;
            sumA += sa; sumB += sb;
            if (++count >= 512) break;
        }
        CHECK(count >= 80);
        float scale = sumB / sumA; /* cancels the per-frame give-back factor (KEEP_SLOT x) */
        float maxAnchored = 0, maxUnshifted = 0;
        for (int i = 0; i < count; i++) {
            float anchored = fabsf(samples[i].sB - scale * samples[i].sA);
            float unshifted = fabsf(worldSample(picB, samples[i].ax, samples[i].ay) - scale * samples[i].sA);
            if (anchored > maxAnchored) maxAnchored = anchored;
            if (unshifted > maxUnshifted) maxUnshifted = unshifted;
        }
        CHECK(maxAnchored <= 4.0f);
        CHECK(maxUnshifted >= 15.0f);
    }
    sceneSetCloudShadows(savedClouds);
    hiresSetPrecision(savedPrec);
    return 0;
}

/* Compare paired vs unpaired film (matte + grain + character matte + grain-only)
 * and fused vs separate scene MSAA (with diagonal sub-pixel edges). */
static int filmAndMsaaPair(void) {
    static Picture ref, got;
    CHECK(vk.scene.filmPair != VK_NULL_HANDLE);
    const int scales[] = {4, 3, 2};
    const int colors[] = {HIRES_COLOR_TRUE, HIRES_COLOR_DITHER_1X, HIRES_COLOR_DITHER_HI};
    const int offsets[] = {MARGIN, MARGIN - 1, MARGIN - 2};
    for (int ci = 0; ci < 3; ++ci) {
        int n = scales[ci], color = colors[ci], offset = offsets[ci];
        hiresSetColor(color);
        hiresSetUpscale(n);
        CHECK(gvkHiConfigure(n, color) == n);
        for (int mode = 0; mode < 3; ++mode) {
            for (int paired = 0; paired <= 1; ++paired) {
                VRect narrow = {0, 0, SIDE - 1, SIDE - 1}, wide = {0, 0, WIDTH - 1, SIDE - 1};
                uint16_t zero[WIDTH * SIDE] = {0};
                gvkUpload(narrow, zero, WIDTH);
                gvkUploadWide(wide, zero, WIDTH);
                gvkHiLoad(narrow, zero, WIDTH, HI_LOAD_REPLICATE, 0, NULL, 0);
                CHECK(gvkSceneBegin(narrow, &wide, offset, 0));
                for (int i = 0; i < GRID * GRID; ++i) {
                    int x = (i % GRID) * 2, y = (i / GRID) * 2;
                    if (paired) gvkHiPacketBegin();
                    square(x, y, offset, i, 0, i - (GRID * GRID - 4));
                    square(x, y, offset, i, 1, 0);
                    if (paired) gvkHiPacketEnd();
                }
                VkPipeline saved = vk.scene.filmPair;
                if (!paired) vk.scene.filmPair = VK_NULL_HANDLE;
                SceneParams scene = {
                    .light = {
                        .matte = mode == 0 ? 1.0f : 0.0f,
                        .matteCharacters = mode == 0 ? 1.5f : 0.0f,
                        .grain = mode < 2 ? 0.025f : 0.0f,
                        .grainCharacters = mode == 0 ? 0.015f : 0.0f,
                        .trueBlacks = mode == 2 ? (ci == 0 ? 2 : ci) : ci,
                    }
                };
                gvkSceneEnd(&scene);
                vk.scene.filmPair = saved;
                Picture* dst = paired ? &got : &ref;
                CHECK(gvkHiRead(0, dst->narrow, 0, 0, SIDE * n, SIDE * n));
                CHECK(gvkHiRead(1, dst->wide, 0, 0, WIDTH * n, SIDE * n));
            }
            CHECK(!memcmp(ref.narrow, got.narrow, SIDE * SIDE * n * n * sizeof(uint32_t)));
            CHECK(!memcmp(ref.wide, got.wide, WIDTH * SIDE * n * n * sizeof(uint32_t)));
        }
    }
    /* Fused + MSAA: diagonal triangles with DRAW_SCENE_RASTER and overlap. */
    if (hiresSceneMsaaSupported(4)) {
        hiresSetColor(HIRES_COLOR_TRUE);
        hiresSetUpscale(4);
        CHECK(gvkHiConfigure(4, HIRES_COLOR_TRUE) == 4);
        hiresSetSceneMsaaExact(1);
        for (int s = 0; s < 2; ++s) {
            int samples = s ? 4 : 2;
            if (!hiresSceneMsaaSupported(samples)) continue;
            hiresSetSceneMsaa(samples);
            for (int paired = 0; paired <= 1; ++paired) {
                VRect narrow = {0, 0, SIDE - 1, SIDE - 1}, wide = {0, 0, WIDTH - 1, SIDE - 1};
                uint16_t zero[WIDTH * SIDE] = {0};
                gvkUpload(narrow, zero, WIDTH);
                gvkUploadWide(wide, zero, WIDTH);
                gvkHiLoad(narrow, zero, WIDTH, HI_LOAD_REPLICATE, 0, NULL, 0);
                CHECK(gvkSceneBegin(narrow, &wide, MARGIN, 0));
                for (int i = 0; i < GRID * GRID; ++i) {
                    float x = (float)((i % GRID) * 2), y = (float)((i / GRID) * 2);
                    HiVertex vn[6], vw[6];
                    static const float tri[6][2] = {{0.15f, 0.1f}, {2.05f, 0.3f}, {0.25f, 2.0f},
                                                    {2.05f, 0.3f}, {1.9f, 2.1f}, {0.25f, 2.0f}};
                    for (int k = 0; k < 6; ++k) {
                        uint32_t mode = DRAW_SURFACE | DRAW_PRECISE | DRAW_SCENE_RASTER |
                                        ((i % 7 == 0) ? DRAW_SEMI : 0u);
                        vn[k] = (HiVertex){
                            .x = x + tri[k][0], .y = y + tri[k][1],
                            .r = (float)((i * 37 + k * 13) & 255),
                            .g = (float)((i * 71 + k * 29) & 255),
                            .b = (float)((i * 53 + k * 19) & 255),
                            .mode = mode, .clipMax = (SIDE - 1) | ((SIDE - 1) << 16),
                            .rasterShift = (uint32_t)MARGIN, .w = 1.0f,
                            .z = (i % 5 == 0) ? -90.0f : 120.0f + (float)(i & 15)
                        };
                        vw[k] = vn[k];
                        vw[k].x += (float)MARGIN;
                        vw[k].clipMax = (WIDTH - 1) | ((SIDE - 1) << 16);
                        vw[k].rasterShift = 0;
                    }
                    if (paired) gvkHiPacketBegin();
                    gvkHiDraw(vn, 6);
                    gvkHiDrawWide(vw, 6);
                    if (paired) gvkHiPacketEnd();
                }
                SceneParams scene = {
                    .dof = {.focus = 120, .gain = 2, .radius = 2},
                    .light = {.on = 1, .up = {0, -1, 0}, .screenZ = 40, .centerX = SIDE / 2, .centerY = SIDE / 2,
                              .sun = {0.6f, -0.8f, 0}, .shadow = 0.4f, .top = 0.3f, .shade = 0.5f,
                              .matte = 1.0f, .matteCharacters = 1.5f, .grain = 0.02f, .grainCharacters = 0.01f,
                              .focus = 120, .roomRot = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}}
                };
                VkPipeline savedFilm = vk.scene.filmPair, savedDof = vk.scene.dofPair, savedLight = vk.scene.lightPair;
                VkPipeline savedClear = vk.scene.lightClearPair;
                if (!paired) vk.scene.filmPair = vk.scene.dofPair = vk.scene.lightPair = vk.scene.lightClearPair = VK_NULL_HANDLE;
                gvkSceneEnd(&scene);
                vk.scene.filmPair = savedFilm; vk.scene.dofPair = savedDof;
                vk.scene.lightPair = savedLight; vk.scene.lightClearPair = savedClear;
                Picture* dst = paired ? &got : &ref;
                CHECK(gvkHiRead(0, dst->narrow, 0, 0, SIDE * 4, SIDE * 4));
                CHECK(gvkHiRead(1, dst->wide, 0, 0, WIDTH * 4, SIDE * 4));
            }
            CHECK(!memcmp(ref.narrow, got.narrow, SIDE * SIDE * 16 * sizeof(uint32_t)));
            CHECK(!memcmp(ref.wide, got.wide, WIDTH * SIDE * 16 * sizeof(uint32_t)));
        }
        hiresSetSceneMsaa(0);
        hiresSetSceneMsaaExact(0);
    }
    return 0;
}

int main(void) {
    testSetEnv("XG_SETTINGS", "none");
    testSetEnv("XG_GPU_TIMING", "1");
    testSetEnv("XG_HIRES_STATS", "1");
#ifdef __ANDROID__
    /* The activity gives this process its own working directory. SDL's
     * base path is "./" here, and resolving a relative dump directory
     * needs an Android activity in this process. */
    char* directory = SDL_GetCurrentDirectory();
#else
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    const char* directory = SDL_GetBasePath();
#endif
    CHECK(directory);
    testSetEnv("XG_DUMP_PRESENT", directory);
    testSetEnv("XG_DUMP_RANGE", "60100-60103");
    testSetEnv("XG_SCALE", "fit");
    testSetEnv("XG_PRESENT_FILTER", "nearest");
    CHECK(photoMeasures() == 0);
    CHECK(fieldShadowContact() == 0);
    CHECK(battleFocus() == 0);
    CHECK(battleReach() == 0);
    CHECK(triedEffects() == 0);
    CHECK(triedContrast() == 0);
    CHECK(triedBattle() == 0);
    puts("Scene photo focus and contrast readbacks passed");
    CHECK(gpuInit(NULL));
    gvkWideTouch(639);
    CHECK(sceneMakeNow(1));
    if (dofScale(2) == 1) {
        int recycle = vk.recycleWide, early = vk.earlyCapture, prepare = vk.prepareScene;
        int light = sceneLighting(), dof = sceneDof();
        vk.recycleWide = 0;
        vk.earlyCapture = vk.prepareScene = 1;
        sceneSetLighting(2);
        sceneSetDof(2);
        CHECK(sceneLighting() == 2 && sceneDof() == 2);
        CHECK(captureImages(2, 0, 224) == 0);
        /* A 216-row world map replaces the predicted field. */
        CHECK(captureImages(2, 0, 216) == 0);
        sceneSetDof(dof);
        sceneSetLighting(light);
        vk.prepareScene = prepare;
        vk.earlyCapture = early;
        vk.recycleWide = recycle;
    }
    if (envTestFlag("XG_TEST_SCENE_12X") && vk.recycleWide) {
        CHECK(captureImages(10, 0, 224) == 0);
        if (vk.earlyCapture && vk.splitCapture) CHECK(captureImages(10, 1, 224) == 0);
    }
    if (vk.noLightPair) {
        /* No shader that lights both views at once is there, so every picture below is lit one view at a time. */
        CHECK(!vk.scene.lightPair && !vk.scene.lightClearPair && !vk.scene.lightDustPair && !vk.scene.lightWaterPair);
        CHECK(!vk.scene.lightLampPair && !vk.scene.lightLampClearPair && !vk.scene.lightLampDustPair && !vk.scene.lightWaterLampPair);
        CHECK(vk.scene.lightLampComposite && vk.scene.lightWaterLamp);
        /* The blur, the particles and the film still draw both. */
        CHECK(vk.scene.dofPair && vk.scene.particlePair && vk.scene.particlePairPlace && vk.scene.filmPair);
    } else {
        CHECK(vk.scene.lightPair != VK_NULL_HANDLE);
        CHECK(vk.scene.lightClearPair != VK_NULL_HANDLE);
        CHECK(vk.scene.lightDustPair != VK_NULL_HANDLE);
        CHECK(vk.scene.lightWaterPair != VK_NULL_HANDLE);
        /* Missing lamp pipelines can silently turn a paired draw into two independent draws. */
        CHECK((vk.scene.lightLampPair == VK_NULL_HANDLE) == vk.lampPairOnce);
        CHECK(vk.scene.lightLampComposite && vk.scene.lightLampDustPair && vk.scene.lightLampClearPair);
        CHECK(vk.scene.lightWaterLamp && vk.scene.lightWaterLampPair);
    }
    for (int k = 0; k < LAMP_PASS_COUNT; ++k) CHECK(vk.scene.lamp[k] != VK_NULL_HANDLE);
    /* Before the first blur makes its images, then with them. */
    CHECK(coverScene(2, HIRES_COLOR_TRUE) == 0);
    CHECK(compare(4, HIRES_COLOR_TRUE, MARGIN) == 0);
    CHECK(coverScene(4, HIRES_COLOR_TRUE) == 0);
    CHECK(coverScene(2, HIRES_COLOR_DITHER_1X) == 0);
    CHECK(coverScene(4, HIRES_COLOR_DITHER_HI) == 0);
    /* Six source pixels are three whole dust groups at 4x, but shift
     * the 1x dither pattern by half its period. */
    CHECK(compare(4, HIRES_COLOR_DITHER_1X, MARGIN - 2) == 0);
    CHECK(compare(2, HIRES_COLOR_DITHER_HI, MARGIN) == 0);
    CHECK(compare(2, HIRES_COLOR_DITHER_HI, MARGIN - 1) == 0); /* separate dust groups */
    CHECK(compare(3, HIRES_COLOR_TRUE, MARGIN) == 0);
    CHECK(compare(3, HIRES_COLOR_DITHER_1X, MARGIN) == 0);
    CHECK(compare(3, HIRES_COLOR_DITHER_HI, MARGIN - 1) == 0); /* phases differ */
    CHECK(!unequal);
    CHECK(blurTiles() == 0);
    CHECK(depthRamp() == 0);
    CHECK(ditherRamp() == 0);
    CHECK(flatLayers() == 0);
    CHECK(moveUp() == 0);
    CHECK(heldPictures() == 0);
    CHECK(gearContact() == 0);
    CHECK(worldClouds() == 0);
    CHECK(filmAndMsaaPair() == 0);
    /* The 12x VRAM images need a device with enough memory and extent. */
    if (envTestFlag("XG_TEST_SCENE_12X")) CHECK(compare(12, HIRES_COLOR_TRUE, MARGIN) == 0 && !unequal);
    CHECK(coverBetween(directory) == 0);
#ifdef __ANDROID__
    SDL_free(directory);
#endif
    gpuShutdown();
    SDL_Quit();
    printf("scenepairgputest: %d checks passed\n", checks);
    return 0;
}
