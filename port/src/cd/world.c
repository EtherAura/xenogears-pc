/*
 * A world of its own for the drive (cd.h cdWorldCreate): a drive with a disc
 * of its own, LIBCD's state, the streaming ring, the XA decoder, the regional
 * movie (regional.c: the movie playing and its frame, which pick its
 * captions) and the movie video (movievideo.c: the movie whose video comes from
 * another image), each file's part (cd_internal.h) kept here and swapped with
 * the file's state.
 */

#include "cd/cd.h"
#include "cd_internal.h"

#include <stdlib.h>
#include <string.h>

struct CdWorld {
    void* drive;
    void* libcd;
    void* stream;
    void* xa;
    void* regional;
    void* movievideo;
};

CdWorld* cdWorldCreate(const char* discPath) {
    CdDisc* d = discOpen(discPath);
    if (d == NULL) {
        return NULL;
    }
    CdWorld* w = calloc(1, sizeof(CdWorld));
    if (w != NULL) {
        w->drive = malloc(drivePartSize());
        w->libcd = malloc(libcdPartSize());
        w->stream = malloc(streamPartSize());
        w->xa = malloc(xaPartSize());
        w->regional = malloc(regionalPartSize());
        w->movievideo = malloc(movieVideoPartSize());
    }
    if (w == NULL || w->drive == NULL || w->libcd == NULL || w->stream == NULL || w->xa == NULL || w->regional == NULL ||
        w->movievideo == NULL) {
        if (w != NULL) {
            free(w->drive);
            free(w->libcd);
            free(w->stream);
            free(w->xa);
            free(w->regional);
            free(w->movievideo);
            free(w);
        }
        discClose(d);
        return NULL;
    }
    drivePartInit(w->drive, d);
    libcdPartInit(w->libcd);
    streamPartInit(w->stream);
    xaPartInit(w->xa);
    regionalPartInit(w->regional);
    movieVideoPartInit(w->movievideo);
    return w;
}

void cdWorldDestroy(CdWorld* w) {
    if (w == NULL) {
        return;
    }
    drivePartFree(w->drive);
    free(w->drive);
    free(w->libcd);
    free(w->stream);
    free(w->xa);
    free(w->regional);
    free(w->movievideo);
    free(w);
}

void cdWorldSwap(CdWorld* w) {
    drivePartSwap(w->drive);
    libcdPartSwap(w->libcd);
    streamPartSwap(w->stream);
    xaPartSwap(w->xa);
    regionalPartSwap(w->regional);
    movieVideoPartSwap(w->movievideo);
}
