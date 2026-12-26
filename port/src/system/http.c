/* One HTTPS request (http.h). Each platform has its own perform(): it sets the
 * answer's status and hands the body to take(), in pieces or at once, and asks
 * cancelled() about ten times a second.
 *
 * libcurl's option numbers are its public ABI (curl/curl.h, curl/multi.h),
 * written out so that no build needs its headers. */

#include <SDL3/SDL.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "system/env.h"
#include "system/http.h"

typedef struct {
    const HttpRequest* r;
    HttpAnswer* a;
    char* why;
    size_t whySize;
    uint64_t got; /* body bytes taken so far */
    int stopped;  /* limit exceeded, out of memory, or piece said stop */
} Exchange;

static void say(Exchange* x, const char* fmt, ...) {
    if (x->why == NULL || x->whySize == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(x->why, x->whySize, fmt, ap);
    va_end(ap);
}

static int cancelled(Exchange* x) {
    return x->r->cancelled != NULL && x->r->cancelled(x->r->user);
}

/* Some of the answer's body: 0 when the request is to end there. */
static int take(Exchange* x, const uint8_t* data, size_t n) {
    HttpAnswer* a = x->a;
    if (n == 0) return 1;
    if (n > x->r->limit || x->got > x->r->limit - n) {
        say(x, "longer than %llu bytes", (unsigned long long)x->r->limit);
        x->stopped = 1;
    } else if (x->r->piece != NULL) {
        x->got += n;
        x->stopped = !x->r->piece(x->r->user, a->status, data, n);
    } else {
        uint8_t* bytes = (uint8_t*)SDL_realloc(a->bytes, a->size + n + 1);
        if (bytes == NULL) {
            say(x, "no memory for the answer");
            x->stopped = 1;
        } else {
            memcpy(bytes + a->size, data, n);
            a->bytes = bytes;
            a->size += n;
            x->got += n;
            bytes[a->size] = 0;
        }
    }
    return !x->stopped;
}

static int isPost(const HttpRequest* r) {
    return strcmp(r->method, "POST") == 0;
}

static int followRedirects(const HttpRequest* r) {
    return r->redirects && !isPost(r);
}

/* The tests' own server: plain http, to this machine alone. */
static int localTest(const char* url) {
    static const char LOCAL[] = "http://127.0.0.1:";
    if (!envTestFlagOf(SDL_getenv("XG_HTTP_LOCAL")) || strncmp(url, LOCAL, sizeof LOCAL - 1) != 0) return 0;
    const char* p = url + sizeof LOCAL - 1;
    int digits = 0;
    while (*p >= '0' && *p <= '9' && digits < 5) {
        p++;
        digits++;
    }
    return digits > 0 && (*p == '/' || *p == '\0');
}

#if defined(_WIN32)

#include <windows.h>
#include <winhttp.h>

#ifndef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
#define WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY 4 /* Windows 8.1 and later */
#endif

/* What a request's steps write from WinHTTP's threads. It lives until the request's handle has closed, which can be
 * after httpSend has returned: a cancelled step ends by itself then. */
typedef struct {
    SDL_Semaphore* ended; /* the step under way has */
    DWORD error, got;     /* its result: 0 or its error, and a read's bytes */
    uint8_t chunk[16384];
    uint8_t body[];       /* the request's */
} Steps;

static void CALLBACK stepEnded(HINTERNET handle, DWORD_PTR user, DWORD what, LPVOID info, DWORD n) {
    Steps* s = (Steps*)user;
    (void)handle;
    switch (what) {
    case WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING: /* the last call */
        SDL_DestroySemaphore(s->ended);
        SDL_free(s);
        return;
    case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR:
        s->error = ((const WINHTTP_ASYNC_RESULT*)info)->dwError;
        break;
    case WINHTTP_CALLBACK_STATUS_READ_COMPLETE:
        s->got = n;
        break;
    case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE:
    case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE:
        break;
    default:
        return;
    }
    SDL_SignalSemaphore(s->ended);
}

static int failed(Exchange* x, const char* what, DWORD error) {
    say(x, "%s failed (WinHTTP error %lu)", what, (unsigned long)error);
    return 0;
}

/* The step just begun (begun: WinHTTP's answer to that) waited for: 1, or 0 with why. */
static int finish(Exchange* x, Steps* s, BOOL begun, const char* what) {
    if (!begun) return failed(x, what, GetLastError());
    do {
        if (cancelled(x)) return 0;
    } while (!SDL_WaitSemaphoreTimeout(s->ended, 100));
    return s->error == 0 ? 1 : failed(x, what, s->error);
}

/* The request's handle with its Steps, which its closing frees; NULL with why. */
static HINTERNET openRequest(Exchange* x, HINTERNET connection, const wchar_t* path, int secure, Steps** steps) {
    const HttpRequest* r = x->r;
    HINTERNET req = WinHttpOpenRequest(connection, isPost(r) ? L"POST" : L"GET", path, NULL, WINHTTP_NO_REFERER,
                                       WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0);
    if (req == NULL) {
        failed(x, "WinHttpOpenRequest", GetLastError());
        return NULL;
    }
    Steps* s = (Steps*)SDL_calloc(1, sizeof *s + r->bodySize);
    if (s != NULL) s->ended = SDL_CreateSemaphore(0);
    if (s == NULL || s->ended == NULL ||
        !WinHttpSetOption(req, WINHTTP_OPTION_CONTEXT_VALUE, &s, sizeof s) ||
        WinHttpSetStatusCallback(req, stepEnded, WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS | WINHTTP_CALLBACK_FLAG_HANDLES,
                                 0) == WINHTTP_INVALID_STATUS_CALLBACK) {
        failed(x, "the request's setup", GetLastError());
        if (s != NULL) SDL_DestroySemaphore(s->ended);
        SDL_free(s);
        WinHttpCloseHandle(req);
        return NULL;
    }
    if (r->bodySize > 0) memcpy(s->body, r->body, r->bodySize);
    /* Redirects are followed for GET, never from https to http, or not at all. */
    DWORD policy = followRedirects(r) ? WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP
                                      : WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    WinHttpSetOption(req, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof policy);
    DWORD maxRedirects = 5;
    WinHttpSetOption(req, WINHTTP_OPTION_MAX_HTTP_AUTOMATIC_REDIRECTS, &maxRedirects, sizeof maxRedirects);
    *steps = s;
    return req;
}

/* The request sent and its answer read: 1, or 0 with why. */
static int converse(Exchange* x, HINTERNET req, Steps* s) {
    const HttpRequest* r = x->r;
    wchar_t type[160] = L"Content-Type: ";
    LPCWSTR headers = WINHTTP_NO_ADDITIONAL_HEADERS;
    if (isPost(r)) {
        size_t at = wcslen(type);
        if (MultiByteToWideChar(CP_UTF8, 0, r->type, -1, type + at, (int)(SDL_arraysize(type) - at)) == 0) {
            return failed(x, "the Content-Type", GetLastError());
        }
        headers = type;
    }
    if (!finish(x, s, WinHttpSendRequest(req, headers, headers != NULL ? (DWORD)-1L : 0,
                                         r->bodySize > 0 ? s->body : WINHTTP_NO_REQUEST_DATA, (DWORD)r->bodySize,
                                         (DWORD)r->bodySize, (DWORD_PTR)s), "the request") ||
        !finish(x, s, WinHttpReceiveResponse(req, NULL), "the response")) {
        return 0;
    }
    DWORD status = 0, size = sizeof status;
    if (!WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                             &status, &size, WINHTTP_NO_HEADER_INDEX)) {
        return failed(x, "the status", GetLastError());
    }
    x->a->status = (int)status;
    DWORD announced = 0;
    size = sizeof announced;
    if (!WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                             &announced, &size, WINHTTP_NO_HEADER_INDEX)) {
        announced = 0; /* not said */
    }
    do {
        if (!finish(x, s, WinHttpReadData(req, s->chunk, sizeof s->chunk, NULL), "reading the body")) return 0;
        if (!take(x, s->chunk, s->got)) return 0;
    } while (s->got > 0);
    if (r->piece == NULL && x->a->size < announced) { /* WinHTTP: an end as any other */
        say(x, "the connection broke off after %llu of %lu bytes", (unsigned long long)x->a->size,
            (unsigned long)announced);
        return 0;
    }
    return 1;
}

static int perform(Exchange* x) {
    const HttpRequest* r = x->r;
    wchar_t url[1024], agent[256], host[256], path[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, r->url, -1, url, SDL_arraysize(url)) == 0) {
        say(x, "the URL is too long");
        return 0;
    }
    if (MultiByteToWideChar(CP_UTF8, 0, r->agent, -1, agent, SDL_arraysize(agent)) == 0) {
        say(x, "the User-Agent is too long");
        return 0;
    }
    URL_COMPONENTS parts;
    memset(&parts, 0, sizeof parts);
    parts.dwStructSize = sizeof parts;
    parts.lpszHostName = host;
    parts.dwHostNameLength = SDL_arraysize(host);
    parts.lpszUrlPath = path; /* and its query, which gets no buffer of its own */
    parts.dwUrlPathLength = SDL_arraysize(path);
    if (!WinHttpCrackUrl(url, 0, 0, &parts) || (parts.nScheme != INTERNET_SCHEME_HTTPS && !localTest(r->url))) {
        say(x, "not an https URL");
        return 0;
    }
    HINTERNET session = WinHttpOpen(agent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                    WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC);
    if (session == NULL) { /* before Windows 8.1 */
        session = WinHttpOpen(agent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS,
                              WINHTTP_FLAG_ASYNC);
    }
    if (session == NULL) return failed(x, "WinHttpOpen", GetLastError());
    /* Resolving and connecting 15 s each, sending 30 s; each read 30 s, or 60 s for a download. */
    WinHttpSetTimeouts(session, 15000, 15000, 30000, r->download ? 60000 : 30000);
    int whole = 0;
    HINTERNET connection = WinHttpConnect(session, host, parts.nPort, 0);
    if (connection == NULL) {
        failed(x, "WinHttpConnect", GetLastError());
    } else {
        Steps* steps;
        HINTERNET req = openRequest(x, connection, path, parts.nScheme == INTERNET_SCHEME_HTTPS, &steps);
        if (req != NULL) {
            whole = converse(x, req, steps);
            WinHttpCloseHandle(req);
        }
        WinHttpCloseHandle(connection);
    }
    WinHttpCloseHandle(session);
    return whole;
}

int httpReady(const char** name) {
    if (name != NULL) *name = "WinHTTP";
    return 1;
}

#elif defined(__ANDROID__)

#include <jni.h>

/* The Java exception pending, taken: its text (its toString) as why. 0 when there is none. */
static int thrown(Exchange* x, JNIEnv* env) {
    jthrowable e = (*env)->ExceptionOccurred(env);
    if (e == NULL) return 0;
    (*env)->ExceptionClear(env);
    say(x, "the request failed");
    jclass c = (*env)->GetObjectClass(env, e);
    jmethodID toString = (*env)->GetMethodID(env, c, "toString", "()Ljava/lang/String;");
    jstring s = toString != NULL ? (jstring)(*env)->CallObjectMethod(env, e, toString) : NULL;
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    const char* text = s != NULL ? (*env)->GetStringUTFChars(env, s, NULL) : NULL;
    if (text != NULL) {
        say(x, "%s", text);
        (*env)->ReleaseStringUTFChars(env, s, text);
    }
    return 1;
}

/* The request made on a thread of its own by the activity (an XgHttp), or NULL with why. */
static jobject startRequest(Exchange* x, JNIEnv* env, jobject activity) {
    const HttpRequest* r = x->r;
    jclass c = (*env)->GetObjectClass(env, activity);
    jmethodID http = (*env)->GetMethodID(env, c, "http",
        "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;[BIZZ)"
        "Lio/github/etheraura/xgport/XgHttp;");
    if (http == NULL) {
        thrown(x, env);
        return NULL;
    }
    jstring type = NULL;
    jbyteArray body = NULL;
    if (isPost(r)) {
        type = (*env)->NewStringUTF(env, r->type != NULL ? r->type : "application/octet-stream");
        body = (*env)->NewByteArray(env, (jsize)r->bodySize);
        if (body != NULL && r->bodySize > 0) {
            (*env)->SetByteArrayRegion(env, body, 0, (jsize)r->bodySize, (const jbyte*)r->body);
        }
    }
    jstring method = (*env)->NewStringUTF(env, r->method);
    jstring url = (*env)->NewStringUTF(env, r->url);
    jstring agent = (*env)->NewStringUTF(env, r->agent);
    if (thrown(x, env)) return NULL; /* no memory for one of them */
    jint limit = r->limit > 0x7fffffff ? 0x7fffffff : (jint)r->limit;
    jobject request = (*env)->CallObjectMethod(env, activity, http, method, url, agent, type, body, limit,
                                               (jboolean)(followRedirects(r) != 0), (jboolean)(localTest(r->url) != 0));
    return thrown(x, env) ? NULL : request;
}

/* The ended request's answer, the whole body at once: 1, or 0 with why. */
static int readAnswer(Exchange* x, JNIEnv* env, jobject request, jclass c) {
    x->a->status = (*env)->GetIntField(env, request, (*env)->GetFieldID(env, c, "status", "I"));
    jstring why = (jstring)(*env)->GetObjectField(env, request, (*env)->GetFieldID(env, c, "why", "Ljava/lang/String;"));
    if (why != NULL) {
        const char* text = (*env)->GetStringUTFChars(env, why, NULL);
        say(x, "%s", text != NULL ? text : "the request failed");
        if (text != NULL) (*env)->ReleaseStringUTFChars(env, why, text);
        return 0;
    }
    jbyteArray body = (jbyteArray)(*env)->GetObjectField(env, request, (*env)->GetFieldID(env, c, "answer", "[B"));
    if (body == NULL) {
        say(x, "the request gave no body");
        return 0;
    }
    jsize n = (*env)->GetArrayLength(env, body);
    jbyte* bytes = (*env)->GetByteArrayElements(env, body, NULL);
    if (bytes == NULL) {
        thrown(x, env);
        return 0;
    }
    int whole = take(x, (const uint8_t*)bytes, (size_t)n);
    (*env)->ReleaseByteArrayElements(env, body, bytes, JNI_ABORT);
    return whole;
}

static int perform(Exchange* x) {
    JNIEnv* env = (JNIEnv*)SDL_GetAndroidJNIEnv(); /* attaches this thread */
    if (env == NULL || (*env)->PushLocalFrame(env, 32) != 0) {
        say(x, "no Java on this thread");
        return 0;
    }
    int whole = 0;
    jobject activity = (jobject)SDL_GetAndroidActivity();
    jobject request = activity != NULL ? startRequest(x, env, activity) : NULL;
    if (activity == NULL) say(x, "no activity");
    if (request != NULL) {
        jclass c = (*env)->GetObjectClass(env, request);
        jmethodID ended = (*env)->GetMethodID(env, c, "ended", "(I)Z");
        int going;
        do {
            going = !cancelled(x);
        } while (going && !(*env)->CallBooleanMethod(env, request, ended, (jint)100));
        if (going) {
            whole = readAnswer(x, env, request, c);
        } else {
            (*env)->CallVoidMethod(env, request, (*env)->GetMethodID(env, c, "cancel", "()V"));
        }
    }
    (*env)->PopLocalFrame(env, NULL);
    return whole;
}

int httpReady(const char** name) {
    if (name != NULL) *name = "Android HttpURLConnection";
    return 1;
}

#else

/* libcurl's public ABI (curl/curl.h, curl/multi.h): option numbers are a type's base plus the option's own. */
enum {
    CURLOPT_TIMEOUT = 13,
    CURLOPT_LOW_SPEED_LIMIT = 19,
    CURLOPT_LOW_SPEED_TIME = 20,
    CURLOPT_POST = 47,
    CURLOPT_FOLLOWLOCATION = 52,
    CURLOPT_POSTFIELDSIZE = 60,
    CURLOPT_MAXREDIRS = 68,
    CURLOPT_CONNECTTIMEOUT = 78,
    CURLOPT_NOSIGNAL = 99,
    CURLOPT_PROTOCOLS = 181,       /* before 7.85.0; CURLPROTO_HTTPS = 1 << 1 */
    CURLOPT_REDIR_PROTOCOLS = 182, /* the same */
    CURLOPT_WRITEDATA = 10001,
    CURLOPT_URL = 10002,
    CURLOPT_ERRORBUFFER = 10010,
    CURLOPT_POSTFIELDS = 10015,
    CURLOPT_USERAGENT = 10018,
    CURLOPT_HTTPHEADER = 10023,
    CURLOPT_PROTOCOLS_STR = 10318,       /* 7.85.0 */
    CURLOPT_REDIR_PROTOCOLS_STR = 10319, /* 7.85.0 */
    CURLOPT_WRITEFUNCTION = 20011,
    CURLINFO_RESPONSE_CODE = 0x200002,
    CURLE_OK = 0,
    CURLM_OK = 0,
    CURLMSG_DONE = 1,
    CURL_GLOBAL_DEFAULT = 3,
    CURL_ERROR_SIZE = 256,
    CURLPROTO_HTTP = 1 << 0,
    CURLPROTO_HTTPS = 1 << 1,
};

typedef void CURL;
typedef void CURLM;
struct curl_slist;
typedef struct {
    int msg; /* CURLMSG_DONE: data.result is the transfer's CURLcode */
    CURL* easy_handle;
    union {
        void* whatever;
        int result;
    } data;
} CURLMsg;

static struct {
    SDL_InitState tried;
    SDL_SharedObject* lib;
    int (*globalInit)(long flags);
    CURL* (*init)(void);
    int (*setopt)(CURL* curl, int option, ...);
    int (*getinfo)(CURL* curl, int info, ...);
    void (*cleanup)(CURL* curl);
    const char* (*strerror)(int code);
    const char* (*version)(void);
    struct curl_slist* (*slistAppend)(struct curl_slist* list, const char* text);
    void (*slistFree)(struct curl_slist* list);
    /* The multi interface: each int is a CURLMcode. extra (a struct curl_waitfd array) is always NULL here. */
    CURLM* (*multiInit)(void);
    int (*multiAdd)(CURLM* multi, CURL* curl);
    int (*multiRemove)(CURLM* multi, CURL* curl);
    int (*multiPerform)(CURLM* multi, int* running);
    int (*multiPoll)(CURLM* multi, void* extra, unsigned extraCount, int ms, int* ready); /* 7.66.0; else NULL */
    int (*multiWait)(CURLM* multi, void* extra, unsigned extraCount, int ms, int* ready);
    CURLMsg* (*multiInfo)(CURLM* multi, int* left);
    int (*multiCleanup)(CURLM* multi);
    const char* (*multiStrerror)(int code);
    char name[160];
} C;

static void loadCurl(void) {
#ifdef __APPLE__
    static const char* const NAMES[] = {"libcurl.4.dylib", "/usr/lib/libcurl.4.dylib"};
#else
    static const char* const NAMES[] = {"libcurl.so.4", "libcurl-gnutls.so.4"};
#endif
    for (size_t i = 0; i < SDL_arraysize(NAMES) && C.lib == NULL; i++) C.lib = SDL_LoadObject(NAMES[i]);
    if (C.lib == NULL) {
        snprintf(C.name, sizeof C.name, "no libcurl (%s) on this system", NAMES[0]);
        return;
    }
#define SYM(field, symbol) *(void**)&C.field = (void*)SDL_LoadFunction(C.lib, symbol)
    SYM(globalInit, "curl_global_init");
    SYM(init, "curl_easy_init");
    SYM(setopt, "curl_easy_setopt");
    SYM(getinfo, "curl_easy_getinfo");
    SYM(cleanup, "curl_easy_cleanup");
    SYM(strerror, "curl_easy_strerror");
    SYM(version, "curl_version");
    SYM(slistAppend, "curl_slist_append");
    SYM(slistFree, "curl_slist_free_all");
    SYM(multiInit, "curl_multi_init");
    SYM(multiAdd, "curl_multi_add_handle");
    SYM(multiRemove, "curl_multi_remove_handle");
    SYM(multiPerform, "curl_multi_perform");
    SYM(multiPoll, "curl_multi_poll");
    SYM(multiWait, "curl_multi_wait");
    SYM(multiInfo, "curl_multi_info_read");
    SYM(multiCleanup, "curl_multi_cleanup");
    SYM(multiStrerror, "curl_multi_strerror");
#undef SYM
    if (C.globalInit == NULL || C.init == NULL || C.setopt == NULL || C.getinfo == NULL || C.cleanup == NULL ||
        C.strerror == NULL || C.version == NULL || C.slistAppend == NULL || C.slistFree == NULL ||
        C.multiInit == NULL || C.multiAdd == NULL || C.multiRemove == NULL || C.multiPerform == NULL ||
        C.multiWait == NULL || C.multiInfo == NULL || C.multiCleanup == NULL || C.multiStrerror == NULL ||
        C.globalInit(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
        snprintf(C.name, sizeof C.name, "libcurl is not usable");
        SDL_UnloadObject(C.lib);
        C.lib = NULL;
        return;
    }
    snprintf(C.name, sizeof C.name, "%s", C.version());
}

typedef struct {
    Exchange* x;
    CURL* curl;
} Transfer;

static size_t curlWrite(const char* data, size_t size, size_t count, void* user) {
    Transfer* t = (Transfer*)user;
    size_t n = size * count;
    long status = 0;
    C.getinfo(t->curl, CURLINFO_RESPONSE_CODE, &status);
    t->x->a->status = (int)status;
    return take(t->x, (const uint8_t*)data, n) ? n : 0; /* 0: CURLE_WRITE_ERROR */
}

/* Until libcurl has something to do, at most 100 ms: a CURLMcode. curl_multi_wait returns at once when there is
 * no descriptor to wait on, so nothing ready is followed by a short sleep. */
static int waitForMore(CURLM* multi) {
    int ready = 0;
    if (C.multiPoll != NULL) return C.multiPoll(multi, NULL, 0, 100, &ready);
    int m = C.multiWait(multi, NULL, 0, 80, &ready);
    if (m == CURLM_OK && ready == 0) SDL_Delay(20);
    return m;
}

/* The transfer has ended: its CURLcode, or -1 with why. */
static int transferResult(CURLM* multi, CURL* curl, Exchange* x) {
    int left = 0;
    for (CURLMsg* msg; (msg = C.multiInfo(multi, &left)) != NULL;) {
        if (msg->msg == CURLMSG_DONE && msg->easy_handle == curl) return msg->data.result;
    }
    say(x, "libcurl gave no result");
    return -1;
}

/* curl's transfer, step by step, so that this thread sees a cancel between two steps, also while libcurl connects
 * (it calls no progress callback then). Its CURLcode, or -1 with why: cancelled, or the multi interface failed. One
 * that has ended keeps its result: nothing is looked at after that. */
static int transfer(CURLM* multi, CURL* curl, Exchange* x) {
    int code = -1;
    int m = C.multiAdd(multi, curl);
    int added = m == CURLM_OK;
    while (m == CURLM_OK && !cancelled(x)) {
        int running = 0;
        m = C.multiPerform(multi, &running);
        if (m != CURLM_OK) break;
        if (running == 0) {
            code = transferResult(multi, curl, x);
            break;
        }
        m = waitForMore(multi);
    }
    if (m != CURLM_OK) say(x, "the request failed: %s", C.multiStrerror(m));
    if (added) C.multiRemove(multi, curl);
    return code;
}

/* The body, with its type's header: that header's list, to be freed after the transfer. */
static struct curl_slist* setPost(CURL* curl, const HttpRequest* r) {
    char type[160];
    snprintf(type, sizeof type, "Content-Type: %s", r->type);
    struct curl_slist* headers = C.slistAppend(NULL, type);
    C.setopt(curl, CURLOPT_POST, 1L);
    C.setopt(curl, CURLOPT_POSTFIELDSIZE, (long)r->bodySize);
    C.setopt(curl, CURLOPT_POSTFIELDS, r->body != NULL ? r->body : ""); /* NULL: libcurl would read stdin */
    C.setopt(curl, CURLOPT_HTTPHEADER, headers);
    return headers;
}

static int perform(Exchange* x) {
    const HttpRequest* r = x->r;
    CURL* curl = C.init();
    if (curl == NULL) {
        say(x, "curl_easy_init failed");
        return 0;
    }
    CURLM* multi = C.multiInit();
    if (multi == NULL) {
        say(x, "curl_multi_init failed");
        C.cleanup(curl);
        return 0;
    }
    char error[CURL_ERROR_SIZE] = "";
    Transfer t = {x, curl};
    int local = localTest(r->url);
    int follow = followRedirects(r);
    struct curl_slist* headers = isPost(r) ? setPost(curl, r) : NULL;
    C.setopt(curl, CURLOPT_URL, r->url);
    C.setopt(curl, CURLOPT_USERAGENT, r->agent);
    C.setopt(curl, CURLOPT_NOSIGNAL, 1L); /* a thread of its own: no SIGALRM for its timeouts */
    C.setopt(curl, CURLOPT_FOLLOWLOCATION, follow ? 1L : 0L);
    C.setopt(curl, CURLOPT_MAXREDIRS, 5L);
    C.setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
    if (r->download) { /* as long as it takes, while it moves */
        C.setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);
        C.setopt(curl, CURLOPT_LOW_SPEED_TIME, 30L);
    } else {
        C.setopt(curl, CURLOPT_TIMEOUT, 30L);
    }
    C.setopt(curl, CURLOPT_ERRORBUFFER, error);
    C.setopt(curl, CURLOPT_WRITEFUNCTION, curlWrite);
    C.setopt(curl, CURLOPT_WRITEDATA, &t);
    if (C.setopt(curl, CURLOPT_PROTOCOLS_STR, local ? "http" : "https") != CURLE_OK ||
        C.setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, local ? "http" : "https") != CURLE_OK) {
        long protocol = local ? CURLPROTO_HTTP : CURLPROTO_HTTPS; /* a libcurl before 7.85.0 */
        C.setopt(curl, CURLOPT_PROTOCOLS, protocol);
        C.setopt(curl, CURLOPT_REDIR_PROTOCOLS, protocol);
    }
    int code = transfer(multi, curl, x);
    long status = 0;
    C.getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    /* A redirect that led nowhere is no answer. */
    x->a->status = (code == CURLE_OK || !follow || status < 300 || status > 399) ? (int)status : 0;
    C.cleanup(curl); /* transfer has taken it out of multi */
    C.multiCleanup(multi);
    C.slistFree(headers);
    if (code == CURLE_OK) return 1;
    if (code > 0 && !x->stopped) say(x, "%s", error[0] ? error : C.strerror(code)); /* else the reason is there */
    return 0;
}

int httpReady(const char** name) {
    if (SDL_ShouldInit(&C.tried)) { /* two threads' first requests: one loads it, the other waits */
        loadCurl();
        SDL_SetInitialized(&C.tried, true);
    }
    if (name != NULL) *name = C.name;
    return C.lib != NULL;
}

#endif

int httpSend(const HttpRequest* r, HttpAnswer* a, char* why, size_t whySize) {
    Exchange x = {r, a, why, whySize, 0, 0};
    const char* name;
    memset(a, 0, sizeof *a);
    say(&x, "%s", "");
    if (!cancelled(&x)) {
        if (!httpReady(&name)) {
            say(&x, "%s", name);
            return 0;
        }
        if (perform(&x)) return 1;
    }
    if (why != NULL && whySize > 0 && why[0] == '\0') say(&x, "stopped"); /* cancelled or piece gave no reason */
    httpAnswerFree(a);
    return 0;
}

void httpAnswerFree(HttpAnswer* a) {
    SDL_free(a->bytes);
    a->bytes = NULL;
    a->size = 0;
}
