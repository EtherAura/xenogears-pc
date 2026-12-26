#ifndef PORT_SYSTEM_STATEPORTABLE_H
#define PORT_SYSTEM_STATEPORTABLE_H

/*
 * Portable slots (stateportable.c; docs/CANONICAL_STATES.md §16, milestone 4):
 * a slot's state, taken at a safe point (or between safe points, the last
 * safe point's: stateanchor.c), carries a trailer (statefile.h StatePortable)
 * and its build's schema is filed in the save folder, so another build of the
 * same engine and region loads it by converting (stateconvert.h).
 *
 * This build's schema is the one tools/state_schema.py wrote from its image
 * (port/CMakeLists.txt XG_STATE_SCHEMA): the packed <image>.xgschema in a
 * build or install, with state_schema.json as a development fallback
 * (stateportable.c ownPath has where; XG_STATE_SCHEMA names another file, or
 * "none"). Without one a slot is not saved (the note says why), unless the
 * build has portable slots off (port/CMakeLists.txt XG_PORTABLE_SLOTS: its
 * slots save as before and load only in this build). It is read at the first
 * portable save or conversion (about 50 ms) and kept, after checking that it
 * describes this executable: the identity of the image it was read from
 * (statefile.h stateImageId, the same before and after the debug information
 * is stripped), and its sections, regions and a few functions where they are
 * now. Addresses in a schema are link addresses; a process's image sits at
 * them plus its load bias (a position-independent build's, Android's
 * library's), so each schema is rebased by its process's: this build's own by
 * stateImageBias, the writer's by the bias its state's header records.
 */

#include <stddef.h>
#include <stdint.h>

#include "stateconvert.h"
#include "statefile.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Whether a slot save waits for a safe point to be portable: this build has
 * a schema file. A file's presence only, looked for once; call it on the main
 * thread before a save's worker runs. */
int statePortableOn(void);

/* This build's schema, read at the first call and kept (statePortableOn was called before, on the main thread);
 * NULL with why (none here, or not this executable's). */
const struct StateSchema* statePortableSchema(char* why, size_t whySize);

/* A slot's trailer, made from its body (on the save's worker thread,
 * stateslots.c): the converter's encoding of the body with this build's
 * schema names every string the state's pointers reach (read from this
 * build's own memory), and the schema is filed in the save folder once. 0
 * with why: the slot is not saved (a slot without its trailer would load in
 * this build only; the note says why). */
int statePortableMake(const uint8_t* body, size_t size, StatePortable* out, char* why, size_t whySize);

/* Whether another build's state (h, in file if already read else path)
 * converts here, as the slot list says it: its trailer header is whole, this
 * build's schema is usable, and the writer's is in the save folder, undamaged
 * and trusted (this installation filed it, or a published release's). A schema
 * found good is not read again while its file stays as it is: the list asks
 * often. statePortableConvert reads the files again and can still refuse: here
 * the body is not looked at, nor whether this build understands a newer
 * version's schema. 0 with why (a sentence part beginning "saved by ..."). */
int statePortableCanLoad(const StateHeader* h, const StateFileImage* file, const char* path, char* why,
                         size_t whySize);

/* The conversion: another build's state (h, body, from file if already read
 * else path) as this build's, stackless (the game starts again at its safe
 * point), `now` (this build's running state) giving its chunks. Warnings go
 * to the log. 0 with why. */
int statePortableConvert(const StateHeader* h, const uint8_t* body, const StateFileImage* file, const char* path,
                         const uint8_t* now, size_t nowSize, StateConvertResult* out, char* why, size_t whySize);

/* How a state's writer is named in messages: "version 1.2" or "another build
 * of the port". */
void statePortableWriter(const StateHeader* h, char* out, size_t size);

/* Whether schemaHash names this build's own schema (the same build, possibly
 * at another load address). 0 when this build has no usable schema. */
int statePortableOwnSchema(uint64_t schemaHash);

#ifdef __cplusplus
}
#endif

#endif /* PORT_SYSTEM_STATEPORTABLE_H */
