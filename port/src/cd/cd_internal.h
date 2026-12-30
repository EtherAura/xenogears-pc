#ifndef PORT_CD_INTERNAL_H
#define PORT_CD_INTERNAL_H

/* Shared by the files of port/src/cd. */

#include "cd/cd.h"
#include "cd/verify.h"

#include <stdint.h>

/* ---- disc.c: the image ---- */

typedef struct CdDisc CdDisc;

/* Resolve a file named by a cue sheet or playlist, relative to that file's folder. A missing file keeps
 * its original spelling for the open error. Return 0 for an ambiguous or overlong path. */
int cdResolveImagePath(const char* source, const char* name, char* path, size_t size);

/* A folder search keeps the file names resolved by the cue reader, including tracks in subfolders. */
typedef struct {
    char** paths;
    size_t count, room;
    int sorted, unreadable;
} CdCueFiles;
void cdFreeCueFiles(CdCueFiles* files);
int cdIsCueTrack(CdCueFiles* files, const char* path);
int cdProbeSheet(const char* path, CdImageInfo* info, char* why, size_t size, CdCueFiles* files, int* kind);
int cdProbeImage(const char* path, CdImageInfo* info, char* why, size_t size);

enum { CD_FILE_TABLE_BYTES = 32768, CD_DIRECTORY_BYTES = 2048 };
/* Return the validated index from the open reader. A text source can contain
 * recognized non-file data in otherwise unused slots. */
int cdReadImageIndex(CdDisc* disc, int textSource, CdImageInfo* info, uint8_t table[CD_FILE_TABLE_BYTES],
                     uint8_t dirs[CD_DIRECTORY_BYTES], char* why, size_t size);
/* The file and directory tables the disc's game executable embeds (CdImageInfo.exe; cd/boot.c), as the kernel
 * keeps them: 1 when the disc verifies and they are read. */
enum { CD_EXE_DIRECTORY_BYTES = 0x80 };
int cdReadExeTables(CdDisc* disc, uint8_t table[CD_FILE_TABLE_BYTES], uint8_t dirs[CD_EXE_DIRECTORY_BYTES]);

CdDisc* discOpen(const char* path);
CdDisc* discOpenQuiet(const char* path, CdCueFiles* files); /* the caller reports the failure */
int discIsJapanese(CdDisc* disc);
/* This thread's last open failure, in English, at most CD_ERROR_SIZE bytes (verify.h, whose `why` it is). */
const char* discLastError(void);
void discClose(CdDisc* disc);
void discWarm(const CdDisc* disc); /* its files into the system's file cache, in the background (once per path) */
int discRead(CdDisc* disc, int lba, uint8_t* out); /* 2352 bytes; 0 outside the disc */
/* The image keeps 2048 bytes of each sector (a cooked .iso): discRead rebuilds the rest, all but the last two sound
 * groups of each movie audio sector, which it marks so (CD_XA_LOST_MARK, in the 20 bytes the format leaves unused
 * after a Form 2 sector's 18 groups) for the decoder to fill (xa.c). */
int discCooked(const CdDisc* disc);
#define CD_XA_LOST_MARK "xg:lost-2-groups"
#define CD_XA_LOST_GROUPS 2
int discSectorCount(const CdDisc* disc);
int discTrackCount(const CdDisc* disc);
int discTrackNumber(const CdDisc* disc, int i);
int discTrackStart(const CdDisc* disc, int i);   /* LBA of INDEX 01 */
int discTrackIsAudio(const CdDisc* disc, int i);
int discTrackAt(const CdDisc* disc, int lba);    /* index of the track holding lba */
void discWriteHeader(uint8_t* raw, int lba, int mode);

/* ---- container.c: a .chd or a PSP .pbp (disc.c opens them as it opens a cue sheet's files) ---- */

#include <stdio.h>

typedef struct CdContainer CdContainer;
enum { CD_CONTAINER_NONE, CD_CONTAINER_CHD, CD_CONTAINER_PBP };
typedef struct {
    int number, audio;
    int sectorBytes;  /* of its stored sectors: 2352, 2336 or 2048 */
    int sectors;      /* stored, a stored pregap's among them */
    int pregap;       /* sectors before INDEX 01 */
    int pregapStored; /* 1: they are its first stored sectors; 0: not in the image (a cue sheet's PREGAP) */
    int postgap;      /* sectors after it, never stored */
} CdContainerTrack;
int cdContainerKind(FILE* fp); /* by its first bytes: CD_CONTAINER_* */
/* Disc `disc` (1 on) of the image open as fp, which it takes (closed on a failure too); NULL and why if not. `why` is in
 * English; the reasons with no value in them are marked for the catalogs (N_), to be translated where they are shown
 * (setup.c). */
CdContainer* cdContainerOpen(FILE* fp, int disc, char* why, size_t size);
void cdContainerClose(CdContainer* c);
int cdContainerKindOf(const CdContainer* c);
int cdContainerDiscCount(const CdContainer* c); /* in its file: a .pbp of several discs, 2 to 5; else 1 */
int cdContainerTrackCount(const CdContainer* c);
const CdContainerTrack* cdContainerTrack(const CdContainer* c, int i);
int cdContainerRead(CdContainer* c, int track, int sector, uint8_t* out); /* the track's stored sector: 1 if read */
/* A disc image's path: a file's, or "<file>#N", disc N of a .pbp of several discs. The file into `file`; the
 * disc's number (1 for a plain path), 0 for a number out of range. */
int cdImagePathDisc(const char* path, char* file, size_t size);
/* The discs in the image file at path: those of a .pbp of several, else 1; 0 if it cannot be opened. */
int cdImageDiscs(const char* path);

/* ---- drive.c: the drive and its controller ---- */

/* Controller commands (psx-spx numbering). */
enum {
    CDC_SYNC = 0x00,
    CDC_NOP = 0x01,
    CDC_SETLOC = 0x02,
    CDC_PLAY = 0x03,
    CDC_FORWARD = 0x04,
    CDC_BACKWARD = 0x05,
    CDC_READN = 0x06,
    CDC_MOTORON = 0x07,
    CDC_STOP = 0x08,
    CDC_PAUSE = 0x09,
    CDC_INIT = 0x0A,
    CDC_MUTE = 0x0B,
    CDC_DEMUTE = 0x0C,
    CDC_SETFILTER = 0x0D,
    CDC_SETMODE = 0x0E,
    CDC_GETPARAM = 0x0F,
    CDC_GETLOCL = 0x10,
    CDC_GETLOCP = 0x11,
    CDC_SETSESSION = 0x12,
    CDC_GETTN = 0x13,
    CDC_GETTD = 0x14,
    CDC_SEEKL = 0x15,
    CDC_SEEKP = 0x16,
    CDC_TEST = 0x19,
    CDC_GETID = 0x1A,
    CDC_READS = 0x1B,
    CDC_RESET = 0x1C,
    CDC_READTOC = 0x1E,
};

/* Interrupt types the controller raises (INT1..INT5). */
enum {
    CDI_DATAREADY = 1,
    CDI_COMPLETE = 2,
    CDI_ACKNOWLEDGE = 3,
    CDI_DATAEND = 4,
    CDI_DISKERROR = 5,
};

/* Stat bits. */
enum {
    CDS_ERROR = 0x01,
    CDS_MOTOR = 0x02,
    CDS_SEEKERROR = 0x04,
    CDS_IDERROR = 0x08,
    CDS_SHELLOPEN = 0x10,
    CDS_READ = 0x20,
    CDS_SEEK = 0x40,
    CDS_PLAY = 0x80,
};

/* Send a command with its parameter bytes; the responses arrive later as
 * interrupts through cdInterrupt (libcd.c). */
void driveCommand(uint8_t com, const uint8_t* param, int paramCount);

/* Deliver every drive event due by now (the interrupt line, polled). Returns
 * the number delivered. */
int drivePoll(void);

/* Whether an event has been due for longer than `slack` seconds (the safe
 * points are not delivering it). */
int driveOverdue(double slack);

/* The data FIFO of the sector of the last INT1: copy `bytes` from the read
 * position on (zeros past the end), as the CD DMA would. */
void driveReadFifo(void* dst, int bytes);

/* The last INT1's raw sector (2352 bytes), for a test or a caller that needs
 * its header (cd_drivetest reads the MSF there); the streaming library reads
 * the FIFO through driveReadFifo instead. */
const uint8_t* driveCurrentSector(void);

/* Acknowledge pending interrupts (CdFlush): drop due, undelivered ones. */
void driveFlush(void);

uint8_t driveMode(void);

/* cdReadExeTables of the disc in the drive (0 without one, or in a build without verify.c). */
int driveExeTables(uint8_t table[CD_FILE_TABLE_BYTES], uint8_t dirs[CD_EXE_DIRECTORY_BYTES]);
/* The disc's file and directory tables as its check reads them (cdReadImageIndex): where its files are (Megera's
 * Russian: its executable's copy), a known mod's code slots masked. 1 when the disc verifies. */
int driveImageIndex(uint8_t table[CD_FILE_TABLE_BYTES], uint8_t dirs[CD_DIRECTORY_BYTES]);

/* ---- libcd.c: LIBCD's interrupt handler ---- */

void cdInterrupt(int type, const uint8_t* response, int count);
int cdReadyCallbackSet(void);

/* ---- xa.c: XA-ADPCM sectors the drive sends to the SPU ---- */

void xaSubmitSector(const uint8_t* raw);
/* Decode a raw 2352-byte XA audio sector into interleaved stereo frames (mono on both sides) with the CD
 * controller's history: the frame count, and the sample rate in *rate. */
int xaDecodeSector(const uint8_t* raw, int16_t* lr, int* rate);
/* ---- world.c: a world of its own (cd.h cdWorldCreate) ---- */

/* Each file's part of a world: *PartSize bytes, made by *PartInit, exchanged
 * with the file's state by *PartSwap (entering and leaving are the same swap). */
#include <stddef.h>
/* (swapbytes.c, a file of its own that a part's test links) */
void cdSwapBytes(void* a, void* b, size_t n);
#define CD_SWAP(mine, theirs) cdSwapBytes(&(mine), &(theirs), sizeof(mine))
size_t drivePartSize(void);
void drivePartInit(void* blob, CdDisc* disc); /* the part owns the disc */
void drivePartFree(void* blob);
void drivePartSwap(void* blob);
size_t libcdPartSize(void);
void libcdPartInit(void* blob);
void libcdPartSwap(void* blob);
size_t streamPartSize(void);
void streamPartInit(void* blob);
void streamPartSwap(void* blob);
size_t regionalPartSize(void);
void regionalPartInit(void* blob);
void regionalPartSwap(void* blob);
size_t movieVideoPartSize(void);
void movieVideoPartInit(void* blob);
void movieVideoPartSwap(void* blob);
size_t xaPartSize(void);
void xaPartInit(void* blob);
void xaPartSwap(void* blob);

/* ---- logging ---- */

extern int cdLogLevel;
void cdLog(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

#endif /* PORT_CD_INTERNAL_H */
