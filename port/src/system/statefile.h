#ifndef PORT_SYSTEM_STATEFILE_H
#define PORT_SYSTEM_STATEFILE_H

/*
 * Save state files (statefile.c): the header, the build id, packing, slots.
 *
 *   "XGSTATE\0", u32 format version, u32 header size, then the header
 *   (little-endian, at fixed offsets: a state from another build or format
 *   still shows in the slot list), the thumbnail and the body, each packed
 *   (statecodec.h). The body is the chunks savestate.c writes (statecodec.h
 *   StateChunk).
 *
 * A slot saved at a safe point (STATE_FLAG_PORTABLE) has a trailer after the
 * packed body, which readers of the body alone never reach (older builds
 * read the header, the thumbnail and the body by their sizes):
 *   "XGCANON\0", u32 version (1), u32 0, u64 the bytes that follow,
 *   u64 the writer's schema hash, s32 its safe point, u32 the string count,
 *   each string: u64 address, u32 length, the bytes (no NUL), by address;
 *   u64 stateHash of the trailer before it, from its magic on.
 * A portable slot with STATE_FLAG_WIDE_FULL has older readers' wide chunks
 * followed by wide.full, an exact widescreen snapshot in the same chunk format.
 *
 * A slot saved between safe points (STATE_FLAG_EXACT) is the portable state
 * of the last safe point before it, as above, and holds the moment of the
 * save itself for the build that wrote it, between the packed thumbnail and
 * the body, inside what the header gives as the packed thumbnail's size (a
 * reader that knows nothing of it skips it on its way to the body, and shows
 * the slot without a picture):
 *   "XGEXACT\0", u32 version (1), u32 0, u64 the size of the state that
 *   follows: a state file's own header and packed body, no thumbnail;
 *   u64 the section's size from its magic to here.
 *
 * A state this installation wrote carries its MAC (xg-89ft.5), the last
 * thing in what the header gives as the packed thumbnail's size (after the
 * exact moment's section and XGSIGN when present; a reader that knows nothing
 * of it skips it on its way to the body, and shows the slot without a picture):
 *   "XGMAC\0\0\0", u32 version (1), u32 0, the tag (32 bytes), u64 the
 *   section's size (56).
 *
 * A state written with a persistent installation key also carries XGSIGN v1
 * immediately before XGMAC (or at the end of thumbPacked on a shared export
 * without XGMAC):
 *   "XGSIGN\0\0", u32 version (1), u32 kind (StateDeviceKind), 32-byte Ed25519
 *   publicKey, 32-byte BLAKE2b-256 schemaDigest (zeros only if not portable),
 *   u64 n (0 on local slots, 1..STATE_SIGN_SCHEMA_MAX on shared exports),
 *   n bytes packed "XGSCHEMA" blob, 64-byte Ed25519 signature, u64 sectionSize
 *   (160 + n).
 *
 * Only a state with a valid own XGMAC loads raw: a raw state is the game's
 * memory and stack as they were, as trusted as a program. Any other converts
 * (stateportable.h) after offline device/user trust acceptance, or is refused.
 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define STATE_FORMAT 1
#define STATE_SLOTS 30 /* numbered save slots, shared with the engine-restart handoff */
#define STATE_MAC_SIZE 32 /* a MAC's tag, and stateDigest's */
#define STATE_PK_SIZE 32
#define STATE_SIG_SIZE 64
#define STATE_THUMB_W 160
#define STATE_THUMB_H 120
#define STATE_FILE_MAX (64u << 20)        /* 64 MiB maximum .xgs file size read whole */
#define STATE_BODY_MAX (128ull << 20)     /* 128 MiB maximum uncompressed bodySize */
#define STATE_SIGN_SCHEMA_MAX (16u << 20) /* 16 MiB maximum embedded packed schema */
#define STATE_DEVICES_MAX 256

typedef enum {
    STATE_DEVICE_OTHER = 0,
    STATE_DEVICE_ANDROID_PHONE = 1,
    STATE_DEVICE_ANDROID_TABLET = 2,
    STATE_DEVICE_ANDROID_TV = 3,
    STATE_DEVICE_WINDOWS = 4,
    STATE_DEVICE_LINUX = 5,
    STATE_DEVICE_STEAM_DECK = 6,
    STATE_DEVICE_FREEBSD = 7,
    STATE_DEVICE_COUNT = 8
} StateDeviceKind;

typedef enum {
    STATE_SIGN_NONE = 0,   /* no XGSIGN section and !STATE_FLAG_SIGNED */
    STATE_SIGN_VALID = 1,  /* XGSIGN present, well-formed, strict Ed25519 verified */
    STATE_SIGN_INVALID = 2 /* bad signature, or STATE_FLAG_SIGNED with missing/malformed XGSIGN */
} StateSignStatus;

typedef struct {
    uint8_t pk[STATE_PK_SIZE];
    uint32_t kind;       /* StateDeviceKind (0..7) */
    char version[16];    /* releaseVersionValid() version or "" */
    char acceptedAt[12]; /* UTC "YYYY-MM-DD" */
} StateDeviceEntry;

typedef struct {
    uint32_t targetEngine;
    uint32_t slot; /* 1..STATE_SLOTS for slot load, 0 for explicit path */
    uint32_t starterPid;
    int64_t createdAt;
    uint8_t fileDigest[STATE_MAC_SIZE];
    char path[1100];
} StatePendingLoad;

typedef struct {
    uint8_t buildId[16];
    char region[4];      /* "US", "JP" */
    uint32_t disc;       /* 1, 2 */
    char serial[16];     /* the disc's boot file: SLUS_006.64... */
    uint32_t sectors;
    uint32_t vblank;
    int64_t savedAt;     /* Unix seconds */
    uint32_t playTime;   /* the game's, seconds */
    int32_t mode;        /* the game mode bootGame started (kernel.c gameModes) */
    int32_t place;       /* the field's id in the field, else -1 */
    char label[96];
    uint32_t flags;      /* STATE_FLAG_* */
    uint64_t dumpFrames; /* XG_AUDIO_DUMP's length at the save */
    uint32_t thumbW, thumbH;
    uint64_t bodySize;   /* raw */
    uint64_t bodyHash;   /* stateHash of the raw body */
    uint32_t engine;     /* system/engine.h: 0 Original, 1 Enhanced (older files: 0) */
    char appVersion[16]; /* the app's version that saved it (stateAppVersion; "" if none) */
    uint64_t imageBias;  /* read: the writer's load bias (stateImageBias when it saved); a write records this
                          * process's own */
    /* The disc the state was made on (xg-mrj.4.10): its identity (savestate.c: its file tables and the modules'
     * fingerprint, gamedata.h) and its name for messages ("the release", a mod's). 0 and "": not recorded (files
     * from before it). Kept in the label's tail (STATE_LABEL_SHOWN), which older readers never show. */
    uint64_t discId;
    char discName[36];
} StateHeader;

/* The label's characters a reader shows (the rest holds the disc record). */
#define STATE_LABEL_SHOWN 47

#define STATE_FLAG_STEPPED 1u  /* saved with XG_CLOCK=step */
#define STATE_FLAG_PORTABLE 2u /* a trailer follows the body (StatePortable): another build converts it */
#define STATE_FLAG_WIDE_FULL 4u /* wide chunks for older readers followed by their exact replacement */
#define STATE_FLAG_EXACT 8u /* the moment of the save follows the thumbnail (the body is the safe point before) */
#define STATE_FLAG_SIGNED 16u /* an XGSIGN section is present in thumbPacked (no silent downgrade) */

/* One string of a trailer's table: the text at addr in the writer's read-only data, to its NUL. */
typedef struct {
    uint64_t addr;
    uint32_t len; /* at most STATE_STRING_MAX */
    uint32_t off; /* its bytes in the table's pool */
} StateString;

#define STATE_STRING_MAX 4096

/* What a slot saved at a safe point carries for another build to load it
 * (docs: canonical states §16): the schema of the build that wrote it, by
 * its hash (the schema itself is filed in the save folder:
 * stateSchemaFilePath), the safe point it was saved at, and the text of the
 * strings in the writer's read-only data that the state's pointers reach,
 * which the converter needs from the writer (stateconvert.h StateStrings). */
typedef struct {
    uint64_t schemaHash;                  /* stateHash of the writer's state_schema.json */
    uint8_t schemaDigest[STATE_MAC_SIZE]; /* BLAKE2b-256 of writer's uncompressed schema JSON (for XGSIGN) */
    int32_t safePoint;                    /* statetypes.c safePointId at the save */
    uint32_t stringCount;
    StateString* strings; /* by address, one per address (statePortableSortStrings) */
    uint8_t* pool;
    size_t poolSize, poolCap;
    uint32_t stringCap;
} StatePortable;

/* Adds a string (its text copied); 0 when out of memory or too long. */
int statePortableString(StatePortable* p, uint64_t addr, const uint8_t* text, size_t len);
/* The strings by address, each address once (the first added kept). */
void statePortableSortStrings(StatePortable* p);
/* StateStrings.at over a sorted table (user: the StatePortable). */
int statePortableStringAt(void* user, uint64_t addr, const uint8_t** text, size_t* len);
void statePortableFree(StatePortable* p);

/* This executable's id: its code and its sections' places (16 bytes). */
const uint8_t* stateBuildId(void);
const char* stateBuildText(void); /* the same in hex, for messages */
/* The app's version as players know it (XG_APP_VERSION: the Android app's versionName,
 * set by its loader; elsewhere the release file's version, release.h), at most 15
 * characters; "" for a development build. States record it, so a state another build
 * refuses can say which version made it. */
const char* stateAppVersion(void);
/* Where this build's image sits against its link addresses (its ELF load
 * bias: 0 for a non-PIE executable; on Windows its base against the preferred
 * one, 0 without ASLR), as states record it (the header's imageBias): tools
 * turn symbol addresses into a state's addresses by it (statecheck.py), and
 * a schema is rebased by it (stateschema.h stateSchemaParseAt). */
uintptr_t stateImageBias(void);
/* This image's identity as a file: its build id at its link addresses, over
 * what loads (ELF: every allocated section and the code; PE: the preferred
 * base, the sections that stay loaded and the code, not the discardable debug
 * sections), which tools/state_schema.py computes from the file the same way
 * and records in a schema ("image"). Neither the load address nor stripping
 * the debug information changes it. NULL (and "" in text) when the image's
 * sections cannot be read. */
const uint8_t* stateImageId(void);
const char* stateImageIdText(void); /* 32 hex digits */
/* Whether [lo, hi), addresses of this process, is in a loaded readable
 * segment (ELF) or section (PE) of this image. */
int stateImageReadable(uint64_t lo, uint64_t hi);
/* The file this image was loaded from ("/proc/self/exe" for the executable,
 * a library's path; Windows: the executable's, UTF-8; NULL where unknown). */
const char* stateImagePath(void);

/* Packs and writes a state atomically (a .tmp file renamed over path).
 * thumb: RGB888 thumbW x thumbH, or NULL. 0 with why on failure. */
int stateFileWrite(const char* path, const StateHeader* h, const uint8_t* thumb, const uint8_t* body, char* why,
                   size_t whySize);
/* The same with a trailer (portable: a sorted table; NULL writes none). The
 * header's STATE_FLAG_PORTABLE says which, whatever h->flags holds. */
int stateFileWritePortable(const char* path, const StateHeader* h, const uint8_t* thumb, const uint8_t* body,
                           const StatePortable* portable, char* why, size_t whySize);
/* The same for a slot saved between safe points: the file's state (h, body, portable) is the
 * last safe point's, and exact, exactBody the moment of the save, kept for this build (NULL:
 * none). The header's STATE_FLAG_EXACT says which. */
int stateFileWriteExact(const char* path, const StateHeader* h, const uint8_t* thumb, const uint8_t* body,
                        const StatePortable* portable, const StateHeader* exact, const uint8_t* exactBody, char* why,
                        size_t whySize);
/* Short, path-free diagnostics shared by the slot, its lock and its schema.
 * Keep these in why across cleanup. The game translates them in stateslots.c. */
#define STATE_NO_SPACE "cannot write (no space left)"
#define STATE_NO_ACCESS "cannot write (access denied)"
#define STATE_READ_ONLY "cannot write (read-only drive)"
#define STATE_IN_USE "cannot write (file in use)"
#define STATE_PATH_LONG "the save path is too long"
const char* stateWriteProblem(int error); /* NULL for an unclassified errno */

/* The slot worker needs the actual packed header for its description,
 * and can give up a write while waiting for the disk at quit. */
typedef struct {
    uint8_t header[256];
    int (*cancelled)(void);
} StateSlotWrite;
int stateFileWriteSlot(const char* path, const StateHeader* h, const uint8_t* thumb, const uint8_t* body,
                       const StatePortable* portable, const StateHeader* exact, const uint8_t* exactBody,
                       StateSlotWrite* slot, char* why, size_t whySize);
/* Writes a scrubbed, self-contained shared save state with embedded packed "XGSCHEMA" inside XGSIGN
 * (n > 0), no XGEXACT, no XGMAC, zeroed dumpFrames, and preserved writer imageBias. Requires a
 * persistent installation key (stateDevicePublicKey). 0 with why on failure. */
int stateFileWriteShared(const char* path, const StateHeader* h, const uint8_t* thumb, const uint8_t* body,
                         const StatePortable* portable, const uint8_t* packedSchema, size_t packedSchemaLen,
                         char* why, size_t whySize);
/* Writes raw bytes atomically through the same flushed staging file as a save. */
int stateFileWriteRawBytes(const char* path, const uint8_t* data, size_t size, char* why, size_t whySize);
/* Scrubs host-private data from a stored body for cross-device export: empties mem.stack, zeroes
 * mem.stack.sp/low/guard and cardimage.hash, and invokes scrubModule(ctx, secName, bytes, len) on
 * every mem.<module>.data/.bss chunk so schema ST_SCRATCH ranges are zeroed too. 0 with why. */
int stateFileScrubBody(const uint8_t* body, size_t bodySize,
                       void (*scrubModule)(void* ctx, const char* secName, uint8_t* data, size_t len), void* ctx,
                       uint8_t** outBody, size_t* outSize, char* why, size_t whySize);
/* A state file read whole, for a load: what is checked is what is loaded (one read). The header
 * of its state, the moment of the save when it holds one, whether it carries this installation's
 * MAC (trusted: the raw path is open to it), and its XGSIGN verification status. */
typedef struct {
    uint8_t* bytes;
    size_t size;
    StateHeader header; /* the file's state (the safe point's, for a slot saved between them) */
    int hasExact;       /* the moment of the save is there (STATE_FLAG_EXACT) */
    StateHeader exact;
    int trusted;        /* valid own XGMAC */
    int hasMac;         /* XGMAC section present (whether ours or another installation's) */
    int signStatus;     /* StateSignStatus */
    int signMalformed;  /* STATE_FLAG_SIGNED with missing/malformed/wrong-version XGSIGN */
    uint32_t signKind;  /* StateDeviceKind (unknown > 7 mapped to STATE_DEVICE_OTHER) */
    uint8_t signPk[STATE_PK_SIZE];
    uint8_t schemaDigest[STATE_MAC_SIZE];
    size_t signSchemaLen; /* > 0 iff an embedded packed schema is inside XGSIGN */
    uint8_t rawDigest[STATE_MAC_SIZE]; /* BLAKE2b-256 of exact raw file bytes */
    struct StateFileImageParts* parts;
} StateFileImage;
/* 0 with why ("there is no such file" for ENOENT, "the file cannot be read" for
 * other open failures, "it is no save state of this format", ...). The body and
 * trailer readers that take a path report the same open failures. */
int stateFileImageRead(const char* path, StateFileImage* f, char* why, size_t whySize);
/* Same as stateFileImageRead, allowing a symlink at path (still blocking FIFOs and devices):
 * ONLY for explicit CLI --state FILE. */
int stateFileImageReadFollow(const char* path, StateFileImage* f, char* why, size_t whySize);
/* Parses and verifies an already-loaded byte buffer (copies bytes into f->bytes so stateFileImageFree works). */
int stateFileImageReadMemory(const uint8_t* data, size_t size, StateFileImage* f, char* why, size_t whySize);
/* Whether the header's tp/bp bounds (and portable trailer presence) fit within f->size. */
int stateFileImageBoundsOk(const StateFileImage* f);
/* Unpacks the thumbnail from an already-read StateFileImage (refuses damaged/invalid XGSIGN;
 * caps untrusted thumbnails to STATE_THUMB_W x STATE_THUMB_H). 1 if unpacked (*thumb malloc'd), 0 otherwise. */
int stateFileImageThumb(const StateFileImage* f, uint8_t** thumb);
/* Unpacks and verifies the embedded "XGSCHEMA" inside XGSIGN against f->schemaDigest.
 * packedOut/packedLenOut (optional) point into f->bytes. 0 with why. */
int stateFileImageEmbeddedSchema(const StateFileImage* f, uint8_t** json, size_t* n, const uint8_t** packedOut,
                                 size_t* packedLenOut, char* why, size_t whySize);
/* Whether a validly signed foreign StateFileImage is already a clean shared file (n > 0, no XGEXACT,
 * no XGMAC, empty mem.stack, zero stack.sp/low/guard) safe to forward verbatim. */
int stateFileIsCleanShared(const StateFileImage* f);
/* The body of its state (exact 0) or of the moment (exact 1), as stateFileRead gives it. */
int stateFileImageBody(const StateFileImage* f, int exact, StateHeader* h, uint8_t** body, char* why,
                       size_t whySize);
/* Its state's body as the file holds it, as stateFileReadStored gives it. */
int stateFileImageStored(const StateFileImage* f, StateHeader* h, uint8_t** body, char* why, size_t whySize);
/* Its trailer, as stateFileReadPortable gives it. */
int stateFileImagePortable(const StateFileImage* f, StatePortable* out, char* why, size_t whySize);
/* Its trailer's fixed header alone (schemaHash and safePoint, without unpacking its strings). */
int stateFileImagePortableHeader(const StateFileImage* f, uint64_t* schemaHash, int32_t* safePoint, char* why,
                                 size_t whySize);
void stateFileImageFree(StateFileImage* f);
/* Whether the file at path carries this installation's MAC (it is read whole). */
int stateFileTrusted(const char* path);
/* The folder holding path made durable after a rename in it (POSIX: fsync; Windows: nothing). */
void stateFileSyncFolder(const char* path);
/* BLAKE2b-256 of n bytes, unkeyed: a schema's identity that cannot be forged (stateportable.c). */
void stateDigest(const uint8_t* data, size_t n, uint8_t out[STATE_MAC_SIZE]);

/* This device's kind (StateDeviceKind) and Ed25519 public key (1 when this installation has a
 * persistent signing key, 0 when ephemeral or XG_SETTINGS=none without XG_STATE_KEY). */
uint32_t stateDeviceKind(void);
int stateDevicePublicKey(uint8_t pk[STATE_PK_SIZE]);
/* Non-security 8-hex display ID (first 4 bytes of pk, lowercase) for the Accepted devices page. */
void stateDeviceIdHex(const uint8_t pk[STATE_PK_SIZE], char out[9]);
/* Strict RFC 8032 Ed25519 checks: canonical point encoding, non-small-order public key, s < L. */
int stateEd25519PublicKeyValid(const uint8_t pk[STATE_PK_SIZE]);
int stateEd25519Verify(const uint8_t sig[STATE_SIG_SIZE], const uint8_t pk[STATE_PK_SIZE], const uint8_t* msg,
                       size_t len);

/* Accepted devices store (<settings-dir>/devices, MAC-authenticated under state.key, fail-closed). */
int stateDevicesLoad(StateDeviceEntry* out, int max, int* countOut, int* corruptOut);
int stateDevicesHas(const uint8_t pk[STATE_PK_SIZE]);
int stateDevicesAdd(const uint8_t pk[STATE_PK_SIZE], uint32_t kind, const char* version);
int stateDevicesRemove(const uint8_t pk[STATE_PK_SIZE]);

/* For verified signatures only. Includes this installation's own signer. */
int stateSignerAccepted(const uint8_t pk[STATE_PK_SIZE]);
/* Explicit approval to convert these exact unsigned bytes on this installation. */
int stateAcceptedFile(const uint8_t digest[STATE_MAC_SIZE]);
int stateRememberFile(const uint8_t digest[STATE_MAC_SIZE]);

/* Single-use, 60 s expiring, MAC-authenticated engine-restart handoff (<settings-dir>/pending-load.bin). */
int statePendingWrite(uint32_t targetEngine, uint32_t slot, const char* path,
                      const uint8_t fileDigest[STATE_MAC_SIZE], char* why, size_t whySize);
int statePendingConsume(StatePendingLoad* out);
void statePendingClear(void);

/* The moment a slot was saved at, when its file holds one (STATE_FLAG_EXACT): its header
 * alone, or the whole state as stateFileRead gives one. 0 (with why) when it has none or it
 * is damaged. */
int stateFileReadExactHeader(const char* path, StateHeader* exact);
int stateFileReadExact(const char* path, StateHeader* exact, uint8_t** body, char* why, size_t whySize);
/* A state's trailer, sorted, into *out (statePortableFree); 0 with why when
 * the file has none (no STATE_FLAG_PORTABLE) or it is damaged. */
int stateFileReadPortable(const char* path, StatePortable* out, char* why, size_t whySize);
/* The trailer's fixed header alone (schemaHash and safePoint, without unpacking its strings);
 * 0 with why when the file has none or its header is damaged. */
int stateFileReadPortableHeader(const char* path, uint64_t* schemaHash, int32_t* safePoint, char* why,
                                size_t whySize);
/* Reads a state's header (and its thumbnail, malloc'd, when thumb is not
 * NULL); 0 if it is no state file. */
int stateFileReadHeader(const char* path, StateHeader* h, uint8_t** thumb);
/* Reads a whole state and checks the on-disk body against its hash. The body
 * is malloc'd, using the full wide snapshot when present. h->bodySize and
 * bodyHash describe the returned bytes. 0 with why on failure. */
int stateFileRead(const char* path, StateHeader* h, uint8_t** body, char* why, size_t whySize);

/* The same with the body as the file holds it (a wide snapshot's older chunks left in, the
 * header's size and hash the file's): what a save writes again as it was. */
int stateFileReadStored(const char* path, StateHeader* h, uint8_t** body, char* why, size_t whySize);
/* Checks that a state file's stored body unpacks cleanly and matches its header hash,
 * streaming one block at a time (at most 2 * STATE_PACK_BLOCK bytes allocated). 0 with why. */
int stateFileCheckStored(const char* path, char* why, size_t whySize);

/* The slots' folder (XG_STATE_DIR, else beside settings.ini: states/<US|JP>),
 * created on first use; NULL with XG_SETTINGS=none and no XG_STATE_DIR. NULL
 * too, with the reason on stderr once and no folder made, when XG_STATE_DIR,
 * the settings file's path or the folder beside it is longer than 1099 bytes:
 * a path is never cut, as that names another folder. */
const char* stateDir(void);
/* A slot's file: slot<n>.xgs, undo.xgs (STATE_UNDO). (stateslots.c keeps the state a
 * save replaced beside them: slot<n>.replaced.xgs.) 0 without a slots' folder, or when the name
 * does not fit out's size (out is then not to be used). On failure, errno is
 * ENAMETOOLONG for an overlong folder or file path and ENOENT without a folder. */
int stateSlotPath(int slot, char* out, size_t size);

/* The schemas portable slots were saved with, one per build, filed in the
 * slots' folder: schemas/<hash, 16 hex digits>.xgschema, "XGSCHEMA", u64 the
 * JSON's size, the JSON packed (statecodec.h): stateschema.h's
 * stateSchemaLoad reads it too. 0 without a slots' folder, or when the name
 * does not fit out's size (out is then not to be used). */
int stateSchemaFilePath(uint64_t hash, char* out, size_t size);
/* Path for a foreign schema keyed by its full 64-hex BLAKE2b-256 digest: schemas/<digest>.xgschema. */
int stateSchemaFilePathDigest(const uint8_t digest[STATE_MAC_SIZE], char* out, size_t size);
#define STATE_SCHEMA_MOST (1u << 26) /* the longest JSON of a schema (json.h JSON_MAX_TEXT) */
/* Packs schema JSON into a malloc'd "XGSCHEMA" blob ("XGSCHEMA" + u64 rawSize + statePack(json)). */
int stateSchemaPack(const uint8_t* json, size_t n, uint8_t** out, size_t* outLen);
/* Writes it atomically (a .tmp flushed and renamed over path, the folder made), with this
 * installation's MAC beside it (<path>.mac: older builds read the schema file as before). 0 with
 * why, a path longer than 1099 bytes included. */
int stateSchemaFileWrite(const char* path, const uint8_t* json, size_t n, char* why, size_t whySize);
/* Writes an already-packed foreign "XGSCHEMA" blob atomically without a .mac file and without
 * overwriting an existing file at path. 1 if written or already present, 0 on error. */
int stateSchemaFileWriteForeign(const char* path, const uint8_t* packed, size_t packedLen, char* why, size_t whySize);
/* Its JSON back (malloc'd, NUL after it); 0 with why when absent or damaged. trusted (may be NULL):
 * whether this installation's MAC beside it is valid (the installation filed it). */
int stateSchemaFileRead(const char* path, uint8_t** json, size_t* n, char* why, size_t whySize);
int stateSchemaFileReadTrusted(const char* path, uint8_t** json, size_t* n, int* trusted, char* why, size_t whySize);

#ifdef __cplusplus
}
#endif

#endif /* PORT_SYSTEM_STATEFILE_H */
