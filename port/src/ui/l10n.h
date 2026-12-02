/*
 * The interface's languages: setup, settings, and Extras (l10n.cpp).
 * Game text has its own language setting.
 *
 * A string is looked up by its English text as the sources have it (the
 * gettext convention): tr("Display") gives the chosen language's text, or
 * "Display" itself when the language has none, so nothing is ever blank and
 * English needs no table. An ImGui id suffix ("Back##help", "###id") is not
 * part of the lookup: the translation keeps the source's suffix, so ids stay
 * unique. A word with several senses names the sense with NC_() (below).
 * printf formats are looked up before formatting:
 * hint(tr("Found %d images"), n); format_arg keeps the compiler's checks on
 * the English literal, and a translation whose conversions differ from it is
 * never used (it could crash the formatting).
 *
 * Catalogs are gettext PO files: built in, port/src/ui/lang/<code>.po
 * (embedded by tools/l10n.py embed at build time); the player's own,
 * <save folder>/lang/<code>.po (XG_LANG_DIR overrides the folder, "none"
 * reads none), read when the language list is first needed; one with a
 * built-in code adds to and overrides that catalog's entries. The header's
 * "Language:" is the code, "X-Language-Name:" the name shown (in that
 * language). tools/l10n.py extracts the English strings and checks catalogs.
 *
 *   ui_language        (settings.ini; F1 > Language & text) auto or a catalog
 *                      code. Unset or auto follows system language preferences,
 *                      with the build's language as fallback (US en, JP ja).
 *                      XG_UI_LANGUAGE overrides it until changed in the menu.
 *   XG_L10N_MISSING=file  every English string looked up that the chosen
 *                      language lacks, once each (a coverage run).
 */

#ifndef PORT_UI_L10N_H
#define PORT_UI_L10N_H

#include "system/l10n.h" /* N_, NC_ and L10N_CONTEXT_END (below), for port C under the menu too */

#if defined(__GNUC__) || defined(__clang__)
#define L10N_FORMAT_ARG __attribute__((format_arg(1)))
#else
#define L10N_FORMAT_ARG
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* The chosen language's text for an English string (itself if none). The
 * result stays valid for the rest of the run. */
const char* l10nText(const char* english) L10N_FORMAT_ARG;

/* A string that arrives at run time (a table of port C the catalogs cannot
 * see) in the sense `context`: the entry with that msgctxt, else the word's
 * own, else the English. No "##" id. */
const char* l10nTextIn(const char* context, const char* english);

/* The English text of a string: an NC_() string without its context (for what
 * is written in English: an export, a log), any other string as it is. */
const char* l10nPlain(const char* english);

/* N_(s) marks a string for extraction where it is not translated at once (a
 * table of names translated where they are shown). */

/* A word with more than one sense in the interface ("Sleep" the status and
 * "Sleep" the way of waiting): NC_("status", "Sleep") names the sense. The
 * result is one string, "status\004Sleep", for tr() and for every table and
 * helper that takes an N_() string: l10nText() never shows the context, looks
 * the pair up first (a PO entry with msgctxt "status") and falls back to the
 * word alone. Give the context to the rarer sense and leave the common one
 * plain. (N_, NC_ and L10N_CONTEXT_END are defined in system/l10n.h.) */

/* The languages: 0 is English; then the built-in ones, then the player's. */
int l10nLanguageCount(void);
const char* l10nLanguageCode(int i);  /* "en", "ja", ... */
const char* l10nLanguageName(int i);  /* "English", "日本語", ... */
int l10nLanguage(void);               /* the chosen one */
enum { L10N_AUTOMATIC = -1 };
int l10nIsAutomatic(void);
void l10nSetLanguage(int i);          /* catalog index or L10N_AUTOMATIC, saved to settings.ini */
void l10nLocaleChanged(void);         /* refresh Automatic on SDL_EVENT_LOCALE_CHANGED */
int l10nSerial(void);                 /* changes with the language (for caches of translated text) */
int l10nEntries(int i);               /* a language's usable entries (0 for English) */
void l10nReload(void);                /* read the player's catalogs again (the chosen language kept) */

#ifdef __cplusplus
}

inline const char* tr(const char* english) L10N_FORMAT_ARG;
inline const char* tr(const char* english) {
    return l10nText(english);
}

/* tr() for a run-time string in a sense: trc("pad", padButtonLabel(b)). */
inline const char* trc(const char* context, const char* english) {
    return l10nTextIn(context, english);
}
#endif

#endif /* PORT_UI_L10N_H */
