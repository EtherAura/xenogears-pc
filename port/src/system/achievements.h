#ifndef PORT_SYSTEM_ACHIEVEMENTS_H
#define PORT_SYSTEM_ACHIEVEMENTS_H

/*
 * Achievements client (casual mode only; port/src/system/achievements.c).
 *
 * Wraps the vendored rcheevos client (port/third_party/rcheevos) on top of
 * the shared HTTPS transport (system/http.h) and PS1 address translation
 * (system/retailmem.h):
 *
 *   - Casual mode only: hardcore is disabled immediately on client creation
 *     and never enabled. Background memory reads are disabled so memory is
 *     read only on the game thread inside achievementsVBlank.
 *   - US discs only, and only when the build has its state schema
 *     (retailMemReady) and HTTPS transport (httpReady).
 *   - Never started in headless, development-start, replay or XG_SETTINGS=none
 *     runs, so automated runs never reach any external server.
 *   - Standing still: during extra modes (Battle arena, versus, minigames,
 *     boss gauntlet, cutscene replays), gallery scene starts and online play,
 *     runtime progress is snapshotted on entry, rc_client_idle runs instead of
 *     rc_client_do_frame, and progress is restored on return.
 *   - Dedicated background HTTP worker thread: completed responses are queued
 *     back to the game thread and delivered in achievementsVBlank /
 *     achievementsIdle / achievementsPoll. Shutdown cancels any in-flight
 *     request and joins the worker promptly.
 *   - Never logs URLs, POST bodies, passwords or tokens.
 *
 * All public functions must be called on the game thread.
 */

#include <stddef.h>
#include <stdint.h>

#include "env.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    ACHIEVEMENTS_OK = 0,
    ACHIEVEMENTS_ERR_NOT_READY,
    ACHIEVEMENTS_ERR_INVALID_CREDS,
    ACHIEVEMENTS_ERR_EXPIRED_TOKEN,
    ACHIEVEMENTS_ERR_ACCESS_DENIED,
    ACHIEVEMENTS_ERR_NO_GAME,
    ACHIEVEMENTS_ERR_OFFLINE,
    ACHIEVEMENTS_ERR_OTHER
} AchievementsResult;

typedef void (*AchievementsCallback)(AchievementsResult result, int rawCode, const char* message, void* user);

typedef enum {
    ACHIEVEMENTS_EVENT_UNLOCKED = 1,
    ACHIEVEMENTS_EVENT_GAME_COMPLETED,
    ACHIEVEMENTS_EVENT_CHALLENGE_SHOW,
    ACHIEVEMENTS_EVENT_CHALLENGE_HIDE,
    ACHIEVEMENTS_EVENT_PROGRESS_SHOW,
    ACHIEVEMENTS_EVENT_PROGRESS_UPDATE,
    ACHIEVEMENTS_EVENT_PROGRESS_HIDE,
    ACHIEVEMENTS_EVENT_DISCONNECTED,
    ACHIEVEMENTS_EVENT_RECONNECTED,
    ACHIEVEMENTS_EVENT_SERVER_ERROR,
    ACHIEVEMENTS_EVENT_NOTICE
} AchievementsEventType;

typedef struct {
    AchievementsEventType type;
    uint32_t id;
    uint32_t points;
    const char* title;
    const char* description;
    const char* badgeName;
    const char* badgeUrl;
    const char* progress;
    float progressPercent;
    const char* errorMessage;
    int errorCode;
} AchievementsEvent;

typedef void (*AchievementsEventFn)(const AchievementsEvent* event, void* user);

typedef struct {
    char username[128];
    char displayName[128];
    char token[128];
    uint32_t scoreCasual;
    uint32_t scoreHardcore;
} AchievementsUser;

typedef struct {
    uint32_t coreTotal;
    uint32_t unlocked;
    uint32_t unsupported;
    uint32_t pointsTotal;
    uint32_t pointsUnlocked;
    int gameLoaded;
    uint32_t gameId;
    char gameTitle[160];
    char discHash[33];
} AchievementsSummary;

typedef enum {
    ACHIEVEMENTS_BUCKET_LOCKED = 1,
    ACHIEVEMENTS_BUCKET_UNLOCKED = 2,
    ACHIEVEMENTS_BUCKET_UNSUPPORTED = 3,
    ACHIEVEMENTS_BUCKET_RECENT = 5,
    ACHIEVEMENTS_BUCKET_CHALLENGE = 6,
    ACHIEVEMENTS_BUCKET_ALMOST = 7,
    ACHIEVEMENTS_BUCKET_UNSYNCED = 8,
    ACHIEVEMENTS_BUCKET_NOTICE = 9 /* service message, excluded from the game summary */
} AchievementsBucket;

typedef struct {
    uint32_t id;
    uint32_t points;
    uint8_t state;
    uint8_t bucket;
    uint8_t type;
    uint8_t unlocked;
    int64_t unlockTime;
    float measuredPercent;
    char measuredProgress[24];
    char title[128];
    char description[256];
    char badgeName[16];
    char badgeUrl[256];
    char badgeLockedUrl[256];
} AchievementsEntry;

typedef enum {
    ACHIEVEMENTS_UNAVAIL_NONE = 0,
    ACHIEVEMENTS_UNAVAIL_JP_DISC,
    ACHIEVEMENTS_UNAVAIL_NO_SCHEMA,
    ACHIEVEMENTS_UNAVAIL_NO_HTTP,
    ACHIEVEMENTS_UNAVAIL_AUTOMATED
} AchievementsUnavailable;

typedef enum {
    ACHIEVEMENTS_STATUS_IDLE = 0,
    ACHIEVEMENTS_STATUS_SIGNING_IN,
    ACHIEVEMENTS_STATUS_LOADING_GAME,
    ACHIEVEMENTS_STATUS_READY,
    ACHIEVEMENTS_STATUS_ERROR
} AchievementsStatusKind;

/* Saving the key can fail independently of signing in and loading the game. */
typedef enum {
    ACHIEVEMENTS_KEY_OK = 0,
    ACHIEVEMENTS_KEY_REMOVE_FAILED,
    ACHIEVEMENTS_KEY_SAVE_FAILED
} AchievementsKeyStatus;

typedef struct {
    AchievementsStatusKind kind;
    AchievementsResult lastError;
    AchievementsKeyStatus keyStatus;
    int signedIn;
    int gameLoaded;
    int hasSavedToken;
    int inSetup;
    int pendingUnlocks;
    char username[128];
} AchievementsStatus;

/* ---- Lifecycle and availability ---- */

AchievementsUnavailable achievementsAvailability(char* detail, size_t detailSize);
int achievementsAvailable(char* why, size_t whySize);
int achievementsInit(char* why, size_t whySize);
void achievementsShutdown(void);

int achievementsSetting(void);
void achievementsSetSetting(int mode);
/* During setup the account can sign in before there is a disc. Startup
 * finishes setup with the chosen disc mounted in the selected engine. */
void achievementsBeginSetup(void);
void achievementsStartup(void);
void achievementsStatus(AchievementsStatus* out);
int achievementsSignIn(const char* username, const char* password);
void achievementsSignOut(void);

/* Dedicated mode-0600 token file (achievements.key; stores username + token only, never password). */
int achievementsTokenExists(void);
int achievementsTokenLoad(char* username, size_t usernameSize, char* token, size_t tokenSize);
int achievementsTokenSave(const char* username, const char* token);
int achievementsTokenDelete(void); /* Success includes an already absent key. */

int achievementsActive(void);
int achievementsStandingStill(void);
const char* achievementsUserAgent(void);
uint32_t achievementsRefusedCount(void);

void achievementsSetEventHandler(AchievementsEventFn fn, void* user);

/* ---- Account ---- */

int achievementsLoginPassword(const char* username, const char* password, AchievementsCallback cb, void* user);
int achievementsLoginToken(const char* username, const char* token, AchievementsCallback cb, void* user);
void achievementsLogout(void);
int achievementsSignedIn(void);
int achievementsUserInfo(AchievementsUser* out);

/* ---- Game and disc media ---- */

int achievementsLoadGame(const char* hash, AchievementsCallback cb, void* user);
void achievementsUnloadGame(void);
int achievementsChangeMedia(const char* hash, AchievementsCallback cb, void* user);
void achievementsDiscChanged(void);
int achievementsSummary(AchievementsSummary* out);

int achievementsList(AchievementsEntry** out);
void achievementsFreeList(AchievementsEntry* list);

/* ---- Frame, idle, reset and progress ---- */

void achievementsVBlank(uint32_t ended);
void achievementsIdle(void);
void achievementsPoll(void);
void achievementsReset(void);

size_t achievementsProgressSize(void);
int achievementsSaveProgress(uint8_t* out, size_t size);
int achievementsRestoreProgress(const uint8_t* data, size_t size);

/* Save-state, rewind, and battle-retry integration (savestate.h, gameplay.c). */
struct XgState;
void achievementsStateIo(struct XgState* s);
void achievementsStateLoaded(void);
void achievementsBattleCheckpoint(int enabled);
void achievementsBattleRetry(void);

/* Offline unsent-unlock queue (persisted atomically to achievements-pending.txt,
 * never storing passwords or tokens; replayed within 14 days on next sign-in). */
int achievementsPendingCount(void);
void achievementsFlushPending(void);

/* Badge picture cache (<dataDir>/achievements-badges/<key>.png):
 * Keys must consist strictly of [A-Za-z0-9_-] (length 1..64); any other
 * name (including path separators or '..') is rejected. Downloads run
 * asynchronously off the game thread with redirects disabled, a 256 KB
 * size cap, and clean cancellation on achievementsShutdown. */
typedef enum {
    ACHIEVEMENTS_BADGE_NONE = 0,
    ACHIEVEMENTS_BADGE_PENDING,
    ACHIEVEMENTS_BADGE_READY,
    ACHIEVEMENTS_BADGE_FAILED
} AchievementsBadgeState;

int achievementsBadgeKeyValid(const char* key);
AchievementsBadgeState achievementsBadgeFetch(const char* key, const char* url, uint8_t** outPng, size_t* outSize);
void achievementsBadgeMarkFailed(const char* key);

/* ---- Local test harness hooks (XG_TEST_HOOKS only; absent from XG_DIST) ---- */

#if XG_TEST_HOOKS
typedef uint32_t (*AchievementsReadFn)(uint32_t ps1Address, uint8_t* out, uint32_t n);
int achievementsInitForTest(const char* localHost, AchievementsReadFn readFn, char* why, size_t whySize);
void achievementsSetStandingStillForTest(int overrideMode);
void achievementsSetDiscHashForTest(const char* hash);
int achievementsHardcoreEnabledForTest(void);
void achievementsSetDataDirForTest(const char* dir);
void achievementsSetTokenReadOnlyForTest(int readOnly);
void achievementsSetFileFailuresForTest(int failRead, int failWrite);
/* Install or clear with the client stopped. The local test client's worker
 * calls this for API requests. Return static JSON, or NULL to simulate an outage. */
typedef const char* (*AchievementsReplyFn)(const char* postData);
void achievementsSetReplyForTest(AchievementsReplyFn reply);
#endif

#ifdef __cplusplus
}
#endif

#endif /* PORT_SYSTEM_ACHIEVEMENTS_H */
