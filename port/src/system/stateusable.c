/*
 * Save states: whether one loads here (savestate_internal.h stateUsable), as it
 * is, converted from another build's (stateportable.h) or not at all, and why.
 * A load asks (savestate.c serveLoad) and so do the slots shown (stateslots.c).
 */

#include <stdio.h>
#include <string.h>

#include "../cd/cd.h"
#include "../cd/verify.h"
#include "engine.h"
#include "l10n.h" /* N_: the refusals (gpu.h presentNoticeWhy) */
#include "release.h"
#include "savestate_internal.h"
#include "statefile.h"
#include "stateportable.h"

#ifdef VERSION_JP
#define REGION "JP"
#else
#define REGION "US"
#endif

/* Whether the image for `disc` can be put in (the one in the drive, or the
 * other configured one). */
static int discAvailable(int disc) {
    if (cdBootDiscNumber() == disc) {
        return 1;
    }
    const char* other = cdSwapPath(1);
    CdImageInfo info;
    char why[300];
    return other != NULL && other[0] != '\0' && cdVerifyImage(other, &info, why, sizeof why) && info.disc == disc &&
           strcmp(info.region, REGION) == 0;
}

int stateThisVersions(const StateHeader* h) {
    return h->appVersion[0] != '\0' && strcmp(h->appVersion, stateAppVersion()) == 0;
}

static const char* refusal; /* stateUsableRefusal */
static int otherVersionOnly; /* stateUsableOtherVersionOnly */

const char* stateUsableRefusal(void) {
    return refusal != NULL ? refusal : N_("This version cannot convert it");
}

int stateUsableOtherVersionOnly(void) {
    return otherVersionOnly;
}

const char* stateUnreadable(const char* why) {
    return strcmp(why, "out of memory") == 0 ? N_("Out of memory") : N_("The file is damaged");
}

/* A state that does not load as it is: LOADS_CONVERTED, or LOADS_NOT with why. */
static int conversion(const StateHeader* h, const StateFileImage* file, const char* path, char* why, size_t size) {
    if (statePortableCanLoad(h, file, path, why, size)) {
        return LOADS_CONVERTED;
    }
    if (h->flags & STATE_FLAG_PORTABLE) {
        char err[100];
        int ok = file != NULL ? stateFileImagePortableHeader(file, NULL, NULL, err, sizeof err)
                              : stateFileReadPortableHeader(path, NULL, NULL, err, sizeof err);
        if (!ok) {
            refusal = stateUnreadable(err); /* (its trailer damaged: no version converts it) */
        }
    }
    return LOADS_NOT;
}

int stateUsableForOtherEngine(const StateHeader* h) {
    if (strcmp(h->region, REGION) != 0 || !discAvailable((int)h->disc)) {
        return 0;
    }
    if (h->discId != 0) {
        uint64_t here = stateDiscIdentity(cdBootDiscNumber() == (int)h->disc ? NULL : cdSwapPath(1));
        if (here != 0 && here != h->discId) {
            return 0;
        }
    }
    return (h->flags & STATE_FLAG_PORTABLE) != 0;
}

int stateUsableHeaderOnly(const StateHeader* h, char* why, size_t size) {
    refusal = NULL;
    otherVersionOnly = 0;
    if (h->engine != (uint32_t)engineThis()) {
        snprintf(why, size, "saved by the %s engine: load it there (F1 > System > Engine)",
                 engineTitle((int)h->engine));
        refusal = N_("Saved by the other engine");
        return LOADS_NOT;
    }
    if (strcmp(h->region, REGION) != 0) {
        snprintf(why, size, "a %s state: this is the %s build", h->region, REGION);
        refusal = strcmp(h->region, "JP") == 0 ? N_("Saved by the Japanese version") : N_("Saved by the US version");
        return LOADS_NOT;
    }
    if (!discAvailable((int)h->disc)) {
        snprintf(why, size, "it is on Disc %u: choose that disc's image in F1 > System", h->disc);
        refusal = N_("It needs the other disc");
        return LOADS_NOT;
    }
    if (h->discId != 0) {
        uint64_t here = stateDiscIdentity(cdBootDiscNumber() == (int)h->disc ? NULL : cdSwapPath(1));
        if (here != 0 && here != h->discId) {
            snprintf(why, size, "it was made on another disc image: start the game from that one to load it");
            refusal = N_("Made on another disc image");
            return LOADS_NOT;
        }
    }
    if (!(h->flags & STATE_FLAG_PORTABLE)) {
        if (memcmp(h->buildId, stateBuildId(), 16) == 0) {
            snprintf(why, size, "it was not saved by this installation, and it cannot be converted: it was saved "
                     "during a movie, a prompt or a card access");
        } else if (h->appVersion[0] != '\0' && releaseVersionValid(h->appVersion)) {
            snprintf(why, size, "saved by version %s, which this one cannot read: it was saved during a movie, a "
                     "prompt or a card access, or by a build that cannot convert", h->appVersion);
        } else {
            snprintf(why, size, "saved by another build of the port, which this one cannot read: it was saved during "
                     "a movie, a prompt or a card access, or by a build that cannot convert");
        }
        return LOADS_NOT;
    }
    return LOADS_CONVERTED;
}

int stateUsableImage(const StateHeader* h, const uint8_t* body, const StateFileImage* file, const char* path,
                     int trusted, char* why, size_t size) {
    refusal = NULL;
    otherVersionOnly = 0;
    if (file != NULL && (file->signMalformed || file->signStatus == STATE_SIGN_INVALID)) {
        snprintf(why, size, "This save state is damaged or was changed after it was saved, and cannot be loaded.");
        refusal = N_("The file is damaged");
        return LOADS_NOT;
    }
    if (h->engine != (uint32_t)engineThis()) {
        snprintf(why, size, "saved by the %s engine: load it there (F1 > System > Engine and updates)",
                 engineTitle((int)h->engine));
        refusal = N_("Saved by the other engine");
        return LOADS_NOT;
    }
    if (strcmp(h->region, REGION) != 0) {
        snprintf(why, size, "a %s state: this is the %s build", h->region, REGION);
        refusal = strcmp(h->region, "JP") == 0 ? N_("Saved by the Japanese version") : N_("Saved by the US version");
        return LOADS_NOT;
    }
    if (!discAvailable((int)h->disc)) {
        snprintf(why, size, "it is on Disc %u: choose that disc's image in F1 > System", h->disc);
        refusal = N_("It needs the other disc");
        return LOADS_NOT;
    }
    /* Made on another disc image (a mod's, or the release's while a mod plays): its modules' data and its files
     * are another game's: refused, naming it. States from before the record load as before. */
    if (h->discId != 0) {
        uint64_t here = stateDiscIdentity(cdBootDiscNumber() == (int)h->disc ? NULL : cdSwapPath(1));
        if (here != 0 && here != h->discId) {
            snprintf(why, size, "it was made on another disc image (%s): start the game from that one to load it",
                     h->discName[0] ? h->discName : "unnamed");
            refusal = N_("Made on another disc image");
            return LOADS_NOT;
        }
    }
    if (memcmp(h->buildId, stateBuildId(), 16) != 0) {
        int how = conversion(h, file, path, why, size);
        /* Without a trailer no version ever converts it. What else refuses it may pass (its version's schema
         * put back in the save folder, this build's own there again). */
        otherVersionOnly = how == LOADS_NOT && !(h->flags & STATE_FLAG_PORTABLE) && !stateThisVersions(h);
        return how;
    }
    if (!trusted) {
        /* This build's, but not written by this installation (another machine's, an older state, a
         * copy from elsewhere): converted from its safe point like another build's, or refused. */
        if (!(h->flags & STATE_FLAG_PORTABLE)) {
            snprintf(why, size, "it was not saved by this installation, and it cannot be converted: it was saved "
                     "during a movie, a prompt or a card access");
            return LOADS_NOT;
        }
        return conversion(h, file, path, why, size);
    }
    if (body != NULL) {
        char fit[300];
        if (!stateVerified(h, body, fit, sizeof fit)) {
            snprintf(why, size, "it does not fit this build: %s", fit);
            return LOADS_NOT;
        }
    }
    return LOADS_RAW;
}

int stateUsable(const StateHeader* h, const uint8_t* body, const char* path, int trusted, char* why, size_t size) {
    return stateUsableImage(h, body, NULL, path, trusted, why, size);
}
