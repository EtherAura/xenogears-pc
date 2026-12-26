#ifndef PORT_SYSTEM_LOGADDRESS_H
#define PORT_SYSTEM_LOGADDRESS_H

/* The network addresses that a run's log files leave out: a report is public. A desktop's files (crashlog.c)
 * and Android's (port/android/loader/runlog.c) go by the same rules. Without SDL and the port's other headers,
 * and without variables of its own, so that the loader and a host test build it (tools/test_run_log.py). */

#include <stddef.h>

/* What the files have in place of an address. */
#define LOG_ADDRESS_LEFT_OUT '*'

/* On Android the files are the loader's, which reads the game's messages from a pipe: a line with this mark
 * is no message, and what follows the mark is the text to leave out from there on (crashlog.h crashLogHide).
 * No message holds the mark's first character. */
#define LOG_HIDE_MARK "\001hide "

/* The address the player typed to join a match: a host's name has no form to know it by. */
typedef struct {
    char text[256];
    size_t size, host, hostSize; /* host: where the host alone starts in text */
} LogHidden;

/* A character of a name (a host's, a folder's), not one that ends it. */
static inline int nameCharacter(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' ||
           c == '.' || (c & 0x80) != 0;
}

/* text ("" for none; as much of it as fits) in place of the one before: host:port or [ipv6]:port as typed. */
void logHiddenSet(LogHidden* hidden, const char* text);

/* The address to leave out at in + i (n: all of in): its length, or 0. The hidden text or a numeric address
 * with its port. With hosts set, also the host alone as a word and the first 100 bytes of a longer text or
 * host as quoted by net.c. A crash's own lines use hosts = 0.
 * before: the character before it as the file has it, ' ' at a line's start. */
size_t logAddressAt(const LogHidden* hidden, const char* in, size_t i, size_t n, char before, int hosts);

#endif
