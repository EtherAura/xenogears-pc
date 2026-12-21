/* netResolveHostPort's parsing (system/net.c), numeric addresses only (no
 * name lookup, no socket): the port is decimal digits alone up to the end of
 * the text, 1 to 65535 (trailing text, a space, a sign, an overflowing run of
 * digits, 0 and 65536 refused; leading zeros still accepted); a host of 256
 * characters and text after [ipv6] before the colon are refused; each
 * refusal's error quotes the text as given (the [ of [ipv6] too). Also
 * netAddrText: its text resolves back to the same address, and a short
 * buffer gets a NUL-terminated prefix and nothing past its end. */
#include <stdio.h>
#include <string.h>

#include "system/net.h"

static int checks;
static int failures;
#include "test/check.h"

/* Refused, with the text as given in the error. */
static void refused(const char* text) {
    NetAddr a;
    EXPECTF(!netResolveHostPort(text, &a), "'%s' resolved", text);
    EXPECTF(strstr(netError(), text) != NULL, "'%s': error \"%s\"", text, netError());
}

/* Accepted, with this port. */
static void accepted(const char* text, int port, NetAddr* out) {
    memset(out, 0, sizeof *out);
    EXPECTF(netResolveHostPort(text, out) && out->port == port, "'%s': %s", text, netError());
}

/* netAddrText's text for `text` is `text`, and resolves to the same address. */
static void roundTrip(const char* text) {
    NetAddr a, b;
    char back[80] = "";
    memset(&a, 0, sizeof a);
    EXPECTF(netResolveHostPort(text, &a), "'%s': %s", text, netError());
    netAddrText(&a, back, sizeof back);
    EXPECTF(strcmp(back, text) == 0, "'%s' gave '%s'", text, back);
    EXPECTF(netResolveHostPort(back, &b) && netAddrEqual(&a, &b), "'%s': %s", back, netError());
}

int main(void) {
    NetAddr a, b;
    char longHost[256 + 8];

    netInit();

    /* The port: trailing text, a space or a sign, too many digits, out of range,
     * none at all. */
    refused("127.0.0.1:7461x");
    refused("127.0.0.1:80abc");
    refused("127.0.0.1: 80");
    refused("127.0.0.1:+80");
    refused("127.0.0.1:-80");
    refused("127.0.0.1:99999999999");
    refused("127.0.0.1:65536");
    refused("127.0.0.1:0");
    refused("127.0.0.1:");
    refused("[::1]:80x");
    /* Text between [ipv6] and the colon. */
    refused("[::1]x:80");

    /* A host of 256 characters (one more than the buffer holds with its NUL). */
    memset(longHost, '1', 256);
    memcpy(longHost + 256, ":80", 4);
    EXPECT(!netResolveHostPort(longHost, &a));

    /* The range's ends, and leading zeros as before. */
    accepted("127.0.0.1:65535", 65535, &a);
    EXPECT(netAddrIsV4(&a));
    accepted("127.0.0.1:080", 80, &a);
    accepted("[::1]:1", 1, &a);
    netLoopback(&b, 1, 1);
    EXPECT(netAddrEqual(&a, &b));

    /* netAddrText and back. */
    roundTrip("127.0.0.1:7461");
    roundTrip("[2001:db8::5]:9");

    /* netAddrText into 8 bytes: the first 7 characters and a NUL, nothing
     * written past the 8. */
    {
        char small[16];
        memset(small, 'Z', sizeof small);
        netLoopback(&a, 0, 7461);
        netAddrText(&a, small, 8);
        EXPECT(small[7] == '\0');
        EXPECT(strcmp(small, "127.0.0") == 0);
        EXPECT(memcmp(small + 8, "ZZZZZZZZ", 8) == 0);
    }

    netQuit();
    if (failures) {
        printf("nettest: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("nettest: %d checks passed\n", checks);
    return 0;
}
