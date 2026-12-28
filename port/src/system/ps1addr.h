#ifndef PORT_SYSTEM_PS1ADDR_H
#define PORT_SYSTEM_PS1ADDR_H

/* PS1 addresses in the two releases (tools/test_ps1addr.py checks both columns). */
#ifdef VERSION_JP
#define PS1_ADDR(us, jp) (jp)
#else
#define PS1_ADDR(us, jp) (us)
#endif

/*                                      US           JP */
#define PS1_gameState         PS1_ADDR(0x8006D634u, 0x8006CCC4u)
#define PS1_fieldMapNumber    PS1_ADDR(0x8004F34Cu, 0x8004E9F0u)
#define PS1_currentParty      PS1_ADDR(0x80062590u, 0x80061C20u)
#define PS1_g_playTimeSeconds PS1_ADDR(0x80059418u, 0x80058AB4u)
#define PS1_g_playTimeMinutes PS1_ADDR(0x80059420u, 0x80058ABCu)
#define PS1_g_playTimeHours   PS1_ADDR(0x80059484u, 0x80058B20u)
#define PS1_g_playTimeInVsync PS1_ADDR(0x80059488u, 0x80058B24u)
#define PS1_currentlyPlayingMusic PS1_ADDR(0x8004F324u, 0x8004E9C8u)
#define PS1_overlayLoadAddress PS1_ADDR(0x80018084u, 0x80018084u)

/* In the field overlay. */
#define PS1_fieldVars         PS1_ADDR(0x800C3A68u, 0x800C2F3Cu)
#define PS1_g_menuIdToOpen    PS1_ADDR(0x800ADB64u, 0x800AD03Cu)
#define PS1_fieldMoviePlayerStatus PS1_ADDR(0x800ADB6Cu, 0x800AD044u)

#endif /* PORT_SYSTEM_PS1ADDR_H */
