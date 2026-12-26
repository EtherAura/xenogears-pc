/* netResolveHostPort's parsing (system/net.c), no name lookup or socket:
 * the port is decimal digits alone up to the end of the text, 1 to 65535
 * (trailing text, a space, a sign, an overflowing run of
 * digits, 0 and 65536 refused; leading zeros still accepted); a host of 256
 * characters and text after [ipv6] before the colon are refused; each
 * refusal's error quotes the text as given (the [ of [ipv6] too). Also
 * netAddrText: its text resolves back to the same address, and a short
 * buffer gets a NUL-terminated prefix and nothing past its end.
 * netResolveHostPortAll with this file's resolver: IPv6 and IPv4 in either
 * order, duplicates and another family left out, a longer list cut at the
 * bound, and a name that does not resolve. Link-local joins and replies
 * keep their interface through the resolver and socket calls below. */
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#define _POSIX_C_SOURCE 200809L
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#endif
#include <stdio.h>
#include <string.h>

/* Substitute the calls after the system headers (Winsock declares imports).
 * The system still parses the numeric addresses, with name lookup disabled. */
static struct addrinfo* answer;
static int testLookup(const char* host, const char* service, const struct addrinfo* hints, struct addrinfo** out) {
    if (strcmp(host, "play.example") == 0) {
        *out = answer;
        return answer == NULL ? EAI_NONAME : 0;
    }
    struct addrinfo numeric = *hints;
    numeric.ai_flags |= AI_NUMERICHOST;
    return getaddrinfo(host, service, &numeric, out);
}

static void testFree(struct addrinfo* list) {
    if (list != answer) freeaddrinfo(list);
}

/* A one-byte datagram on a dual-stack socket. */
static struct sockaddr_in6 incoming, sent;

static int testSend(const char* data, int size, const struct sockaddr* to, size_t len) {
    if (len != sizeof sent || to->sa_family != AF_INET6 || size != 1 || *data != 'x') return -1;
    memcpy(&sent, to, sizeof sent);
    return size;
}

static int testRecv(char* data, int cap, struct sockaddr* from, size_t len) {
    if (len < sizeof incoming || cap < 1) return -1;
    memcpy(from, &incoming, sizeof incoming);
    *data = 'x';
    return 1;
}

#define getaddrinfo testLookup
#define freeaddrinfo testFree
#define sendto(h, data, size, flags, to, len) testSend(data, size, to, len)
#define recvfrom(h, data, cap, flags, from, len) testRecv(data, cap, from, *(len))
#include "../net.c"
#undef getaddrinfo
#undef freeaddrinfo
#undef sendto
#undef recvfrom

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

static void addresses(void) {
    NetAddr out[NET_ADDR_MAX + 1] = {0}, v4 = {0}, v6 = {0};
    struct sockaddr_in6 six = {0};
    struct sockaddr_in four[NET_ADDR_MAX + 1] = {0};
    struct addrinfo a = {0}, list[NET_ADDR_MAX + 1] = {0};
    six.sin6_family = AF_INET6;
    a.ai_family = AF_INET6;
    EXPECT(inet_pton(AF_INET6, "2001:db8::1", &six.sin6_addr) == 1);
    a.ai_addr = (struct sockaddr*)&six;
    a.ai_addrlen = sizeof six;
    for (int i = 0; i <= NET_ADDR_MAX; i++) {
        four[i].sin_family = AF_INET;
        list[i].ai_family = AF_INET;
        four[i].sin_addr.s_addr = htonl(0xc0000201u + i); /* 192.0.2.1 and on */
        list[i].ai_addr = (struct sockaddr*)&four[i];
        list[i].ai_addrlen = sizeof four[i];
    }
    EXPECT(netResolve("192.0.2.1", 7461, &v4));
    EXPECT(netResolve("2001:db8::1", 7461, &v6));
    answer = &a;
    EXPECT(netResolveHostPortAll("play.example:7461", out) == 1 && netAddrEqual(&out[0], &v6));
    a.ai_next = list;
    EXPECT(netResolveHostPortAll("play.example:7461", out) == 2);
    EXPECT(netAddrEqual(&out[0], &v6) && netAddrEqual(&out[1], &v4));
    answer = list;
    a.ai_next = NULL;
    list[0].ai_next = &a;
    EXPECT(netResolveHostPortAll("play.example:7461", out) == 2);
    EXPECT(netAddrEqual(&out[0], &v4) && netAddrEqual(&out[1], &v6));

    /* A duplicate and another family before the rest use up no places. */
    struct addrinfo duplicate = list[0], other = list[NET_ADDR_MAX];
    other.ai_family = AF_UNSPEC;
    list[0].ai_next = &duplicate;
    duplicate.ai_next = &other;
    other.ai_next = &list[1];
    for (int i = 1; i < NET_ADDR_MAX; i++) list[i].ai_next = &list[i + 1];
    EXPECT(netResolveHostPortAll("play.example:80", out) == NET_ADDR_MAX);
    for (int i = 0; i < NET_ADDR_MAX; i++) {
        EXPECT(netAddrIsV4(&out[i]) && out[i].ip[15] == i + 1 && out[i].port == 80);
    }
    EXPECT(out[NET_ADDR_MAX].port == 0);
    answer = &other;
    other.ai_next = NULL;
    EXPECT(!netResolveHostPortAll("play.example:7461", out));
    EXPECT(strcmp(netError(), "cannot resolve play.example") == 0);
    answer = NULL;
    EXPECT(!netResolveHostPortAll("play.example:7461", out));
    EXPECT(strcmp(netError(), "cannot resolve play.example") == 0);
}

static void scopes(void) {
    NetSocket s = {NET_BAD, 1};
    NetAddr out[NET_ADDR_MAX] = {0}, join = {0}, from = {0}, back;
    struct sockaddr_in6 first = {0};
    struct addrinfo a = {0}, b, duplicate;
    char text[64], byte = 0;

    first.sin6_family = AF_INET6;
    first.sin6_port = htons(7461);
    EXPECT(inet_pton(AF_INET6, "fe80::1", &first.sin6_addr) == 1);
    first.sin6_scope_id = 3;
    incoming = first;
    incoming.sin6_scope_id = 4;

    /* Scopes 3, 4, 3 in order: only the last is a duplicate. */
    a.ai_family = AF_INET6;
    a.ai_addr = (struct sockaddr*)&first;
    a.ai_addrlen = sizeof first;
    duplicate = a;
    b = a;
    b.ai_addr = (struct sockaddr*)&incoming;
    a.ai_next = &b;
    b.ai_next = &duplicate;
    answer = &a;
    EXPECT(netResolveHostPortAll("play.example:7461", out) == 2);
    EXPECT(out[0].scope == 3 && out[1].scope == 4);

    EXPECT(netResolve("play.example", 7461, &join));
    EXPECT(netAddrEqual(&out[0], &join));
    netAddrText(&join, text, sizeof text);
    EXPECT(strcmp(text, "[fe80::1%3]:7461") == 0);
    EXPECT(netResolveHostPort(text, &back) && netAddrEqual(&join, &back));
    EXPECT(netSend(&s, &join, "x", 1));
    EXPECT(sent.sin6_port == first.sin6_port && memcmp(&sent.sin6_addr, join.ip, sizeof join.ip) == 0);
    EXPECTF(sent.sin6_scope_id == 3, "join used scope %u", (unsigned)sent.sin6_scope_id);

    EXPECT(netRecv(&s, &from, &byte, 1) == 1);
    EXPECT(!netAddrEqual(&join, &from));
    EXPECT(netAddrEqual(&out[1], &from));
    netAddrText(&from, text, sizeof text);
    EXPECT(strcmp(text, "[fe80::1%4]:7461") == 0);
    EXPECT(netResolveHostPort(text, &back) && netAddrEqual(&from, &back));
    EXPECT(netSend(&s, &from, &byte, 1));
    EXPECT(sent.sin6_port == incoming.sin6_port && memcmp(&sent.sin6_addr, from.ip, sizeof from.ip) == 0);
    EXPECTF(sent.sin6_scope_id == 4, "reply used scope %u", (unsigned)sent.sin6_scope_id);

    memset(text, 'Z', sizeof text);
    netAddrText(&from, text, 11);
    EXPECT(memcmp(text, "[fe80::1%4\0Z", 12) == 0);

    /* The top of fe80::/10, a full-width scope and a five-digit port. */
    a.ai_next = NULL;
    EXPECT(inet_pton(AF_INET6, "febf:ffff:ffff:ffff:ffff:ffff:ffff:ffff", &first.sin6_addr) == 1);
    first.sin6_scope_id = UINT32_MAX;
    EXPECT(netResolve("play.example", 65535, &join));
    netAddrText(&join, text, sizeof text);
    EXPECT(strcmp(text, "[febf:ffff:ffff:ffff:ffff:ffff:ffff:ffff%4294967295]:65535") == 0);

    /* Ignore a system-supplied zone on global IPv6 and mapped IPv4. */
    const char* ip[] = {"2001:db8::1", "::ffff:192.0.2.1"};
    const char* plain[] = {"[2001:db8::1]:7461", "192.0.2.1:7461"};
    for (int i = 0; i < 2; i++) {
        EXPECT(inet_pton(AF_INET6, ip[i], &first.sin6_addr) == 1);
        incoming.sin6_addr = first.sin6_addr;
        EXPECT(netResolve("play.example", 7461, &join) && join.scope == 0);
        EXPECT(netRecv(&s, &from, &byte, 1) == 1 && from.scope == 0);
        EXPECT(netAddrEqual(&join, &from));
        netAddrText(&from, text, sizeof text);
        EXPECT(strcmp(text, plain[i]) == 0);
        EXPECT(netResolveHostPort(text, &back) && netAddrEqual(&from, &back));
        EXPECT(netSend(&s, &from, &byte, 1) && sent.sin6_scope_id == 0);
    }
    answer = NULL;

    for (int v6 = 0; v6 <= 1; v6++) {
        from.scope = 4;
        netLoopback(&from, v6, 7461);
        EXPECT(from.scope == 0);
    }
}

int main(void) {
    NetAddr a, b;
    char longHost[256 + 8];

    netInit();
    addresses();
    scopes();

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
    roundTrip("[fe80::1]:7461");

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
