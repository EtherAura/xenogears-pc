/* The network addresses that a run's log files leave out (logaddress.h). */

#include "logaddress.h"

#include <string.h>

/* A network address with its port at s, as net.c netAddrText writes one ("1.2.3.4:5", "[1::2]:5"): the
 * address's length, or 0. */
static size_t numericAt(const char* s, size_t n) {
    size_t i = 0;
    if (n > 0 && s[0] == '[') {
        int colons = 0;
        for (i = 1; i < n && s[i] != ']'; i++) {
            char c = s[i];
            if (c == ':') colons++;
            else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F') || c == '.' || c == '%')) return 0;
        }
        i++;
        return colons >= 2 && i + 1 < n && s[i] == ':' && s[i + 1] >= '0' && s[i + 1] <= '9' ? i : 0;
    }
    for (int part = 0; part < 4; part++) {
        size_t first = i;
        while (i < n && i - first < 3 && s[i] >= '0' && s[i] <= '9') i++;
        if (i == first || i >= n || s[i] != (part < 3 ? '.' : ':')) return 0;
        if (part < 3) i++;
    }
    return i + 1 < n && s[i + 1] >= '0' && s[i + 1] <= '9' ? i : 0;
}

/* The hidden text's host alone at in + i (n: all of in), as a word of its own: its length, or 0. */
static size_t hostAt(const LogHidden* hidden, const char* in, size_t i, size_t n) {
    size_t size = hidden->hostSize;
    if (size == 0 || n - i < size || memcmp(in + i, hidden->text + hidden->host, size) != 0) return 0;
    if ((i > 0 && nameCharacter(in[i - 1])) || (n - i > size && nameCharacter(in[i + size]))) return 0;
    return size;
}

/* net.c quotes the host alone in "cannot resolve %.100s" and the text as typed in syntax and port errors.
 * Try these prefixes after the full matches so a longer address leaves no tail. */
static size_t quotedAt(const LogHidden* hidden, const char* s, size_t n) {
    enum { QUOTED = 100 };
    if (n < QUOTED) return 0;
    if (hidden->size > QUOTED && memcmp(s, hidden->text, QUOTED) == 0) return QUOTED;
    return hidden->hostSize > QUOTED && memcmp(s, hidden->text + hidden->host, QUOTED) == 0 ? QUOTED : 0;
}

void logHiddenSet(LogHidden* hidden, const char* text) {
    size_t n = strlen(text);
    if (n > sizeof hidden->text) n = sizeof hidden->text;
    memcpy(hidden->text, text, n);
    hidden->size = n;
    /* the host, as net.c netResolveHostPort takes it: "host:port", one colon, or "[ipv6]:port" */
    const char* all = hidden->text;
    size_t from = n > 0 && all[0] == '[', end = from;
    while (end < n && all[end] != (from > 0 ? ']' : ':')) end++;
    int port = from > 0 ? end + 1 < n && all[end + 1] == ':' : end < n && memchr(all + end + 1, ':', n - end - 1) == NULL;
    hidden->host = from;
    hidden->hostSize = port ? end - from : 0;
}

size_t logAddressAt(const LogHidden* hidden, const char* in, size_t i, size_t n, char before, int hosts) {
    if (hidden->size > 0 && n - i >= hidden->size && memcmp(in + i, hidden->text, hidden->size) == 0) return hidden->size;
    size_t size = hosts ? hostAt(hidden, in, i, n) : 0;
    if (size == 0 && before != '.' && (before < '0' || before > '9')) size = numericAt(in + i, n - i);
    if (size == 0 && hosts) size = quotedAt(hidden, in + i, n - i);
    return size;
}
