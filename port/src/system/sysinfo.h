#ifndef PORT_SYSTEM_SYSINFO_H
#define PORT_SYSTEM_SYSINFO_H

/* What this copy of the port runs on: the operating system, the graphics chip
 * and its driver, one line each, for a bug report (the log's "ui: system:"
 * line, the diagnostic report) and for the menu's About. In English whatever
 * the menu's language; never the computer's name or its user's. */

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The system's name and version, worked out once: "Fedora Linux 42 (KDE Plasma Desktop Edition)",
 * "Windows 11 (build 26100)", "FreeBSD 15.0-RELEASE", "Google Pixel 9, Android 16". */
const char* sysinfoOs(void);

/* The device the game draws with and what its driver calls itself (sections.cpp sectionsVulkan). */
void sysinfoSetGpu(const char* gpu, const char* driver);
/* "AMD Radeon RX 7800 XT (RADV NAVI32), Vulkan 1.4.328"; "" while there is no device. */
const char* sysinfoGpu(void);
/* "radv, Mesa 25.3.1"; "" while there is no device. */
const char* sysinfoDriver(void);

/* All three in one line, "; " between them. */
void sysinfoLine(char* out, size_t size);

/* The system's name in the text of an os-release file (Linux): its PRETTY_NAME, with the VERSION_ID after it
 * when the name holds no number. 1 with it in out, cut to size bytes; 0, with "", when there is none. */
int sysinfoOsRelease(const char* text, char* out, size_t size);

#ifdef __cplusplus
}
#endif
#endif
