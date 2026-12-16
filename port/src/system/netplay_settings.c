/* The netplay menu's saved port and input delay, clamped at load
 * (netplay_settings.h). */
#include "system/netplay_settings.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>

/* The text's number as settingsInt reads one (decimal, or hex after 0x, the
 * whole text), or def. */
static int savedInt(const char* text, int def, int lo, int hi) {
    if (text == NULL) {
        return def;
    }
    const char* digits = text;
    while (isspace((unsigned char)*digits)) {
        digits++;
    }
    if (*digits == '+' || *digits == '-') {
        digits++;
    }
    int base = digits[0] == '0' && (digits[1] == 'x' || digits[1] == 'X') ? 16 : 10;
    char* end;
    errno = 0;
    long n = strtol(text, &end, base);
    if (end == text || *end != '\0' || errno == ERANGE || n < INT_MIN || n > INT_MAX) {
        return def;
    }
    return n < lo ? lo : n > hi ? hi : (int)n;
}

int netplaySavedPort(const char* text) {
    return savedInt(text, NETPLAY_PORT_DEFAULT, NETPLAY_PORT_MIN, NETPLAY_PORT_MAX);
}

int netplaySavedDelay(const char* text) {
    return savedInt(text, NETPLAY_DELAY_DEFAULT, NETPLAY_DELAY_MIN, NETPLAY_DELAY_MAX);
}
