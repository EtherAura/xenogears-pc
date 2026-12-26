#ifndef PORT_SYSTEM_HTTP_H
#define PORT_SYSTEM_HTTP_H

/* One HTTPS request through the system's own HTTPS, never a TLS library of ours:
 *
 *   Windows   WinHTTP (winhttp.dll), the system's proxy settings
 *   Android   Java's HttpURLConnection (XgHttp.java, made by the activity)
 *   others    libcurl, loaded when first needed: none installed, no requests
 *
 * The server's certificate is checked by the system. An address is https only;
 * with XG_HTTP_LOCAL set, which a build with the test hooks alone reads
 * (system/env.h), http://127.0.0.1 is taken too, for the tests' own server.
 *
 * What is sent is what the request says and what every HTTP client sends (Host,
 * Accept): nothing about the player or this machine. A request gives up after
 * 15 s without a connection, and with no answer after 30 s (a download: only
 * when it stalls).
 *
 * httpSend blocks: call it on a thread of its own, never the game's (on Android
 * its Java calls must not run on the game's stack: gamestack.h). */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char* method; /* "GET" or "POST" */
    const char* url;
    const char* agent;  /* the User-Agent */
    const char* type;   /* a POST's body: its Content-Type, its bytes and their number */
    const void* body;
    size_t bodySize;
    uint64_t limit;     /* the most bytes the answer's body may have (0: no body) */
    int redirects;      /* 1: a GET's redirects are followed (to https only); 0: a redirect is an answer as any other */
    int download;       /* 1: as long as it takes, while it moves */
    /* Asked about ten times a second: not 0 ends the request within that time (a libcurl that looks a name up on a
     * thread of its own may wait for that thread). NULL: it runs to its end. */
    int (*cancelled)(void* user);
    /* Takes the body piece by piece, with the answer's status, instead of the answer's bytes; 0 ends the
     * request. More than limit bytes still ends the request, and piece checks itself whether all came: a
     * connection that breaks off can look like the body's end (Windows). NULL: the whole body comes in the
     * answer. */
    int (*piece)(void* user, int status, const uint8_t* data, size_t n);
    void* user;         /* both functions' */
} HttpRequest;

typedef struct {
    int status;     /* 200, 404 ...; 0: no answer came */
    uint8_t* bytes; /* the body, whatever the status, then a 0 that size does not count; NULL: none */
    size_t size;
} HttpAnswer;

/* The request made: 1 with the whole answer, whatever its status, or 0 with the reason in why. Then the status is
 * kept when it had come, never a part of the body. cancelled and piece may write why themselves ("stopped"
 * otherwise). httpAnswerFree afterwards, in both cases. */
int httpSend(const HttpRequest* r, HttpAnswer* a, char* why, size_t whySize);
void httpAnswerFree(HttpAnswer* a);

/* This system can make requests (1); name: with what ("WinHTTP", "libcurl/8.11.1 ..."), or why it cannot. */
int httpReady(const char** name);

#ifdef __cplusplus
}
#endif

#endif /* PORT_SYSTEM_HTTP_H */
