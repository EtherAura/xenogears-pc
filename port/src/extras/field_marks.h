#ifndef PORT_EXTRAS_FIELD_MARKS_H
#define PORT_EXTRAS_FIELD_MARKS_H

#include "gallery.h"
#include "mapfield.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { XG_FIELD_MARK_EXIT, XG_FIELD_MARK_SAVE };
typedef struct {
    int kind;
    XgFieldLead at; /* a trigger zone or a touched actor, the other -1 */
} XgFieldMark;

/* Two kinds at each possible byte-sized zone and each script actor. */
#define XG_FIELD_MARK_MAX (2 * (256 + 256))

/* Read the ways out and save points at this story progress without running
 * the script. Either kind ends a way, so a zone that allows saving and then
 * leads out gives only a save mark. Each kind occurs once per location.
 * Returns the number written (max if truncated), or -1 if the script or
 * graph could not be read. */
int xgFieldMarks(const XgFieldScript* s, int progress, XgFieldMark* out, int max);

/* Sweep's comparison line, malloc'd. Both lists have one exit per location
 * (run->lead can have several locations for a single destination). */
char* xgFieldCompareMarks(const XgFieldMark* marks, int count, const XgFieldInfo* run);

#ifdef __cplusplus
}
#endif
#endif
