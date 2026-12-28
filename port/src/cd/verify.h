#ifndef PORT_CD_VERIFY_H
#define PORT_CD_VERIFY_H
#include <stddef.h>
#include <stdint.h>
typedef struct {
    int disc, sectors, entries;
    char region[3], boot[32];
    char exe[32];      /* the game's own executable in the ISO root: the boot file, or the one a mod's start program
                        * loads in its place (737's Disc 1 boots its menu, which loads OMEGA___.__) */
    int atelierFrench; /* recognized text-source layout */
    int perfectWorks;  /* Perfect Works' full presets (0.11.4, 0.12.1) as a text source (slots past the image masked) */
    int j2cChinese;    /* 737's Chinese patch of the JP discs (J2C 1.21) as a text source (its code slots masked) */
    int megeraRussian; /* Megera's Russian US discs (the file table its executable keeps; table is that one) */
    const char* mod;   /* the name of a known mod's edition (above), else NULL (xg-mrj.4.9) */
    const char* language; /* a known translation's: its text's language (a caption track's code: fr, de, ..., en for an
                           * undub of the English text), which the game's text and subtitles follow (gametext.h) */
    int modPlays;      /* that mod changes how the game plays, not only its text: netplay needs the same disc */
    int release;       /* the release's own disc, unpatched: its file and directory tables (verify.c releaseIndex) */
} CdImageInfo;
/* Read-only identity and file-table checks on an independently opened image.
 * Empty second paths are allowed. Neither function changes the drive/settings.
 * `why` is in English; the verifier's own reasons are marked for the catalogs
 * (N_), to be translated where they are shown (setup.h cdSetupSkipLine,
 * cdSetupRefusalText). An image the disc reader refuses has the reader's message
 * (disc.c), most of which name the path: a container's is "cd: FILE: " and its
 * reader's reason. Both are whole in CD_ERROR_SIZE bytes (disc.c refuses a path
 * longer than 2047). */
enum { CD_ERROR_SIZE = 2048 + 600 };
int cdVerifyImage(const char* path, CdImageInfo* info, char* why, size_t size);
/* Same verification when the caller supplies the one message on failure. */
int cdVerifyImageQuiet(const char* path, CdImageInfo* info);
/* The same as a text source (system/gametext.h). Every known translation's own discs start
 * the game too, so both accept the same images. */
int cdVerifyTextImage(const char* path, CdImageInfo* info, char* why, size_t size);
int cdVerifyPair(const char* first, const char* other, const char* region, CdImageInfo info[2], char* why,
                 size_t size);
/* MD5 fingerprint of a disc image (32 lowercase hex digits + NUL), using the
 * PS1 boot executable algorithm (cd.h cdDiscFingerprint). Returns 1 on success. */
int cdImageFingerprint(const char* path, char out[33]);
/* Same algorithm over a caller-provided raw 2352-byte sector reader. */
int cdFingerprintSectors(int (*readRaw)(void* ctx, int lba, uint8_t out[2352]), void* ctx, int sectors,
                         char out[33]);
/* `path` with its disc number exchanged (1 and 2) into `out`: every "Disc N" in it, and the file name's last
 * delimited "cdN"/"discN" (either case, after '-', '_' or ' ', no letter or digit after it). 0 when there is none,
 * or `out`'s `size` cannot hold it. */
int cdImageSibling(const char* path, char* out, size_t size);
/* An image of `region`'s Disc `disc` beside `image`, whatever its name: its
 * folder, the folder above and the folders in both (a folder per disc); in
 * each folder its .cue sheets, or its raw .bin, .iso and .img images (any
 * case) where it has none, and with or without sheets each disc of its .chd
 * and .pbp files; the first in name order that cdVerifyImage accepts. 1 and
 * its path in `out`, else 0. */
int cdFindImageBeside(const char* image, const char* region, int disc, char* out, size_t size);
/* The same, the release's own disc only (CdImageInfo.release): no mod's, known or not. */
int cdFindReleaseBeside(const char* image, const char* region, int disc, char* out, size_t size);
/* Why an image file or a cue sheet that cdVerifyImage refused is of no use,
 * told from its contents, for a message that names it (main.c, setup.c). A
 * .cue sheet is told by the files it names (found beside it, also in another
 * case): CD_REFUSED_COOKED when one is a cooked Xenogears image, else
 * CD_REFUSED_OTHER. Quiet: it prints nothing. */
enum {
    CD_REFUSED_OTHER,      /* a Xenogears raw or MODE2/2336 image (one cut short or damaged), a .chd or .pbp, or a
                            * cue sheet naming no cooked image: cdVerifyImage's own reason stands */
    CD_REFUSED_UNREADABLE, /* missing, not a file, or a read failed */
    CD_REFUSED_COOKED,     /* a Xenogears ISO of 2048-byte sectors the port cannot read, whatever its length (one
                            * that left its CD-XA audio sectors out does not line up with the disc) */
    CD_REFUSED_FOREIGN,    /* readable, with no Xenogears disc identity where sectors of 2352, 2048 or 2336 bytes
                            * keep it */
};
int cdRefusedImageKind(const char* path);
#ifndef __ANDROID__
/* One 'disc setup:' line on stderr, in the interface language, naming `path` and
 * saying why it was left out (cdRefusedImageKind); nothing for CD_REFUSED_OTHER,
 * whose own reason stands: cdSetupFirst has printed it. For an explicit image
 * (main.c). Defined in setup.c (it uses the interface's translations), whose
 * folder search says the same of an .iso/.img, and the reason of an OTHER one. */
void cdExplainRefusedImage(const char* path);
#endif
#endif
