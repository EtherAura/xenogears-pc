/* The safe start's marker and record (safestart.h, xg-m4i71): their text and what a start makes of them. */

#include "safestart.h"

#include <stdio.h>
#include <string.h>

static const char MAGIC[] = "xenogears safe start 1\n";

static int printable(const char* s) {
    for (; *s != '\0'; s++) {
        if ((unsigned char)*s < 0x20 || (unsigned char)*s >= 0x7f) return 0;
    }
    return 1;
}

size_t safeStartFormat(const SafeStartDevice* dev, int level, long process, char* out, size_t size) {
    if (level < 0 || level > SAFE_START_LOWEST || process < 1 || process > 999999999L ||
        memchr(dev->app, '\0', sizeof dev->app) == NULL || !printable(dev->app)) {
        return 0;
    }
    char uuid[33];
    for (int i = 0; i < 16; i++) snprintf(uuid + 2 * i, 3, "%02x", dev->uuid[i]);
    int n = snprintf(out, size, "%slevel=%d\nprocess=%ld\nvendor=0x%08x\ndevice=0x%08x\ndriver=0x%08x\nuuid=%s\napp=%s\n",
                     MAGIC, level, process, (unsigned)dev->vendorID, (unsigned)dev->deviceID,
                     (unsigned)dev->driverVersion, uuid, dev->app);
    if (n < 0 || (size_t)n >= size) return 0;
    return (size_t)n;
}

static int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* The line at *at that starts with key: its value [*value, *value + *length), and *at past its '\n'. */
static int line(const char** at, const char* end, const char* key, const char** value, size_t* length) {
    size_t k = strlen(key);
    if ((size_t)(end - *at) <= k || memcmp(*at, key, k) != 0) return 0;
    const char* v = *at + k;
    const char* nl = memchr(v, '\n', (size_t)(end - v));
    if (nl == NULL) return 0;
    *value = v;
    *length = (size_t)(nl - v);
    *at = nl + 1;
    return 1;
}

/* "0x" and one to eight hex digits. */
static int hex32(const char* v, size_t n, uint32_t* out) {
    if (n < 3 || n > 10 || v[0] != '0' || v[1] != 'x') return 0;
    uint32_t x = 0;
    for (size_t i = 2; i < n; i++) {
        int d = hexDigit(v[i]);
        if (d < 0) return 0;
        x = x << 4 | (uint32_t)d;
    }
    *out = x;
    return 1;
}

/* One to nine decimal digits, the first not 0. */
static int decimal(const char* v, size_t n, long* out) {
    if (n < 1 || n > 9 || v[0] == '0') return 0;
    long x = 0;
    for (size_t i = 0; i < n; i++) {
        if (v[i] < '0' || v[i] > '9') return 0;
        x = x * 10 + (v[i] - '0');
    }
    *out = x;
    return 1;
}

int safeStartParse(const char* text, size_t size, SafeStartDevice* dev, int* level, long* process) {
    if (text == NULL || size < sizeof MAGIC - 1 || memcmp(text, MAGIC, sizeof MAGIC - 1) != 0) return 0;
    const char* at = text + sizeof MAGIC - 1;
    const char* end = text + size;
    const char* v;
    size_t n;
    SafeStartDevice d;
    memset(&d, 0, sizeof d);
    if (!line(&at, end, "level=", &v, &n) || n != 1 || v[0] < '0' || v[0] > '0' + SAFE_START_LOWEST) return 0;
    int lv = v[0] - '0';
    long pid;
    if (!line(&at, end, "process=", &v, &n) || !decimal(v, n, &pid)) return 0;
    if (!line(&at, end, "vendor=", &v, &n) || !hex32(v, n, &d.vendorID)) return 0;
    if (!line(&at, end, "device=", &v, &n) || !hex32(v, n, &d.deviceID)) return 0;
    if (!line(&at, end, "driver=", &v, &n) || !hex32(v, n, &d.driverVersion)) return 0;
    if (!line(&at, end, "uuid=", &v, &n) || n != 32) return 0;
    for (int i = 0; i < 16; i++) {
        int hi = hexDigit(v[2 * i]), lo = hexDigit(v[2 * i + 1]);
        if (hi < 0 || lo < 0) return 0;
        d.uuid[i] = (uint8_t)(hi << 4 | lo);
    }
    if (!line(&at, end, "app=", &v, &n) || n >= sizeof d.app) return 0;
    memcpy(d.app, v, n);
    d.app[n] = '\0';
    if (at != end || !printable(d.app)) return 0;
    *dev = d;
    *level = lv;
    *process = pid;
    return 1;
}

int safeStartListed(const char* crashed, long process) {
    for (const char* at = crashed; at != NULL && *at != '\0';) {
        size_t n = strcspn(at, ",");
        long pid;
        if (decimal(at, n, &pid) && pid == process) return 1;
        at += n;
        if (*at == ',') at++;
    }
    return 0;
}

int safeStartSame(const SafeStartDevice* a, const SafeStartDevice* b) {
    return a->vendorID == b->vendorID && a->deviceID == b->deviceID && a->driverVersion == b->driverVersion &&
           memcmp(a->uuid, b->uuid, sizeof a->uuid) == 0 && strncmp(a->app, b->app, sizeof a->app) == 0;
}

SafeStartPlan safeStartDecide(const SafeStartDevice* dev, const char* marker, size_t markerSize, const char* record,
                              size_t recordSize, const char* crashed, int (*beside)(long process)) {
    SafeStartPlan p;
    memset(&p, 0, sizeof p);
    p.lastLevel = -1;
    SafeStartDevice d;
    int level = 0;
    long process = 0;
    /* The record's level, when it is this device's, driver's and app's. */
    int base = record != NULL && safeStartParse(record, recordSize, &d, &level, &process) && safeStartSame(&d, dev)
                   ? level : 0;
    process = 0;
    p.level = base;
    p.why = base > 0 ? SAFE_START_KEPT : SAFE_START_NORMAL;
    if (marker != NULL) {
        int ended = base; /* a marker that does not read: the last start's own level is not known, the record's is */
        int read = safeStartParse(marker, markerSize, &d, &level, &process);
        if (read && !safeStartSame(&d, dev)) {
            if (base == 0) p.why = SAFE_START_OTHER;
        } else if (read && beside != NULL && beside(process)) {
            p.lastLevel = level;
            p.lastProcess = process;
            p.why = SAFE_START_BESIDE;
        } else if (read && crashed != NULL && !safeStartListed(crashed, process)) {
            p.lastLevel = level;
            p.lastProcess = process;
            p.why = SAFE_START_STOPPED;
        } else {
            p.lastProcess = read ? process : 0;
            if (read) ended = level;
            p.lastLevel = ended;
            p.why = ended < SAFE_START_LOWEST ? SAFE_START_CRASHED : SAFE_START_BOTTOM;
            int next = ended < SAFE_START_LOWEST ? ended + 1 : SAFE_START_LOWEST;
            p.level = next > base ? next : base;
        }
    }
    p.keep = p.level > 0;
    p.forget = !p.keep && record != NULL;
    return p;
}
