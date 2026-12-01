#ifndef PC_PWRULES_H
#define PC_PWRULES_H

/*
 * Perfect Works Build's rules where the game C hands over to the port's own (PLATFORM_PC; which feature is on:
 * pc_perfectworks.h, pcPerfectWorks). Written from PW's documents and from what its program was measured to do
 * (docs/pwb/main-menus-world.md), none of PW's code included.
 *
 * The menus' rules (port/src/system/pwmenu.c) take the game's types: they are declared when main/game_state.h
 * and menu/menu.h came first. The movies' subtitles: port/src/cd/pwsubs.c.
 */

#ifdef PLATFORM_PC

#if defined(MAIN_GAME_STATE_H) && defined(MENU_MENU_H)
/* PW_DRIVES (applyItemToCharacter, the menu): a stat item's boosts, `bits` its mC_flags and `amount` its
 * m8_amount. Each boosted stat is added in full and capped (ATK, DEF, ETH, EDF 200; Max HP 999; Max EP 99;
 * 0x200 agility 16; 0x100 the Deathblow learning rate 12); Max EP stays at most 99 whatever the bits. */
void pcPwStatItem(GameStateCharacter* c, s32 amount, s32 bits);

/* PW_GEAR_PARTS: an accessory's Def (ether 0: the 16 bits at +0x0C) or EthDef (ether 1: at +0x0E). */
s32 pcPwGearArmour(MenuGearAccessory* acc, s32 ether);

/* PW_GEAR_PARTS: a Deathblower part (types 6, 7 and 8 alike): the combos its value's high byte names (bit 0:
 * 0x1000 + 0x800 grant 0x400; bit 1: 0x200 + 0x100 grant 0x80; bit 2: 0x40 + 0x20 grant 0x10), then the value
 * into m48 and its low byte onto the attack bonus, as a type 9 part. */
void pcPwDeathblowerPart(GameStateGear* gear, u16* abilities, MenuGearAccessory* acc);
#endif

/* PW_FMV_SUBTITLES (src/video_player): a movie frame is complete in VRAM (x0, y0 to x1, y1 exclusive, VRAM
 * halfwords; `frame` the stream's frame number) from file `fileIndex` of the directory table slot `directory`
 * (the player's strDirectory + strDirectoryOffset); single: the player's one-slice mode. The player stops. */
void pcPwSubsFrame(s32 fileIndex, s32 directory, s32 frame, s32 x0, s32 y0, s32 x1, s32 y1, s32 rgb24, s32 single);
void pcPwSubsStop(void);

#endif

#endif /* PC_PWRULES_H */
