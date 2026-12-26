/* What kind of place a field is, for the scene effects that go by it: the
 * rooms at sea and the places without water where something else passes for a
 * pool (the light water throws, xg-rgcf.5.39), and what drifts in the air in
 * place of dust and embers (particles by place, xg-rgcf.5.35). The game marks
 * none of these, so the lists were made by looking at every field's picture,
 * as those of outdoor_fields.h. Field numbers are the game's own (the same in
 * the Japanese release). Correct a field by adding or removing its number
 * here; keep the lists sorted. */
#ifndef FIELD_PLACES_H
#define FIELD_PLACES_H

/* light.comp PLACE_*. Snow is the world map's alone: it is told by its colour
 * there (the snowy fields 681 and 700 already have the game's own snow). */
enum { PLACE_PLAIN, PLACE_SNOW, PLACE_FIREFLIES, PLACE_SAND, PLACE_SPRAY };

/* Fields whose ambient particles match the place when particles_place is on:
 *   fireflies  forests at night (Blackmoon Forest camp 25-26, Taura's 612, 614)
 *   sand       deserts by day (Duneman Isle 46-48, Aveh Desert 49-53, 59, 61-63,
 *              180-186, 188-192, 277-278, 280, Lighthouse doorway 402; not
 *              night desert 54, cockpit 55, radar screen 279, or high decks
 *              187 and 281)
 *   spray      ships and rafts at sea (297, 308, 319, 333, 335; not far-out
 *              311 or enclosed bazaar decks 316, 318, 320). */
static const struct {
    unsigned short field;
    unsigned char kind;
} fieldPlaces[] = {
    {25, PLACE_FIREFLIES}, {26, PLACE_FIREFLIES},
    {46, PLACE_SAND}, {47, PLACE_SAND}, {48, PLACE_SAND}, {49, PLACE_SAND}, {50, PLACE_SAND}, {51, PLACE_SAND},
    {52, PLACE_SAND}, {53, PLACE_SAND}, {59, PLACE_SAND}, {61, PLACE_SAND}, {62, PLACE_SAND}, {63, PLACE_SAND},
    {180, PLACE_SAND}, {181, PLACE_SAND}, {182, PLACE_SAND}, {183, PLACE_SAND}, {184, PLACE_SAND}, {185, PLACE_SAND},
    {186, PLACE_SAND}, {188, PLACE_SAND}, {189, PLACE_SAND}, {190, PLACE_SAND}, {191, PLACE_SAND}, {192, PLACE_SAND},
    {277, PLACE_SAND}, {278, PLACE_SAND}, {280, PLACE_SAND},
    {297, PLACE_SPRAY}, {308, PLACE_SPRAY}, {319, PLACE_SPRAY}, {333, PLACE_SPRAY}, {335, PLACE_SPRAY},
    {402, PLACE_SAND},
    {612, PLACE_FIREFLIES}, {614, PLACE_FIREFLIES},
};

/* What kind of place field `field` is for particles (PLACE_PLAIN: dust and embers). */
static inline int fieldPlaceKind(int field) {
    for (int i = 0; i < (int)(sizeof(fieldPlaces) / sizeof(fieldPlaces[0])); i++)
        if (fieldPlaces[i].field == field) return fieldPlaces[i].kind;
    return PLACE_PLAIN;
}

/* The rooms at sea: the water beside them is the open sea, which has no bed
 * to see, and what is drawn blended over it is foam, no pool. The Yggdrasil's
 * outer walkway (297), the wreckage adrift (308), the Thames in battle and
 * from afar (311, 319), the Ethos transport (333, 335): the seas the water
 * glints fall on. The Thames' own deck (316, 318, 320) shows no water. */
static const unsigned short seaFields[] = {
    297, 308, 311, 319, 333, 335,
};

/* Whether field `field` is a room at sea (a search of the list). */
static inline int fieldSeaRoom(int field) {
    for (int i = 0; i < (int)(sizeof(seaFields) / sizeof(seaFields[0])); i++)
        if (seaFields[i] == field) return 1;
    return 0;
}

/* The places without water where something else passes for a pool: blue or
 * teal, see-through and lying level. No water throws light there. The first
 * and the last field of each; a building goes on as a whole, as its rooms are
 * lit alike and every field was looked at only from where it starts. */
static const unsigned short dryFields[][2] = {
    {187, 187}, /* the Gebler flagship's deck: the haze of the sand */
    {194, 194}, {198, 198}, /* Nortune from high above: its green */
    {367, 387}, /* the Zeboim ruins: pipes of lit glass */
    {430, 430}, /* Shevat's gathering room: show-cases */
    {451, 473}, /* Shevat's palace: lit glass floors and tables */
    {506, 611}, /* Solaris: gratings, glass, belts of light, projections */
    {620, 626}, /* the Ignas Soylent System */
    {675, 676}, /* Lacan's memories: a glass table */
    {685, 694}, {696, 701}, /* the Snowfield Hideout but for its pool (695) */
    {702, 717}, /* Merkava */
};

/* Whether field `field` lies in such a place (a search of the list). */
static inline int fieldDry(int field) {
    for (int i = 0; i < (int)(sizeof(dryFields) / sizeof(dryFields[0])); i++)
        if (field >= dryFields[i][0] && field <= dryFields[i][1]) return 1;
    return 0;
}

#endif
