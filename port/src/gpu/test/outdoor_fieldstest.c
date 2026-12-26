/* The lists of fields the scene effects go by (outdoor_fields.h): in order,
 * each field once, each question answered by its list, and the rooms that
 * were on the wrong side before. */
#include <stdio.h>

#include "gpu/outdoor_fields.h"
#include "test/check.h"

static int checks;

enum { FIELDS = 730 }; /* the game's: 0 to 729 */

#define LIST(list) (list), (int)(sizeof(list) / sizeof((list)[0]))

/* Whether a list goes up from field to field (so none is on it twice) and
 * names no field the game lacks; says the first that breaks it. */
static int inOrder(const unsigned short* list, int count) {
    for (int i = 0; i < count; i++)
        if (list[i] >= FIELDS || (i > 0 && list[i] <= list[i - 1])) {
            fprintf(stderr, "field %d: ", list[i]);
            return 0;
        }
    return 1;
}

/* Whether a question is answered yes for the fields of its list, and for
 * nothing else: no other field, and no number beyond them. */
static int goesBy(int (*question)(int), const unsigned short* list, int count) {
    int i = 0;
    for (int field = -1; field <= FIELDS; field++) {
        int listed = i < count && list[i] == field;
        i += listed;
        if (question(field) != listed) {
            fprintf(stderr, "field %d: ", field);
            return 0;
        }
    }
    return 1;
}

/* Whether every field of a list is outdoors: the lists after the first pick some of its fields. */
static int allOutdoors(const unsigned short* list, int count) {
    for (int i = 0; i < count; i++)
        if (!fieldOutdoors(list[i])) {
            fprintf(stderr, "field %d: ", list[i]);
            return 0;
        }
    return 1;
}

/* How many of the fields first to last are outdoors. */
static int outdoors(int first, int last) {
    int n = 0;
    for (int field = first; field <= last; field++) n += fieldOutdoors(field);
    return n;
}

int main(void) {
    CHECK(inOrder(LIST(outdoorFields)));
    CHECK(inOrder(LIST(noSeaFields)));
    CHECK(inOrder(LIST(paintedFields)));
    CHECK(inOrder(LIST(openFields)));
    CHECK(inOrder(LIST(forestFields)));

    CHECK(goesBy(fieldOutdoors, LIST(outdoorFields)));
    CHECK(goesBy(fieldNoSea, LIST(noSeaFields)));
    CHECK(goesBy(fieldPainted, LIST(paintedFields)));
    CHECK(goesBy(fieldOpenSky, LIST(openFields)));
    CHECK(goesBy(fieldForest, LIST(forestFields)));

    CHECK(allOutdoors(LIST(noSeaFields)));
    CHECK(allOutdoors(LIST(paintedFields)));
    CHECK(allOutdoors(LIST(openFields)));
    CHECK(allOutdoors(LIST(forestFields)));

    /* Blackmoon Forest by day (its entrance, the large tree, the clearing), and its campsite at night. */
    CHECK(outdoors(22, 24) == 3);
    CHECK(outdoors(25, 26) == 0);
    /* The Stalactite Cavern, up to its mouth in the desert: one painted view under the open sky. */
    CHECK(outdoors(64, 72) == 0);
    CHECK(fieldOutdoors(73) && fieldPainted(73) && fieldOpenSky(73));

    printf("outdoor_fieldstest: %d checks passed\n", checks);
    return 0;
}
