#ifndef PORT_SYSTEM_GAMEDATA_H
#define PORT_SYSTEM_GAMEDATA_H

/*
 * The game modules' initialised data, read from the player's disc at every
 * launch (gamedata.c). The executable holds the data's layout only: zero
 * storage in each module's data section and, per module, the copies that fill
 * it from the module's file on the disc (tools/pc_link.py writes them).
 */

#include <stddef.h>
#include <stdint.h>

/* Read every module's file from the image (.cue or raw .bin), check that it is
 * this build's region and that each module holds its data where the release
 * does, and fill the modules' data from it. A modified disc's data is its own;
 * what it changes is in portDataReport. Nothing is written unless every module
 * checks out. 1 on success; otherwise 0 and *why says what is wrong. Before
 * portModulesInit: the overlay resets, the soft reset and the extras' sandbox
 * keep what this leaves. */
int portDataLoad(const char* image, char* why, size_t size);

/* The same checks without filling anything: 1 if the port can play the image. */
int portDataCheck(const char* image, char* why, size_t size);

/* The verified image's boot file (CdImageInfo.exe), including its header.
 * The caller frees it. NULL if missing, unreadable or larger than limit. */
uint8_t* portDataReadBoot(const char* image, const char* exe, uint32_t limit, uint32_t* bytes);

/* One overlay as the game loads it, decompressed, without applying any of
 * its data. The caller frees the result. */
uint8_t* portDataReadModule(const char* image, const char* name, uint32_t* bytes);

/* A module the last loaded image changes (xg-mrj.4.9). */
typedef struct {
    const char* name; /* the module (config/<ver>/disc.yaml) */
    int data;         /* its copied data differs from the release's: the disc's is used */
    int code;         /* its code blocks (system/modsig.h) not the release's, whose changes do not apply;
                       * -1 when not compared */
    unsigned grown;   /* bytes past the release's end of the file (not applied) */
} PortDataChange;

#define PORT_DATA_CHANGES 32
typedef struct {
    char mod[64];     /* the verified or inferred edition name, else "" */
    int perfectWorks; /* a known preset or an unnamed disc with a distinctive part */
    int modPlays;     /* the edition or its parts change play, so netplay needs the same disc even when unnamed */
    char language[8]; /* a known translation's language (CdImageInfo.language), else "" */
    int changes;      /* 0: the release */
    PortDataChange change[PORT_DATA_CHANGES];
    /* What the disc's modules hold where the port looks (each module's copied data, its code blocks and any bytes
     * past the release's end), as one FNV-1a 64: the same for both discs of one release or one mod, another for
     * another mod (save states and netplay compare it, xg-mrj.4.10). */
    unsigned long long fingerprint;
} PortDataReport;

/* What the image portDataLoad last filled from differs in from the release. */
const PortDataReport* portDataReport(void);

/* A sentence for the player about that image when it is modified: 1 and the text,
 * or 0 and "" for the release. */
int portDataNotice(char* out, size_t size);

/* That image's name for messages: the known mod's, "a modified disc", or "the release". */
const char* portDataDiscName(void);

/* "US" or "JP": the release whose data this build lays out. */
const char* portDataRegionName(void);

/* Original boot-header heap boundaries, read from the player's disc. Zero
 * means absent/unsupported; these are independent of native overlay layouts. */
uint32_t portRetailHeapStart(int mode);

#endif /* PORT_SYSTEM_GAMEDATA_H */
