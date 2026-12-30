#ifndef PORT_SYSTEM_STATEABOUT_H
#define PORT_SYSTEM_STATEABOUT_H

#include <stdint.h>

/* Optional descriptions in <states>/about/<key>.txt, outside the state's
 * signature. UTF-8 up to 4096 bytes, one key=value per line (up to 512
 * bytes before LF), including a final newline. For example:
 *
 *   format=1
 *   room=world
 *   step=123
 *   party=0:14,-,2:15
 *
 * The format comes first. Each other key above occurs once, in any order.
 * A dash holds an empty place in the three, so nobody shifts on a read.
 * Further keys are kept through a rewrite. Never used to load a state. */
typedef struct {
    int room;     /* 0..1023, -1 for world or when the description is missing */
    int step;     /* 0..65534, -1 when the description is missing or invalid */
    int party[3]; /* 0..10, -1 for empty or unknown */
    int level[3]; /* 1..99, 0 for empty or unknown */
} StateAbout;

/* First eight bytes of BLAKE2b-512 of the on-disk header, in digest order. */
uint64_t stateAboutKey(const uint8_t header[256]);
/* 0 and unknown facts when there is no complete description. */
int stateAboutRead(const char* dir, uint64_t key, StateAbout* out);
/* Use the writer's packed header key. A save outside dir needs no write. */
int stateAboutWrite(const char* dir, const char* path, uint64_t key, const StateAbout* about);
/* Drop descriptions that no state in dir still uses. */
void stateAboutSweep(const char* dir);

#endif /* PORT_SYSTEM_STATEABOUT_H */
