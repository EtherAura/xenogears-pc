/*
 * What this copy of the port runs on (sysinfo.h).
 */
#include "sysinfo.h"

#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__ANDROID__)
#include <sys/system_properties.h>
#elif !defined(__linux__)
#include <sys/utsname.h>
#endif

static char os[256], gpu[320], driver[320];

/* The value of `key` in an os-release file: KEY=value lines, a value in quotes or not, with a backslash before a
 * quote, $, ` or a backslash of its own. The last one counts, as for a shell. */
static int osReleaseValue(const char* text, const char* key, char* out, size_t size) {
    size_t length = strlen(key);
    out[0] = '\0';
    for (const char* line = text; line != NULL; line = strchr(line, '\n')) {
        if (*line == '\n') line++;
        if (strncmp(line, key, length) != 0 || line[length] != '=') continue;
        const char* p = line + length + 1;
        char quote = *p == '"' || *p == '\'' ? *p++ : '\0';
        size_t n = 0;
        for (; *p != '\0' && *p != '\r' && *p != '\n' && *p != quote; p++) {
            if (*p == '\\' && p[1] != '\0' && strchr("\"'$`\\", p[1]) != NULL) p++;
            if (n + 1 < size) out[n++] = *p;
        }
        out[n] = '\0';
    }
    return out[0] != '\0';
}

int sysinfoOsRelease(const char* text, char* out, size_t size) {
    char version[32];
    if (!osReleaseValue(text, "PRETTY_NAME", out, size)) return 0;
    /* Some names leave the version out: SteamOS, and the systems without numbered releases. */
    if (strpbrk(out, "0123456789") == NULL && osReleaseValue(text, "VERSION_ID", version, sizeof version)) {
        size_t n = strlen(out);
        snprintf(out + n, size - n, " %s", version);
    }
    return 1;
}

#if defined(_WIN32)
/* GetVersionEx tells a program the newest Windows its manifest names; ntdll's own function tells the real one,
 * and Wine's ntdll has a function more. */
static void osName(char* out, size_t size) {
    typedef LONG(WINAPI * GetVersionFn)(RTL_OSVERSIONINFOW*);
    typedef const char*(__cdecl * WineVersionFn)(void);
    HMODULE ntdll = GetModuleHandleA("ntdll.dll");
    GetVersionFn getVersion = ntdll != NULL ? (GetVersionFn)(void*)GetProcAddress(ntdll, "RtlGetVersion") : NULL;
    WineVersionFn wineVersion = ntdll != NULL ? (WineVersionFn)(void*)GetProcAddress(ntdll, "wine_get_version") : NULL;
    RTL_OSVERSIONINFOW v = {.dwOSVersionInfoSize = sizeof v};
    if (getVersion == NULL || getVersion(&v) != 0) {
        snprintf(out, size, "Windows");
    } else if (v.dwMajorVersion == 10) { /* Windows 11 is 10.0 too: its builds start at 22000 */
        snprintf(out, size, "Windows %d (build %lu)", v.dwBuildNumber >= 22000 ? 11 : 10, v.dwBuildNumber);
    } else {
        snprintf(out, size, "Windows %lu.%lu (build %lu)", v.dwMajorVersion, v.dwMinorVersion, v.dwBuildNumber);
    }
    if (wineVersion != NULL) {
        size_t n = strlen(out);
        snprintf(out + n, size - n, ", Wine %s", wineVersion());
    }
}
#elif defined(__ANDROID__)
static void osName(char* out, size_t size) {
    char maker[PROP_VALUE_MAX] = "", model[PROP_VALUE_MAX] = "", release[PROP_VALUE_MAX] = "";
    __system_property_get("ro.product.manufacturer", maker);
    __system_property_get("ro.product.model", model);
    __system_property_get("ro.build.version.release", release);
    snprintf(out, size, "%s %s, Android %s", maker, model, release);
}
#elif defined(__linux__)
/* In a container (a sandboxed app, Steam's runtime) /run/host has the real system's file. */
static void osName(char* out, size_t size) {
    static const char* const files[] = {"/run/host/os-release", "/etc/os-release", "/usr/lib/os-release"};
    for (size_t i = 0; i < sizeof files / sizeof files[0]; i++) {
        char text[4096];
        FILE* f = fopen(files[i], "rb");
        if (f == NULL) continue;
        text[fread(text, 1, sizeof text - 1, f)] = '\0';
        fclose(f);
        if (sysinfoOsRelease(text, out, size)) return;
    }
    snprintf(out, size, "Linux");
}
#else
static void osName(char* out, size_t size) {
    struct utsname u; /* its nodename, the computer's name, stays here */
    if (uname(&u) >= 0) snprintf(out, size, "%s %s", u.sysname, u.release);
}
#endif

const char* sysinfoOs(void) {
    if (os[0] == '\0') osName(os, sizeof os);
    return os;
}

/* A driver may answer in several lines: here in one, with one space for each run of blanks. */
static void oneLine(const char* text, char* out, size_t size) {
    size_t n = 0;
    for (; *text != '\0' && n + 1 < size; text++) {
        int blank = (unsigned char)*text <= ' ';
        if (!blank) out[n++] = *text;
        else if (n > 0 && out[n - 1] != ' ') out[n++] = ' ';
    }
    if (n > 0 && out[n - 1] == ' ') n--;
    out[n] = '\0';
}

void sysinfoSetGpu(const char* device, const char* itsDriver) {
    oneLine(device, gpu, sizeof gpu);
    oneLine(itsDriver, driver, sizeof driver);
}

const char* sysinfoGpu(void) {
    return gpu;
}

const char* sysinfoDriver(void) {
    return driver;
}

void sysinfoLine(char* out, size_t size) {
    snprintf(out, size, "%s%s%s%s%s", sysinfoOs(), gpu[0] ? "; " : "", gpu, driver[0] ? "; " : "", driver);
}
