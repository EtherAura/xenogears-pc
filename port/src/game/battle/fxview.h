#ifndef PORT_GAME_BATTLE_FXVIEW_H
#define PORT_GAME_BATTLE_FXVIEW_H

/*
 * The effects viewer's way into the battle's sprite and effect code
 * (fxview.c, PC only): compiled into the battle module, for
 * port/src/extras/sprites_game.c and models.c, which call it inside an extras
 * sandbox whose world holds the battle module. The battle's own hooks
 * (battleFxViewCommand, battleFxViewInitActor) are in include/pc_game.h.
 */

#include "common.h"
#include "psyq.h"

struct SpriteActorCore;

/* The viewer's set-up: effects on, the Gear models' slots; the callbacks the
 * models' commands, the effects' bounds and each captured frame go to. */
void battleFxViewStart(s32 enabled, s32 models);
void battleFxViewModels(s32 (*command)(void*, s32, s32));
void battleFxViewArguments(s32 (*bounds)(void*, const void*, s32));
void battleFxViewCapture(void (*capture)(void*), void* data);
/* The backdrop's colour, the camera, the caster and target of the effect
 * played and its ordering table. */
void battleFxViewBackground(u8* rgb);
void battleFxViewCamera(MATRIX* view, s32 scene);
void battleFxViewContext(struct SpriteActorCore* caster, struct SpriteActorCore* target, OTag* ot, s32 parity);
/* A frame: the Gears' models drawn; whether the battle's sprites show. */
void battleFxViewRenderModels(MATRIX* view, OTag* ot, s32 parity, s32 advance);
s32 battleFxViewSceneVisible(void);
/* What the played effect did: sprite commands run, wobbles, trail segments. */
s32 battleFxViewCommands(void);
s32 battleFxViewWobbles(void);
s32 battleFxViewTrailSegments(void);
/* The terrain test of a sprite effect on its target. */
s32 battleSpriteViewTerrain(struct SpriteActorCore* actor, struct SpriteActorCore* target);

#endif /* PORT_GAME_BATTLE_FXVIEW_H */
