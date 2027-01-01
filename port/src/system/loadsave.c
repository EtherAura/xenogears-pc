/* One boot from a memory card, using the same restore as Continue. */
#include "loadsave.h"

#include <stdio.h>
#include <string.h>

#include "card/card.h"
#include "card/savecheck.h"
#include "cd/cd.h"
#include "env.h"
#include "gpu/gpu.h"
#include "l10n.h"
#include "netplay.h"
#include "pc_gameplay.h"
#include "savestate_internal.h"
#include "start.h"
#include "stateimage.h"

void softReboot(void); /* main/kernel.c */

static struct {
    uint8_t block[CARD_BLOCK];
    enum { EMPTY, WAITING, READY, USED } phase;
    int disc, mode;
} boot;

/* Read the actual block, since the list can predate a card change. The
 * record check bounds variable 82 to 0 or 1, including its high byte. */
static int saveDisc(const uint8_t* block) {
    return 1 + block[CARD_SAVE_AT(offsetof(GameState, m1930_fieldVarsBackup[82]))];
}

static const uint8_t* checkedBlock(const CardGameSave* save, const char** why) {
    if (save && save->region != cardGameRegion()) {
        *why = N_("This save is of the other region's game.");
        return NULL;
    }
    const uint8_t* block = cardGameSaveBlock(save);
    CardSaveTables tables;
    if (block) cardSaveGameTables(&tables);
    if (!block || !cardSaveCheck(block, &tables, NULL)) {
        *why = N_("This save is damaged.");
        return NULL;
    }
    int disc = saveDisc(block);
    if (!discAvailable(disc)) {
        *why = disc == 1 ? N_("Disc 1 is not set up.") : N_("Disc 2 is not set up.");
        return NULL;
    }
    return block;
}

int loadSaveCan(const CardGameSave* save, const char** why) {
    const char* reason = NULL;
    int ok = stateRestartAvailable(&reason) && checkedBlock(save, &reason);
    if (why) *why = reason;
    return ok;
}

static int copySave(const CardGameSave* save, const char** why) {
    const uint8_t* block = checkedBlock(save, why);
    if (!block) return 0;
    memcpy(boot.block, block, sizeof boot.block);
    boot.phase = WAITING;
    return 1;
}

int loadSaveRequest(const CardGameSave* save) {
    const char* why;
    if (!stateRestartAvailable(&why) || !copySave(save, &why)) return 0;
    stateRequestRestart(STATE_KEEP_UNDO, softReboot);
    return 1;
}

/* A title need not have a No. (Japanese saves can show the play time).
 * Only an explicit b selects by first block, the same key as the card menu. */
static int envStart(int card, int number, int byBlock, int running) {
    static CardGameSave saves[2 * (CARD_BLOCKS - 1)];
    cardImagesInit();
    int count = cardGameSaves(saves, (int)(sizeof saves / sizeof saves[0]), cardGameRegion());
    for (int i = 0; i < count; i++) {
        const CardGameSave* save = &saves[i];
        if (save->card != card - 1 || (byBlock ? save->block : save->number) != number) continue;
        const char* why = NULL;
        if (running) {
            if (loadSaveRequest(save)) return 1;
            loadSaveCan(save, &why); /* explain a refusal */
        } else if (copySave(save, &why)) {
            return 1;
        }
        fprintf(stderr, "XG_LOAD_SAVE: %s\n", why ? why : "the save changed");
        return 0;
    }
    fprintf(stderr, "XG_LOAD_SAVE: no save %s%02d of this game on card %d\n",
            byBlock ? "at block " : "No.", number, card);
    return 0;
}

static int decimal(const char** text, uint32_t* out) {
    const char* s = *text;
    uint32_t value = 0;
    if (*s < '0' || *s > '9') return 0;
    do {
        unsigned digit = *s++ - '0';
        if (value > (UINT32_MAX - digit) / 10) return 0;
        value = value * 10 + digit;
    } while (*s >= '0' && *s <= '9');
    *text = s;
    *out = value;
    return 1;
}

static struct {
    uint32_t at;
    int card, number, byBlock;
} timed;

int loadSaveEnv(void) {
    const char* s = envText("XG_LOAD_SAVE");
    if (!s) return 0;
    uint32_t at = 0, card, number;
    int later = strchr(s, ':') != NULL;
    int valid = (!later || (decimal(&s, &at) && *s++ == ':')) &&
                decimal(&s, &card) && card >= 1 && card <= 2 && *s++ == '.';
    int byBlock = valid && *s == 'b';
    if (byBlock) s++;
    if (!valid || !decimal(&s, &number) || !number || number > INT_MAX || *s ||
        (byBlock && number >= CARD_BLOCKS)) {
        fprintf(stderr, "XG_LOAD_SAVE: expected [<vblank>:]<card>.<number> (card 1 or 2, positive save number or b1 to b15)\n");
        return 0;
    }
    if (later) {
        timed.at = at;
        timed.card = card;
        timed.number = number;
        timed.byBlock = byBlock;
        return 0;
    }
    int waiting = portStartWaiting();
    if (waiting || netplayBusy()) {
        fprintf(stderr, "XG_LOAD_SAVE: %s\n", waiting ? PORT_START_WAITING : "Not in an online session's window.");
        return 0;
    }
    return envStart(card, number, byBlock, 0);
}

void loadSaveVBlank(uint32_t vblank) {
    if (!timed.card || vblank < timed.at) return;
    int card = timed.card;
    timed.card = 0; /* A refusal or a restart that winds the clock back is final. */
    envStart(card, timed.number, timed.byBlock, 1);
}

int loadSavePending(void) {
    return boot.phase == WAITING || boot.phase == READY;
}

void loadSaveCancel(void) {
    boot.phase = EMPTY;
}

void loadSavePrepare(void) {
    if (boot.phase != WAITING) {
        loadSaveCancel();
        return;
    }
    boot.disc = saveDisc(boot.block);
    if (cdBootDiscNumber() != boot.disc && !cdSwapForReset()) {
        boot.disc = 0; /* The image went away. Enter the title on the mounted disc. */
    }
    cdBootTablesReload();
    u16 field;
    memcpy(&field, boot.block + CARD_SAVE_AT(offsetof(GameState, m231A_fieldID)), sizeof field);
    boot.mode = boot.disc && (field & 0x3FFF) >= 0x400 ? 3 : 1;
    boot.phase = READY;
}

int loadSaveBootMode(void) {
    return boot.phase == READY || boot.phase == USED ? boot.mode : -1;
}

int loadSaveStartState(void) {
    /* The player can ask while an earlier kernel is still booting. Leave
     * that request for the reset that puts its disc in the drive. */
    if (boot.phase != READY) return 0;
    if (!boot.disc || cdBootDiscNumber() != boot.disc || !pcLoadSaveState(boot.block)) {
        gameState.m231A_fieldID = 490;
        boot.mode = 1;
        presentNotice(N_("Could not load this save"));
    }
    boot.phase = USED;
    return 1;
}
