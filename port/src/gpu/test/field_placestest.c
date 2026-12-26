/* The lists of what kind of place a field is (field_places.h): in order, no
 * field twice, answered for their fields alone, and in step with the lists of
 * the fields outdoors: a room at sea is by day under the open sky, with a sea
 * where nothing is drawn; sand and spray rooms are outdoors by day and not
 * painted views; every spray room is a room at sea; fireflies are at night,
 * never on the daytime outdoor list; snow is the world map's alone. No room
 * at sea and none with a pool is without water. */
#include <stdio.h>

#include "gpu/field_places.h"
#include "gpu/outdoor_fields.h"
#include "test/check.h"

static int checks;

enum {
    FIELDS = 730, /* the game's: 0 to 729 */
    PLACES = sizeof(fieldPlaces) / sizeof(fieldPlaces[0]),
    SEAS = sizeof(seaFields) / sizeof(seaFields[0]),
    DRY = sizeof(dryFields) / sizeof(dryFields[0])
};

int main(void) {
    int places = 0, seas = 0, dry = 0;
    for (int field = -1; field <= FIELDS; field++) {
        int kind = PLACE_PLAIN;
        if (places < PLACES && fieldPlaces[places].field == field) kind = fieldPlaces[places++].kind;
        int sea = seas < SEAS && seaFields[seas] == field;
        seas += sea;
        int none = dry < DRY && field >= dryFields[dry][0];
        CHECK(fieldPlaceKind(field) == kind && fieldSeaRoom(field) == sea && fieldDry(field) == none);
        CHECK(!sea || !none);
        if (none && field == dryFields[dry][1]) dry++;
    }
    CHECK(places == PLACES && seas == SEAS && dry == DRY); /* sorted, each once, none the game lacks */
    for (int i = 0; i < PLACES; i++) {
        int field = fieldPlaces[i].field, kind = fieldPlaces[i].kind;
        CHECK(kind == PLACE_FIREFLIES || kind == PLACE_SAND || kind == PLACE_SPRAY);
        if (kind == PLACE_FIREFLIES) CHECK(!fieldOutdoors(field));
        if (kind == PLACE_SAND) CHECK(fieldOutdoors(field) && !fieldPainted(field));
        if (kind == PLACE_SPRAY) CHECK(fieldOutdoors(field) && fieldSeaRoom(field) && !fieldNoSea(field));
    }
    /* Checked by eye: desert scenes kept as sand; night desert, cockpit, radar screen, high decks,
     * daytime forests, cave, snowy fields (game's own snow) and dry decks stay plain. */
    CHECK(fieldPlaceKind(62) == PLACE_SAND && fieldPlaceKind(190) == PLACE_SAND && fieldPlaceKind(402) == PLACE_SAND);
    static const int plain[] = {22, 24, 54, 55, 64, 73, 187, 279, 281, 311, 316, 318, 320, 681, 700};
    for (int i = 0; i < (int)(sizeof(plain) / sizeof(plain[0])); i++) CHECK(fieldPlaceKind(plain[i]) == PLACE_PLAIN);
    for (int i = 0; i < SEAS; i++) {
        int field = seaFields[i];
        CHECK(fieldOutdoors(field) && !fieldNoSea(field) && !fieldPainted(field));
        CHECK(fieldOpenSky(field) || field == 335); /* (335 lies under the ship) */
    }
    /* Dazil's pump, Aveh's waterway, Nortune's sewers, a basin in Zeboim, Shevat's
     * fountain, the flooded chasm, the hideout's pool. */
    static const int pools[] = {29, 133, 134, 239, 240, 241, 400, 431, 644, 695};
    for (int i = 0; i < (int)(sizeof(pools) / sizeof(pools[0])); i++) CHECK(!fieldDry(pools[i]) && !fieldSeaRoom(pools[i]));

    printf("field_placestest: %d checks passed\n", checks);
    return 0;
}
