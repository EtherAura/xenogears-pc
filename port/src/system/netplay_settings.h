/* The netplay menu's saved settings (settings.ini's netplay_port and
 * netplay_delay) brought into the ranges the menu's widgets allow when they
 * are loaded, so a value edited by hand never reaches a session unchecked. */
#ifndef PORT_SYSTEM_NETPLAY_SETTINGS_H
#define PORT_SYSTEM_NETPLAY_SETTINGS_H

#ifdef __cplusplus
extern "C" {
#endif

#define NETPLAY_PORT_DEFAULT 7461
#define NETPLAY_PORT_MIN 1024
#define NETPLAY_PORT_MAX 65535
#define NETPLAY_DELAY_DEFAULT 3
#define NETPLAY_DELAY_MIN 1
#define NETPLAY_DELAY_MAX 8

/* text is the setting's raw value (settingsGet's, NULL when unset). A number
 * (read as settingsInt reads one) is clamped to the widget's range; NULL, an
 * empty or non-numeric text, or one past int's range is the default. */
int netplaySavedPort(const char* text);
int netplaySavedDelay(const char* text);

#ifdef __cplusplus
}
#endif

#endif /* PORT_SYSTEM_NETPLAY_SETTINGS_H */
