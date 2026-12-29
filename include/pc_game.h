#ifndef PC_GAME_H
#define PC_GAME_H
#ifdef PLATFORM_PC
/*
 * The PC hooks the game C calls (src/, engine/src) that port/src/game defines
 * (the port's own C, compiled like the game's and linked into the modules),
 * and the few platform ones that take the game's types. One declaration
 * each for both engines (engine/include forwards here, xg-89ft.43): the
 * definer includes it too, so a declaration that disagrees with its
 * definition stops the build. The module structs are named by their tags,
 * so no module header is needed here.
 */
#include <common.h> /* <>: the including engine's own (engine/include forwards here) */
#include <psyq.h>

struct SpriteActorCore;
struct sLoadedMechas;
struct sFieldEntitySub0;
struct sFieldScriptEntity;
struct BattlingScene;
struct BattlingThread;

/* ---- battle (port/src/game/battle) ---- */
/* The battle viewer's battles (preview.c; port/src/extras/battle_preview.c):
 * one loading, its ability values, an actor it hides, its frame. */
s32 battlePreviewLoading(void);
s32 battlePreviewAbility(s32 value);
s32 battlePreviewAbilityLimit(s32 value);
s32 battlePreviewHide(struct SpriteActorCore* core);
void battlePreviewBeginFrame(void);
void battlePreviewEndFrame(void);
/* The effects viewer (fxview.c): its sprite command, an actor created. */
s32 battleFxViewCommand(struct SpriteActorCore* actor, s32 op, u8* args);
void battleFxViewInitActor(struct SpriteActorCore* actor);
/* The battle's screens: the attack prompts' places (attackprompts.c), the
 * targeted enemy's HP and statuses (enemyinfo.c), the debug selector's font
 * (debug.c), Speedup's battle frame (speed.c), the Retry prompt shown
 * (retryprompt.c). */
void pcBattleArrangeAttackPrompts(void);
void pcBattleEnemyInfo(void);
/* What that Select shows is on screen (only read while the window or who acts next is on). */
s32 pcBattleSelectShown(void);
void pcBattleSelectorFont(void);
void pcBattleSpeedFrame(void);
s32 pcBattleRetryShown(void);
/* Uninterrupted combos (combo.c): a deathblow script's jump into the ready
 * stance, its call and its sound skipped. */
s32 pcComboSkipJump(struct SpriteActorCore* actor);
s32 pcComboSkipCall(struct SpriteActorCore* actor, const u8* op, const u8* target);
s32 pcComboSkipSound(struct SpriteActorCore* actor, const u8* op);
/* A Gear's program by its number (gearprogram.c): the one in owner's model, or
 * what stands in for one it lacks (NULL: the Gear stays as it is). */
u16* pcGearProgram(const struct sLoadedMechas* gear, const struct sLoadedMechas* owner, s32 id);
/* The models viewer (modelsview.c): a battle Gear's rig was made. */
void modelsBattleRigCreated(s32 slot);
/* The sweeps (sweep.c, widetest.c; XG_SWEEP): a battle frame's log line, its
 * picture line, the wide picture's test. */
void portBattleSweepFrame(void);
void portBattleSweepPicture(const s32* extra, s32 count);
void portBattleWideTest(void);
/* The mouse on a battle sprite (port/src/system/mouse_battle.c). */
void pcMouseBattleSprite(const void* actor, SVECTOR* v);
/* The sky's bands with expanded vertical framing (wide_sky.c; b_8009EBA8.c):
 * a flat or gradient band from top to bottom across the wide picture, the
 * game's own (native) left out of it when linked this frame. */
void pcBattleSkyFlat(POLY_F4* native, OTag* ot, s32 top, s32 bottom, s32 linked);
void pcBattleSkyGradient(POLY_G4* native, OTag* ot, s32 top, s32 bottom, s32 linked);
/* The HUD in the wide picture (wide_hud.c; b_800728B8.c): a party box's dx,
 * the party's boxes at the edges, the rest of the HUD. */
s32 pcBattleWidePartyBoxDx(s32 i);
void pcBattleWideAnchorPartyBoxes(void);
void pcBattleWideHud(void);
/* The battle start's shards in the wide picture (wide_shatter.c; b_800B6F0C.c).
 * effect: an sBattleStartEffect, shard: an sBattleStartEffectSub. The capture
 * the next effect shows (opcode 0x18's, the battle start's), an effect's
 * shards made, moved a frame, drawn and freed, a game shard at rest on whole
 * pixels; an effect's shards, and the x and height of their columns and rows
 * (the Enhanced engine's 60 Hz shatter). */
struct WideShatter;
void pcWideShatterCapture(s32 margin);
void pcWideShatterInit(void* effect);
void pcWideShatterUpdate(void* effect);
void pcWideShatterRender(void* effect);
void pcWideShatterFree(void* owner);
void pcWideShatterRest(void* shard, POLY_FT3* poly);
struct WideShatter* pcWideShatterOf(void* owner);
s32 pcWideShatterX(struct WideShatter* w, s32 c);
s32 pcWideShatterRowX(struct WideShatter* w, s32 c);
s32 pcWideShatterRowHeight(struct WideShatter* w, s32 row);

/* ---- battle effects (port/src/game/battle_fx_*) ---- */
/* The screen ripple's wide pieces (battle_fx_screen_ripple/wide_ripple.c;
 * fx_801FC000.c): after the capture's LoadImage; drawn inside
 * fxScreenRipple_draw (effect: an Fx08Effect). */
void pcWideRippleInit(void);
void pcWideRippleDraw(void* effect);
/* The tiled sprite's copies past the 4:3 edges (battle_fx_tiled_sprite/
 * wide_tiled.c; fx_801FC000.c): subSprites (SubSprite) and their count, the
 * copy's width, its bounds (Fx06Bounds), the effect (Fx06Effect). */
void pcWideFxTiledSprite(void* subSprites, s32 count, s32 w, void* bounds, void* effect, s32 otIndex,
                         struct SpriteActorCore* actor);

/* ---- battle loader (port/src/game/battle_loader) ---- */
/* The tile and wave transitions' wide pieces (wide_loader.c; bld_801E7F4C.c,
 * bld_801E91E8.c): after the capture's LoadImage; the tiles made, moved a
 * frame and drawn (effect: an sBattleTileEffect); the wave's made and drawn
 * (effect: an sBattleWaveEffect). */
void pcWideLoaderCapture(void);
void pcWideLoaderTileInit(void);
void pcWideLoaderTileUpdate(void);
void pcWideLoaderTileRender(void* effect);
void pcWideLoaderWaveInit(void);
void pcWideLoaderWaveRender(void* effect);

/* ---- Gears at 60 Hz (port/src/game/battle/gearpose.c): battle, field_mecha
 * and the Enhanced field ---- */
void pcGearPoseFrame(void);
void pcGearPoseBefore(const struct sLoadedMechas* m, s32 iterations);
void pcGearPoseAfter(const struct sLoadedMechas* m);
void pcGearPoseReplayBefore(const struct sLoadedMechas* m);
void pcGearPoseAttach(const struct sLoadedMechas* m, const struct sLoadedMechas* parent);
s32 pcGearPoseFor(const struct sLoadedMechas* m);
MATRIX* pcGearPoseRoot(s32 s, MATRIX* game);
MATRIX* pcGearPoseFinal(s32 s, s32 bone, MATRIX* game);
unsigned pcGearPoseDraw(const struct sLoadedMechas* m, const MATRIX* view, s32 pose, int field,
                        struct sLoadedMechas* const* mechas, unsigned count);
void pcGearPoseField(int on);
int pcGearPoseFieldActive(void);
void pcGearPoseFieldAfter(const struct sLoadedMechas* m, s32 shiftX, s32 shiftZ, s32 k, s32 parts);

/* ---- Battling (port/src/game/battling) ---- */
/* The Enhanced engine's 60 Hz Battling (between.c): the picture between two
 * frames of the match. */
int pcBattling60InBetween(void);
void pcBattling60RenderHook(struct BattlingScene* scene, int demo);
void pcBattling60Wait(void);
void pcBattling60WaitDone(void);
void pcBattlingSceneDepth(struct BattlingScene* scene);
/* A save state's Battling task started again (thread.c). */
void pcBattlingThreadRestart(struct BattlingThread* t);
/* The ground's cells in the wide picture (ground.c). */
void pcWideBattlingGroundCells(OTag* ot, s32 camX, s32 camZ, const u8* wideStart, const u8* wideEnd);
/* The sweep's Battling frame (sweep.c). */
void portBattlingSweepFrame(void);

/* ---- field (port/src/game/field) ---- */
/* A scripted entrance from outside the room (scriptfix.c), drawing only. */
s32 pcFieldDoorwayHidden(s32 actor, const struct sFieldScriptEntity* entity);
/* The wide picture (wide.c): models, mirrored models, NPCs' margin, the
 * scene, its exit, a movie's block, the clear kept, the cover past the room,
 * the menu, the dialogue windows and their ordering table's shift. */
void pcFieldWideObject(struct sFieldEntitySub0* sub, MATRIX* proj, OTag* ot);
void pcFieldWideMirror(struct sFieldEntitySub0* sub, MATRIX* proj, OTag* ot, OTag* under, s32 mesh);
s32 pcFieldNpcMargin(void);
void pcFieldWideScene(void);
void pcFieldWideExit(void);
void pcFieldMovieBlock(s32 on);
s32 pcFieldWideKeepsClear(void);
void pcFieldWideCover(OTag* ot, const DRAWENV* draw, const DRAWENV* clear, const DISPENV* disp);
void pcFieldWideMenu(s32 open);
void pcFieldDialogWide(s32 window, s32 ps1X, s32 wantX, s32 width);
s32 pcFieldDialogDx(s32 window);
uptr pcFieldOtHead(OTag* ot);
void pcFieldOtShift(OTag* ot, uptr head, s32 dx);
/* A save state's field (resume.c): the safe point and the resume, the menu's
 * buffers kept and taken back. */
void pcFieldSafePoint(s32 firstFrame, s32 comboHeld);
/* The loop's waits that never reach its top while they last (the pause; US only, the controller's):
 * their safe point each pass, and pcFieldResume's cases for them after 1 (the loop's top) and 2 (a menu). */
enum { PC_FIELD_WAIT_PAUSE = 3, PC_FIELD_WAIT_PAD = 4 };
void pcFieldWaitSafePoint(s32 kind, s32 playTime, s32 firstFrame, s32 comboHeld);
s32 pcFieldResume(s32* firstFrame, s32* comboHeld, s32* playTime);
void pcFieldMenuKeep(void* menuBuffer, uptr heapTop, void* walkMeshCopy, void* mechaState, u32 sfxLoops,
                     s32 wideKind);
s32 pcFieldMenuTake(void** menuBuffer, uptr* heapTop, void** walkMeshCopy, void** mechaState, u32* sfxLoops,
                    s32* wideKind);
/* A random battle's jump (battlejump.c). */
s32 pcFieldBattleJumpAllowed(void);
s32 pcFieldBattleWaitsForLanding(void);
/* The sweep's field frame and picture (sweep.c). */
void portFieldSweepFrame(void);
int portFieldPictureEnabled(void);
void portFieldSweepPicture(const s32* v, s32 n);
/* The screen distortion's wide pieces (wide_distort.c; f_800A47D4.c): whether
 * this frame has them, then its rows 14-16 (after the DR_MOVE), rows 0-10
 * (before it) and the stash (drawn first). */
s32 pcFieldWideDistortBegin(void);
void pcFieldWideDistortBottom(void);
void pcFieldWideDistortTop(void);
void pcFieldWideDistortStash(void);
/* The transition strips' and fade grid's wide pieces (wide_transition.c;
 * f_800A55B8.c): whether the capture has margins, the effect gone, a frame's
 * start (f_80072140.c), the strips' and the grid's pieces (the game's
 * primitives and their owner for interpolation), the strips' capture kept
 * across their LoadImages. */
s32 pcFieldWideCaptureReady(void);
void pcFieldWideEffectDone(void);
void pcFieldWideFrameStart(void);
void pcFieldWideTransitionStrips(s32 transform, POLY_FT4 (*strips)[2], const void* owner);
void pcFieldWideFadeGrid(POLY_GT4 (*grid)[14 * 20], const void* owner);
void pcFieldWideStripsSave(void);
void pcFieldWideStripsRestore(void);

/* ---- world map (port/src/game/worldmap) ---- */
/* The wide picture (wide.c): the sky's and clouds' bands, the billboards,
 * the clouds, the ground. */
void pcWideWorldmapSkyBand(s32 band, SVECTOR* v, POLY_G4* p);
void pcWideWorldmapCloudBand(SVECTOR* v, POLY_FT4* left, POLY_FT4* right, OTag* ot);
void pcWideWorldmapBillboards(void);
void pcWideWorldmapClouds(int precise);
void pcWorldmapCloudPrecision(const MATRIX* local, const MATRIX* projected, int cloud);
void pcWideWorldmapGround(OTag* ot, VECTOR* pos);
/* The ground's chunks (ground.c): one loaded; the first-person view's cells. */
void pcWorldmapGroundChunk(s32 id, u32* base);
void pcFirstPersonGroundCells(u32* cell, void* ot, void* prims);
/* worldmapFadeIn's wide pieces (wide_fade.c; w_80070CFC.c): ft4, the strips;
 * pieces, this buffer's nine. */
void pcWorldmapFadeWide(OTag* ot, POLY_FT4* ft4, POLY_FT4* pieces);
/* Model 4 hidden where the PS1's store lands (hide_model.c; w_800834D0.c
 * worldmapInitAllModels). */
void pcWorldmapHideModel4(void);
/* XG_WORLDMAP's start (start.c), the sweep's frame and render (sweep.c). */
void portWorldmapStart(void);
void portWorldmapSweepFrame(s32 frame, s32 tick);
void portWorldmapSweepRender(s32 frame, s32 tick);

/* ---- main and movie (port/src/game/main, movie) ---- */
/* The map viewers' kernel start in an extras world (main/mapsview.c). */
void mapsStartKernel(void);
/* What the menus' text images upload (main/text_image.c; port/src/gpu/libgpu.c
 * LoadImage; the GPU's test programs, which have no game, define it empty). */
void pcTextImageUploaded(const void* data, s32 bytes);
/* A model's primitives in the wide picture (main/render.c). */
void pcWideModel(void* b, u8* prims, OTag* ot, s32 renderMode);
/* Backgrounds in the wide picture (main/wide_background.c;
 * background_render.c; panorama: a BackgroundPoly): the panorama's strips
 * from screen x sx0 to sxEnd starting at texel x, the sky above the PS1's
 * top row, a captured backdrop's margins, the title's zoom to the expanded
 * rows. */
void pcWideBackgroundStrips(void* panorama, s32 x, s32 sx0, s32 sxEnd, s32 horizonY, s32 h, s32 zoom, OTag* ot,
                            s32 buf);
void pcWideBackgroundAbove(void* panorama, s32 x, s32 horizonY, s32 zoom, OTag* ot, s32 buf);
void pcWideBackdropMargins(void* panorama, POLY_FT4* source, OTag* ot);
void pcWideTitleZoom(void* panorama, POLY_FT4* source, s32 zoom, OTag* ot);
/* The dialogue's button symbols (main/dialog_buttons.c; dialog.c): a window
 * (a DialogWindow18) starts printing text; a symbol at `at` it prints as the
 * player's button. The font's two-byte lead and the text banks (dialog.c's
 * statics) for it. */
void pcDialogButtonsBegin(const void* window, const u8* text);
void pcDialogButtonChar(void* window, const u8* at, u16* c, s32* id);
s32 pcDialogTwoByteLead(void);
u8** pcDialogTextBanks(void);
/* XG_MOVIE's start, the sweep's movie frame (movie/sweep.c). */
void pcMovieStartOption(void);
void portMovieSweepFrame(s32 frame);

#endif /* PLATFORM_PC */
#endif /* PC_GAME_H */
