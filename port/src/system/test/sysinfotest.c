/* What this copy runs on (system/sysinfo.h): a Linux system's name out of its os-release file, whichever way
 * the file quotes it, and the system, the graphics chip and its driver as the log and a bug report give them,
 * always one line. */
#include <stdio.h>
#include <string.h>

#include "system/sysinfo.h"

static int checks, failures;
#include "test/check.h"

static char name[64];

/* 1 when an os-release file with this text gives this name. */
static int gives(const char* text, const char* expected) {
    int found = sysinfoOsRelease(text, name, sizeof name);
    return found == (expected[0] != '\0') && strcmp(name, expected) == 0;
}

static void osRelease(void) {
    EXPECTF(gives("NAME=\"Fedora Linux\"\nVERSION_ID=42\n"
                  "PRETTY_NAME=\"Fedora Linux 42 (KDE Plasma Desktop Edition)\"\nID=fedora\n",
                  "Fedora Linux 42 (KDE Plasma Desktop Edition)"), "%s", name);
    EXPECTF(gives("PRETTY_NAME='Debian GNU/Linux 13 (trixie)'\n", "Debian GNU/Linux 13 (trixie)"), "%s", name);
    EXPECTF(gives("ID=test\r\nPRETTY_NAME=Test-1\r\n", "Test-1"), "%s", name);
    EXPECTF(gives("PRETTY_NAME=\"The \\\"New\\\" \\$ystem \\\\ \\`2\\`\"\n", "The \"New\" $ystem \\ `2`"), "%s", name);
    EXPECTF(gives("PRETTY_NAME=\"Not \\closed 3\nID=test\n", "Not \\closed 3"), "%s", name);
    EXPECTF(gives("PRETTY_NAME=\"First 1\"\nPRETTY_NAME=\"Last 2\"", "Last 2"), "%s", name);
    /* the version after a name without one */
    EXPECTF(gives("PRETTY_NAME=\"SteamOS\"\nVERSION_ID=3.8.14\n", "SteamOS 3.8.14"), "%s", name);
    EXPECTF(gives("\nPRETTY_NAME=\"Arch Linux\"\nBUILD_ID=rolling\n", "Arch Linux"), "%s", name);
    /* no name */
    EXPECTF(gives("NAME=Linux\nVERSION_ID=1\n", ""), "%s", name);
    EXPECTF(gives("#PRETTY_NAME=\"One 1\"\nMY_PRETTY_NAME=\"Two 2\"\nPRETTY_NAMES=\"Three 3\"\nPRETTY_NAME", ""), "%s", name);
    EXPECTF(gives("PRETTY_NAME=\"\"\n", ""), "%s", name);
    EXPECTF(gives("", ""), "%s", name);
    /* no more than fits */
    char small[8];
    EXPECT(sysinfoOsRelease("PRETTY_NAME=\"Longer than that\"\nVERSION_ID=9\n", small, sizeof small) == 1);
    EXPECTF(strcmp(small, "Longer ") == 0, "%s", small);
}

static void oneLine(void) {
    char line[1024], expected[1024];
    EXPECT(sysinfoOs()[0] != '\0' && strchr(sysinfoOs(), '\n') == NULL);
    EXPECT(sysinfoOs() == sysinfoOs());
    EXPECT(sysinfoGpu()[0] == '\0' && sysinfoDriver()[0] == '\0');
    sysinfoLine(line, sizeof line);
    EXPECTF(strcmp(line, sysinfoOs()) == 0, "%s", line);

    sysinfoSetGpu("Test GPU, Vulkan 1.4.328", "A driver\r\nBuild: 1, 2\n\n  Date: 3 \n");
    EXPECTF(strcmp(sysinfoGpu(), "Test GPU, Vulkan 1.4.328") == 0, "%s", sysinfoGpu());
    EXPECTF(strcmp(sysinfoDriver(), "A driver Build: 1, 2 Date: 3") == 0, "%s", sysinfoDriver());
    sysinfoLine(line, sizeof line);
    snprintf(expected, sizeof expected, "%s; Test GPU, Vulkan 1.4.328; A driver Build: 1, 2 Date: 3", sysinfoOs());
    EXPECTF(strcmp(line, expected) == 0, "%s", line);
    printf("this system: %s\n", sysinfoOs());
}

int main(void) {
    osRelease();
    oneLine();
    printf("%d checks, %d failed\n", checks, failures);
    return failures != 0;
}
