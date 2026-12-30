#ifndef PC_GAMEPLAY_H
#define PC_GAMEPLAY_H

#ifdef PLATFORM_PC
#include <common.h>

/* Comfort buttons (menu_comfort, off by default): Square sorts the Item page and takes the strongest
 * weapon on the Equipment page. */
int pcGameplayMenuComfort(void);
/* The caller owns the fractional countdown tick in its overlay, so reset
 * and extras sandboxes keep independent encounter clocks. No random draws. */
int pcGameplayEncounterTicks(int* fraction);
/* The field's frame cap in vblanks (native 2, or 3/4 in the slower script
 * schedules): the Enhanced engine's 60 Hz field (field60=1, XG_FIELD60)
 * halves it (docs/ENGINE_PLAN.md, xg-hbc.6; engine/src/field/f_80072140.c);
 * the Original never calls this. */
int pcGameplayFieldFrameVBlanks(int native);
/* The Enhanced engine's 60 Hz field on (field60), and its 20 and 15 fps rooms
 * at 60 Hz too (field60slow). */
int pcGameplayField60(void);
int pcGameplayField60Slow(void);
/* A 60 Hz field frame of a 20 or 15 fps room: the sprites' speed and gravity
 * keep more bits (engine/src/main/sprite_actor.c). Set at a field frame's start
 * and cleared at its end (engine/src/field/f_80072140.c), by the soft reset or
 * by the load of a state outside the field. */
void pcGameplaySetSpritePrecise(int on);
int pcGameplaySpritePrecise(void);
/* The Enhanced engine's 60 Hz world map (worldmap60, XG_WORLDMAP60;
 * engine/src/worldmap/w_80070CFC.c) and battle (battle60, XG_BATTLE60;
 * port/src/game/battle/gearpose.c). */
int pcGameplayWorldmap60(void);
int pcGameplayBattle60(void);
/* The Enhanced 60 Hz field's picture oracle (xg-hbc.19.3; engine/src/field/f_80072140.c):
 * the drawing code adds what it draws into a slot's hash (XG_SWEEP_PICTURE FP lines). */
enum { PC_FIELD_PIC_FADERS, PC_FIELD_PIC_PARTICLES, PC_FIELD_PIC_DIALOGS, PC_FIELD_PIC_DISTORT, PC_FIELD_PIC_GEARS,
       PC_FIELD_PIC_TRANSITION, PC_FIELD_PIC_SCROLL, PC_FIELD_PIC_TASKS, PC_FIELD_PIC_COUNT };
void pcFieldPicAdd(int slot, int value);
/* The Enhanced 60 Hz field's off-tick frames (engine/src/field): the dialogue
 * text step (engine/src/main/dialog.c) skips them. Set around the field's
 * dialog drawing, 0 everywhere else. */
void pcGameplaySetDialogStepSkip(int skip);
int pcGameplayDialogStepSkip(void);
/* ... and a frame between previewing the next page's clear draws no text lines (xg-hbc.19.5). */
void pcGameplaySetDialogHideLines(int on);
int pcGameplayDialogHideLines(void);
/* A freshly loaded sBattleEntity for an enemy slot; never saved party data. */
void pcGameplayEnemyStats(void* entity);
void pcGameplayEnemyStatsForType(void* entity, int set, int type);
void pcGameplayEnemyLoaded(void* entity, int slot, int set, int type);
void pcGameplayEnemyCopied(int dest, int source);
/* Enemy script units: kind 0 byte stats, 1 word stats, 2 Gear HP;
 * field is the VM field ID (Gear HP: 0 max, 1 current). Party is unchanged. */
int pcGameplayEnemyScriptValue(int slot, int kind, int field, int value, int read);
/* The battle class for rewards: the field/world-map countdown rolled
 * config (an index into battleConfigs); a battle loads requestedBattleConfig
 * (chained: requested by battle event op 0x24). */
void pcGameplayRandomBattle(int config);
void pcGameplayBattleStart(int config, int chained);
/* A random battle's music (battle_music): 0 the game's, 1 the area's song
 * goes on; always 0 online. pcFieldBattleMusic (port/src/game/main/battlemusic.c)
 * gives the song for a room's random battle that would play id: the loaded
 * one when it is a song that can be heard and the second resident sample bank
 * is loaded, else id, which loads that bank again. No random draws. */
int pcGameplayBattleMusic(void);
int pcFieldBattleMusic(int id);
/* The world map's (the same file). Leaving for a battle: 1 when its song goes
 * on, with a stopped copy of it in savedMusicInstance; 0 when the battle's own
 * is to play (a gauntlet's always does). Coming back: 1 when the world map's
 * song is still the one loaded; it reads only the game's memory, so it is
 * right after a loaded state, whatever the switch says now. pcWorldMusicRaise
 * then brings that song to full volume, without starting it again. */
int pcWorldBattleMusicKeep(void);
int pcWorldMusicKept(void);
void pcWorldMusicRaise(void);
/* Turn order: how many places to show (0 when off, online or in versus).
 * Always is 1 for mode 2, which shows the column without a press of Select. */
int pcGameplayTurnOrder(void);
int pcGameplayTurnOrderAlways(void);
/* Once a picture with the slot of the one who acts (-1 between turns), 1 in a turn's first picture. */
int pcGameplayTurnBegan(int acting);
/* What a score is, by its own name (port/src/game/main/songkind.c). */
enum {
    PC_SCORE_NONE,   /* no score, or one without a name */
    PC_SCORE_SONG,
    PC_SCORE_SOUNDS, /* only a place's sounds: wind, a cave, a factory */
    PC_SCORE_SHORT,  /* a short piece that ends by itself */
    PC_SCORE_SILENT  /* a film's silent stand-in */
};
struct SeqFile;
int pcScoreKind(const struct SeqFile* score);
/* Final awards, after native EXP sharing/bonuses or gold eligibility. */
unsigned int pcGameplayExperience(unsigned int amount);
unsigned int pcGameplayGold(unsigned int amount);
/* One eligible attack's deathblow practice: the native adds increment
 * (learn rate + accessory bonus) to progress (below 65000) for character
 * (m56_battleCommandLoadout) and combo counter (0..6); returns the new
 * progress, the setting's share of increment with a carried remainder. */
unsigned int pcGameplayDeathblowPractice(unsigned int character, unsigned int combo, unsigned int progress,
                                         unsigned int increment);
int pcGameplayDeathblowLearning(void);
/* Attacks left at the current rate and carry, or -1 if practice cannot
 * reach need. Asking leaves the next attack's carry alone. */
int pcGameplayDeathblowUses(unsigned int loadout, unsigned int combo, unsigned int progress,
                            unsigned int increment, unsigned int need);
int pcGameplayDeathblowCoach(void);
/* Dialogue settings. The printer started text (twoByteLead: dialogFontVar0)
 * in window; extra printer steps for window this frame; the field (context
 * 0) or battle (1) page waiting for confirm at play time now (vsyncs): 1
 * when auto-advance presses. */
void pcGameplayDialogueText(const void* window, const unsigned char* text, int twoByteLead);
int pcGameplayDialogueSteps(const void* window, int confirmHeld);
int pcGameplayDialogueAuto(int context, int waiting, unsigned int now);
/* The field's chest item window. Leave the inventory check and award to
 * the script, including its separate warning when the item won't fit. */
int pcGameplayChestMessages(void);
int pcFieldIsChestMessage(void);
/* DialogWindow.m40C_flags, set afresh on each open. Hide just the wait icon. */
#define PC_DIALOG_CHEST 0x100
/* The targeted enemy's HP and statuses (port/src/game/battle/enemyinfo.c):
 * the setting, only enemies met before, and Select's tap (1 on its release
 * without a chord; chord: set when another button joined it). */
int pcGameplayEnemyInfo(void);
int pcGameplayEnemyInfoKnown(void);
int pcGameplaySelectTap(int previous, int held, int* chord);
/* Retry a lost battle: the checkpoint as a battle starts (battleMain), the
 * Retry / Game over choice when its loop ends in a wipe the game would end
 * in its game over, and the restart where that game over would start
 * (battle_boot.c): 1 when the battle starts again
 * (port/src/game/main/retry.c, port/src/game/battle/retryprompt.c). */
void pcRetryCheckpoint(void);
void pcBattleRetryOffer(void);
void pcBattleRetryDraw(void);
int pcRetryRestore(void);
/* The setting and its battle class (port/src/system/gameplay.c); the prompt
 * offered only with this battle's checkpoint, Retry chosen (the gauntlet
 * reads it), and chosen before the battle finishes (retry.c). */
int pcGameplayBattleRetry(void);
void pcGameplayBattleRetryClass(void);
int pcRetryAvailable(void);
int pcRetryArmed(void);
void pcRetryArm(void);
/* One shared opt-in for corrections to original-game defects. */
int pcGameplayOriginalBugFixes(void);
struct SpriteActorCore;
/* Horizontal correction for the first part of Fei's rear run frame, in sprite texels. */
int pcGameplayFeiRunArmOffset(const struct SpriteActorCore* actor);
/* The Deus camera fix (defaults on; b_800B7C28.c). */
int pcGameplayDeusCameraFix(void);
/* Uninterrupted combos (F1 > Gameplay, default off): a Combo's deathblows go
 * one into the next, without the jump into the ready stance or, after the
 * first, the charge-up (port/src/game/battle/combo.c, from the battle sprite
 * VM, b_800C11CC.c: the opening guard of a deathblow script, and the call op). */
int pcGameplayUninterruptedCombos(void);
/* Disable battle flashes (F1 > Gameplay > Battles, default off): removes the
 * white flash when the screen shatters at the start of a battle (b_800B6F0C.c)
 * and additive full-screen flashes during battle attacks (b_800B15D8.c). */
int pcGameplayDisableBattleFlashes(void);
/* Cheats (F1 > Battles > Cheats, each off by default; port/src/system/gameplay.c):
 * pcGameplayCheat is 1 while one is on (one-hit kills: for this battle's
 * class too). The battle's side (port/src/game/battle/cheats.c), never in a
 * versus match: the party's EP and fuel filled as a battle loads (battleMain);
 * a damage queue entry's change to an entity, just before applyChangeToHpOrMp
 * applies it; 1 when entity pays no cost of a cheat's kind (EP, fuel, a
 * battle item); 1 when a status that knocks entity out does not take. */
enum {
    PC_CHEAT_INVINCIBLE,
    PC_CHEAT_INFINITE_EP,
    PC_CHEAT_INFINITE_FUEL,
    PC_CHEAT_KEEP_ITEMS,
    PC_CHEAT_ONE_HIT_KILLS,
    PC_CHEAT_COUNT
};
int pcGameplayCheat(int cheat);
void pcCheatBattleLoaded(void);
void pcCheatDamage(int queue, int entity);
int pcCheatFree(int cheat, int entity);
int pcCheatShielded(int entity);
/* Auto-run (F1 > Controls, default off; port/src/game/field/autorun.c): on
 * the field the player's character runs unless the run button is held, where
 * the game listens to that button. updateEntityEventCode3 (f_8008083C.c) asks
 * pcFieldRunHeld whether the character runs this frame. */
int pcGameplayAutoRun(void);
int pcFieldRunHeld(void);
/* XG_STICK_WALK (0 off, 1 and 2 enable the round dead zone). Off online. */
int pcGameplayStickWalk(void);
/* The world map's camera-relative stick angle, or the digital course. */
s32 pcWorldWalkAngle(u16 held, s32 yaw, s32 direction);
/* The field's stick angle or the table's rotation, before the camera turn. */
s32 pcFieldWalkAngle(s32 port, u16 held, s32 rotation);
/* Open equipment lists show eight rows. first and last are the first
 * visible line and its maximum, independent of the cursor row. */
int pcGameplayEquipPagesSetting(void);
void pcGameplaySetEquipPages(int enabled);
int pcGameplayEquipPages(void);
s32 pcListPage(s32 first, s32 last, s32 button);
/* The optional on-foot Party Change shortcut is always off online. */
int pcGameplayPartyChangeAnywhere(void);
void pcGameplayPartyChangeUnavailable(void);
/* Raw port 1 before Select filtering, over all vblanks of a native field frame.
 * buttons is their union, released the buttons let go within the frame, and
 * chorded the buttons claimed by a shortcut or held alongside another
 * button or camera input at least once. */
typedef struct {
    unsigned short first, last, buttons, released, chorded;
    unsigned int elapsed; /* vblanks since the last button change in this frame, capped at INT_MAX */
    int sampled, cameraInUse;
} PcPartyChangeInput;
PcPartyChangeInput pcPadTakePartyChangeInput(void);
void pcFieldPartyScriptSize(int bytes);
void pcFieldPartyChangeReset(void);
void pcFieldPartyChangeTick(void);
/* True while the shortcut still owns the Party Change request. */
int pcFieldPartyChangeIsFreePlay(void);
/* Check the proposed party without consuming the request. Scripted menus always allow it. */
int pcFieldPartyChangeCanSwap(const unsigned char party[3]);
/* Consume the request on every menu return. True only for free play. */
int pcFieldPartyChangeReturn(void);
/* After the slot buffers have been allocated again. True if the new
 * party is loaded and bound, false to reload the opening files as usual. */
int pcFieldPartyChangeSwap(void);
/* A field channel's looping sound effect, which a menu's sounds cut, starts
 * again after the menu (port/src/game/field/sfxkeep.c): OP_C4SubSub1 notes
 * each start; openFieldMenu takes the mask before the menu, restores after. */
void pcFieldSfxPlayed(int id, int volume, int pan, int channel);
unsigned int pcFieldSfxLoopingMask(void);
void pcFieldSfxRestore(unsigned int mask);
/* Original-game bug fixes in a field's script as it is decompressed
 * (port/src/game/field/scriptfix.c; code: the routines' bytecode). */
void pcFieldScriptFixes(int field, unsigned char* code, int size);
/* A field's NPC sprite slot (-1: every slot) as initFieldData loads the field: the
 * sprite pack's room preload decodes their cels in the background (port/src/gpu/texture_pack.c). */
void pcSpritePackPreload(int field, int npc);
/* The current party (currentParty, 0xFF empty), just before pcSpritePackPreload(field, -1): that
 * preload queues the party's field dolls' poses too (xg-hbc.26). */
void pcSpritePackParty(int a, int b, int c);
/* A field music instance just created and started (updateMusicState2). */
void pcFieldMusicStarted(int music, void* instance);
/* A freshly read dialogue TIM, before loadTimToVram changes its header. */
void pcGameplayPortraitTim(void* tim, unsigned int bytes, unsigned int file);
/* Gauntlets (F1 > Gameplay > Gauntlet; port/src/system/gauntlet.h). The
 * platform keeps the run: its state (0 none, 1 waiting for the field or the
 * world map, 2 running), its fights (a field's 16 battle configs, the config
 * index, the party, Gears or not), the current one and the recovery. */
int pcGauntletState(void);
int pcGauntletTakeStart(void); /* 1: the first fight starts now */
int pcGauntletFight(int index, unsigned char* table, unsigned char* party, int* gear); /* config, -1 past the end */
int pcGauntletFightMusic(int index); /* the theme the story plays before it, -1 none */
void pcGauntletAlone(unsigned char config[0x20]); /* play this battle without its story event or substitute party */
int pcGauntletCurrent(void);
void pcGauntletNext(void);
void pcGauntletRetried(void);
int pcGauntletRecovery(void);
int pcGauntletQuitting(void);
void pcGauntletFinish(int completed);
/* The game's side (port/src/game/main/gauntlet.c): the first fight from the
 * field or the world map (1 when it starts), each battle's set-up
 * (battleMain), its outcome before finishBattle (battle/gauntlet.c passes
 * the battle's state) and the next mode where battle_boot picks it (-1: the
 * game's own). */
int pcGauntletStartBattle(void);
void pcGauntletBattleSetup(void);
int pcGauntletOver(int running, int eventLoss, int nativeChain, unsigned int knockedOut);
int pcGauntletBattleEnd(void);
void pcGauntletBattleOverHook(void);
void pcGauntletSpaceGears(void);
void pcGauntletFieldTick(void);
int pcGauntletGameRoster(unsigned char* ids, unsigned char* hasGear, unsigned char* names, unsigned char* party);
/* The platform's start of a run (port/src/system/gauntlet.c): the mode the
 * kernel boots (-1 none); and the game's (port/src/game/main/gauntlet_boot.c):
 * the chosen save's Gear parts and the run's music. */
int pcGauntletBootMode(void);
int pcGauntletRestoreSave(const unsigned char* block);
void pcGauntletStartMusic(int id);
/* A prepared card start skips the boot logo. */
int loadSaveBootMode(void);
/* Restore an 8 KB card block for entry into its room or the world map.
 * Returns 0 on refusal, leaving the running game unchanged. */
int pcLoadSaveState(const unsigned char* block);
#endif

#endif
