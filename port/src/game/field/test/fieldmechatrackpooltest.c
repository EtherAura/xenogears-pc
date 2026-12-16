#include "common.h"
#include "field_mecha/mecha.h"
#include "../../../test/check.h"

static int checks;

int main(void) {
    sMechaInitVar2Sub tracks[3] = {
        { .m0_inUse = 1 },
        { .m0_inUse = 1 },
        { .m0_inUse = 1 },
    };
    sMechaInitVar2 pool = {
        .m0_tracks = tracks,
        .m4_firstFree = 3,
        .m6_count = 3,
    };
    sMechaInitVar2Sub* track;

    initMechaInitVar2Sub0(&pool);
    CHECK(pool.m4_firstFree == 0);
    CHECK(tracks[0].m0_inUse == 0);
    CHECK(tracks[1].m0_inUse == 0);
    CHECK(tracks[2].m0_inUse == 0);

    tracks[1].m0_inUse = 1;
    track = allocateAnimTrack(&pool);
    CHECK(track == &tracks[0]);
    CHECK(pool.m4_firstFree == 2);
    CHECK(track->m0_inUse == 0);

    /* The caller marks each returned track in use. */
    track->m0_inUse = 1;
    track = allocateAnimTrack(&pool);
    CHECK(track == &tracks[2]);
    CHECK(pool.m4_firstFree == 3);
    CHECK(track->m0_inUse == 0);
    track->m0_inUse = 1;
    CHECK(allocateAnimTrack(&pool) == NULL);
    CHECK(pool.m4_firstFree == 3);

    CHECK(releaseMechaAnimTrack(&pool, NULL) == -1);
    CHECK(pool.m4_firstFree == 3);
    CHECK(releaseMechaAnimTrack(&pool, &tracks[1]) == 1);
    CHECK(tracks[1].m0_inUse == 0);
    CHECK(pool.m4_firstFree == 1);

    track = allocateAnimTrack(&pool);
    CHECK(track == &tracks[1]);
    CHECK(pool.m4_firstFree == 3);
    CHECK(track->m0_inUse == 0);
    CHECK(tracks[0].m0_inUse == 1);
    CHECK(tracks[2].m0_inUse == 1);

    printf("gameplay_fieldmechatrackpooltest: reset, allocation and reuse passed (%d checks)\n", checks);
    return 0;
}
