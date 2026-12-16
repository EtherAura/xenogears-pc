/* The netplay menu's saved port and input delay (system/netplay_settings.c):
 * a value from settings.ini is clamped to the menu's widget ranges when it is
 * loaded (port 1024..65535, delay 1..8), and an unset or non-numeric one is
 * the default (7461, 3). */
#include <stdio.h>

#include "system/netplay_settings.h"

static int checks;
#include "test/check.h"

int main(void) {
    /* The ranges and defaults the menu's widgets use (ui/arena.cpp). */
    CHECK(NETPLAY_PORT_DEFAULT == 7461);
    CHECK(NETPLAY_PORT_MIN == 1024 && NETPLAY_PORT_MAX == 65535);
    CHECK(NETPLAY_DELAY_DEFAULT == 3);
    CHECK(NETPLAY_DELAY_MIN == 1 && NETPLAY_DELAY_MAX == 8);

    /* netplay_port. */
    CHECK(netplaySavedPort("80") == 1024);
    CHECK(netplaySavedPort("0") == 1024);
    CHECK(netplaySavedPort("70000") == 65535);
    CHECK(netplaySavedPort("abc") == 7461);
    CHECK(netplaySavedPort(NULL) == 7461);
    CHECK(netplaySavedPort("") == 7461);
    CHECK(netplaySavedPort("-5") == 1024);
    CHECK(netplaySavedPort("1024") == 1024);
    CHECK(netplaySavedPort("65535") == 65535);
    CHECK(netplaySavedPort("7462") == 7462);
    CHECK(netplaySavedPort("7462x") == 7461);
    CHECK(netplaySavedPort("99999999999999999999") == 7461);

    /* netplay_delay. */
    CHECK(netplaySavedDelay("0") == 1);
    CHECK(netplaySavedDelay("12") == 8);
    CHECK(netplaySavedDelay("50") == 8);
    CHECK(netplaySavedDelay("abc") == 3);
    CHECK(netplaySavedDelay(NULL) == 3);
    CHECK(netplaySavedDelay("") == 3);
    CHECK(netplaySavedDelay("-1") == 1);
    CHECK(netplaySavedDelay("1") == 1);
    CHECK(netplaySavedDelay("8") == 8);
    CHECK(netplaySavedDelay("5") == 5);

    printf("netplay_settingstest: %d checks passed\n", checks);
    return 0;
}
