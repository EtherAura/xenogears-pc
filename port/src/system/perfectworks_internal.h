#ifndef PORT_SYSTEM_PERFECTWORKS_INTERNAL_H
#define PORT_SYSTEM_PERFECTWORKS_INTERNAL_H

/* Perfect Works Build's parts (perfectworks.c) and their markers (pwsig.c, written by tools/pwsig.py). */

enum PwPart {
    PWP_BATTLE_FIXES,
    PWP_BATTLE_REBALANCE,
    PWP_NO_BATTLE_FLASHES,
    PWP_ARENA_BASIC,
    PWP_ARENA_NAMES,
    PWP_FAST_TEXT,
    PWP_JP_CONTROLS,
    PWP_FMV_SUBTITLES,
    PWP_HALF_ENCOUNTERS,
    PWP_STORY_MODE,
    PWP_DRIVES,
    PWP_GEAR_PARTS,
    PWP_GEAR_SHOP_ETHER_AMP,
    PWP_NAME_TRAILING_S,
    PWP_BATTLE_DIALOGUE,
    PWP_PARTS
};

/* The detected parts' names for startup and F1, in enum order. The disc's identity selects the fixes label. */
int perfectWorksPartNames(int perfectWorks, const char* names[PWP_PARTS]);

/* A place in one of PW's modules that differs from the release exactly when the part is on the disc. */
typedef struct {
    int part;           /* enum PwPart */
    const char* module; /* config/us/disc.yaml's name */
    int dir, file;      /* a copy of the module elsewhere on the disc (the field menu's 10/05), or -1 */
    unsigned int offset; /* in the module's file as loaded */
    unsigned int hash;   /* FNV-1a 64 of PW's 8 bytes there, cut to 32 bits */
} PwMarker;

extern const PwMarker pwMarkers[];
extern const int pwMarkerCount;

#endif /* PORT_SYSTEM_PERFECTWORKS_INTERNAL_H */
