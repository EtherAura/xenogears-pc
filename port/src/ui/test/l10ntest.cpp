// The interface's languages (l10n.h): the built-in Japanese catalog, a
// player's catalogs (one overriding the built-in, one a new language), the
// entries a catalog may not use (printf conversions that differ, fuzzy, an
// ImGui id), id suffixes, a word's senses (NC_), the English fallback without
// the game's font, and locale selection and the missing-string log. Runs in the current directory (l10ntest/).

#include "ui/l10n.h"

extern "C" {
#include "system/settings.h"
}

#include <SDL3/SDL.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

static bool gameFont = true;
namespace skin {
bool native() { return gameFont; }
}

static int checks, failures;
#include "test/check.h"

static void write(const std::string& path, const char* text) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) {
        std::fprintf(stderr, "l10ntest: cannot write %s\n", path.c_str());
        std::exit(2);
    }
    std::fputs(text, f);
    std::fclose(f);
}

static int language(const char* code) {
    for (int i = 0; i < l10nLanguageCount(); i++)
        if (!std::strcmp(l10nLanguageCode(i), code)) return i;
    return -1;
}

int main() {
    SDL_CreateDirectory("l10ntest");
    SDL_setenv_unsafe("XG_SETTINGS", "l10ntest/settings.ini", 1);
    write("l10ntest/settings.ini", "ui_language=en\ntext_dialogue=disc\n");
    write("l10ntest/ja.po",
          "msgid \"\"\nmsgstr \"Language: ja\\n\"\n\n"
          "# a player's correction of a built-in entry\n"
          "msgid \"Display\"\nmsgstr \"表示\"\n");
    write("l10ntest/it.po",
          "msgid \"\"\nmsgstr \"\"\n\"Language: it-CH\\n\"\n\"X-Language-Name: Italiano (Svizzera)\\n\"\n\n"
          "msgid \"Audio\"\nmsgstr \"Suono\"\n\n"
          "#, c-format\nmsgid \"Slot %d: %s\"\nmsgstr \"Slot %s: %d\"\n\n"
          "#, fuzzy\nmsgid \"Back\"\nmsgstr \"Indietro\"\n\n"
          "msgid \"Cancel\"\nmsgstr \"Annulla##x\"\n\n"
          "#, c-format\nmsgid \"%d save%s, %d free block%s\"\nmsgstr \"%d salvataggi%.0s, %d blocchi liberi%.0s\"\n\n"
          "msgid \"Two \"\n\"lines\"\nmsgstr \"Due \"\n\"righe\"\n\n"
          "msgctxt \"status\"\nmsgid \"Sleep\"\nmsgstr \"Sonno\"\n\n"
          "msgid \"Sleep\"\nmsgstr \"Attesa\"\n\n"
          "msgid \"Stop\"\nmsgstr \"Ferma\"\n\n"
          "#~ msgid \"Old\"\n#~ msgstr \"Vecchio\"\n");
    std::remove("l10ntest/missing.txt");
    SDL_setenv_unsafe("XG_LANG_DIR", "l10ntest", 1);
    SDL_setenv_unsafe("XG_UI_LANGUAGE", "ja_JP", 1);
    SDL_setenv_unsafe("XG_L10N_MISSING", "l10ntest/missing.txt", 1);
    SDL_SetHint(SDL_HINT_PREFERRED_LOCALES, "fr_CA");

    int ja = language("ja"), it = language("it-CH"), fr = language("fr");
    int es = language("es"), italian = language("it");
    EXPECT(language("en") == 0 && ja > 0 && it > 0 && fr > 0 && es > 0 && italian > 0);
    EXPECT(!std::strcmp(l10nLanguageName(it), "Italiano (Svizzera)"));
    EXPECT(!std::strcmp(l10nLanguageName(ja), "日本語"));
    EXPECT(l10nLanguage() == ja);
    EXPECT(!l10nIsAutomatic()); // environment overrides both the saved setting and the OS
    EXPECT(l10nEntries(ja) > 600);

    // Japanese: built-in, the player's correction over it, id suffixes kept.
    EXPECT(!std::strcmp(tr("Audio"), "サウンド"));
    EXPECT(!std::strcmp(tr("Speedup"), "高速化"));
    EXPECT(!std::strcmp(tr("Reduces card/loading waits and field/battle stalls, and enables smooth field motion at 60 Hz by default. Gameplay, animation events, movies and audio stay at normal speed. Off keeps original timing and frame cadence."),
                       "カード・読み込み・フィールド・戦闘の待ち時間を減らし、標準で 60 Hz のなめらかなフィールド表示を有効にします。ゲーム進行・アニメのイベント・ムービー・音声の速度は変わりません。オフで原作のタイミングとフレーム周期に戻ります。"));
    EXPECT(!std::strcmp(tr("Display"), "表示"));
    EXPECT(!std::strcmp(tr("Back##help"), "もどる##help"));
    EXPECT(!std::strcmp(tr("Back###stable"), "もどる###stable"));
    EXPECT(tr("Back##help") == tr("Back##help")); // the same text for the run
    const char* unknown = "No such text in any catalog";
    EXPECT(tr(unknown) == unknown);
    // Missing labels with ids: the English pointer, logged once without the id.
    const char* unknownX = "No such label##x";
    const char* unknownY = "No such label##y";
    EXPECT(tr(unknownX) == unknownX);
    EXPECT(tr(unknownY) == unknownY);
    EXPECT(tr(unknownX) == unknownX);
    // A missing text with a line break: itself, logged with the break escaped.
    const char* unknownLines = "No such\nlines";
    EXPECT(tr(unknownLines) == unknownLines);
    EXPECT(tr("") != nullptr && tr("")[0] == '\0');
    EXPECT(tr(nullptr) == nullptr);
    char buf[128];
    std::snprintf(buf, sizeof buf, tr("%d save%s, %d free block%s"), 2, "s", 13, "s");
    EXPECT(!std::strcmp(buf, "2 件、空き 13 ブロック"));

    // The no-disc font can also draw the built-in catalogs.
    gameFont = false;
    EXPECT(!std::strcmp(tr("Audio"), "サウンド"));
    gameFont = true;

    // Italian: what it may use, and what falls back to English.
    int serial = l10nSerial();
    l10nSetLanguage(it);
    EXPECT(l10nSerial() != serial);
    EXPECT(!std::strcmp(tr("Audio"), "Suono"));
    EXPECT(!std::strcmp(tr("Slot %d: %s"), "Slot %d: %s")); // conversions differ
    EXPECT(!std::strcmp(tr("Back"), "Back"));               // fuzzy
    EXPECT(!std::strcmp(tr("Cancel"), "Cancel"));           // an id in the translation
    EXPECT(!std::strcmp(tr("Old"), "Old"));                 // obsolete
    EXPECT(!std::strcmp(tr("Two lines"), "Due righe"));
    // A word's senses: the sense's own entry (msgctxt), else the word's, else
    // the English, and the context is never shown.
    EXPECT(!std::strcmp(tr(NC_("status", "Sleep")), "Sonno"));
    EXPECT(!std::strcmp(tr("Sleep"), "Attesa"));
    EXPECT(!std::strcmp(tr(NC_("status", "Stop")), "Ferma"));
    EXPECT(!std::strcmp(tr(NC_("button", "Sleep##x")), "Attesa##x"));
    EXPECT(!std::strcmp(tr(NC_("status", "Sleep##y")), "Sonno##y"));
    EXPECT(!std::strcmp(tr(NC_("status", "No such word##id")), "No such word##id"));
    // A run-time string in a sense (trc): the same three steps.
    EXPECT(!std::strcmp(trc("status", "Sleep"), "Sonno"));
    EXPECT(!std::strcmp(trc("pad", "Sleep"), "Attesa"));
    const char* runtime = "No such run-time word";
    EXPECT(trc("pad", runtime) == runtime);
    l10nSetLanguage(0);
    EXPECT(trc("status", "Sleep")[0] == 'S' && !std::strcmp(trc("status", "Sleep"), "Sleep"));
    EXPECT(!std::strcmp(tr(NC_("status", "Sleep")), "Sleep"));
    EXPECT(!std::strcmp(tr(NC_("button", "Set##size")), "Set##size"));
    l10nSetLanguage(it);
    std::snprintf(buf, sizeof buf, tr("%d save%s, %d free block%s"), 2, "s", 13, "s");
    EXPECT(!std::strcmp(buf, "2 salvataggi, 13 blocchi liberi"));
    gameFont = false;
    EXPECT(!std::strcmp(tr("Audio"), "Suono")); // Latin: ImGui's own font draws it
    gameFont = true;

    // A reload keeps the chosen language and the texts handed out.
    const char* before = tr("Audio");
    const char* beforeLabel = tr("Audio##test");
    write("l10ntest/it.po", "msgid \"\"\nmsgstr \"Language: it-CH\\n\"\n\nmsgid \"Audio\"\nmsgstr \"Musica\"\n");
    l10nReload();
    EXPECT(l10nLanguage() == language("it-CH"));
    EXPECT(!std::strcmp(tr("Audio"), "Musica"));
    EXPECT(!std::strcmp(before, "Suono"));
    EXPECT(!std::strcmp(tr("Audio##test"), "Musica##test"));
    EXPECT(!std::strcmp(beforeLabel, "Suono##test"));

    l10nSetLanguage(L10N_AUTOMATIC);
    EXPECT(l10nIsAutomatic());
    EXPECT(l10nLanguage() == fr); // generic French matches fr_CA
    EXPECT(!std::strcmp(settingsGet("ui_language"), "auto"));
    EXPECT(!std::strcmp(settingsGet("text_dialogue"), "disc"));

    SDL_SetHint(SDL_HINT_PREFERRED_LOCALES, "zz_ZZ,it_CH,fr");
    l10nLocaleChanged();
    EXPECT(l10nLanguage() == it); // skip unsupported locales, prefer exact regional catalogs
    SDL_SetHint(SDL_HINT_PREFERRED_LOCALES, "es_MX,it_CH");
    l10nReload();
    EXPECT(l10nIsAutomatic() && l10nLanguage() == es);
    const struct { const char* locale; const char* code; } regional[] = {
        {"de_AT", "de"}, {"ru_RU", "ru"}, {"pt_BR", "pt-BR"}, {"pt_PT", "pt"},
        {"zh_CN", "zh-Hans"}, {"zh_SG", "zh-Hans"}, {"zh_TW", "zh-Hant"},
        {"zh_HK", "zh-Hant"}, {"zh_MO", "zh-Hant"}, {"zh-Hans_TW", "zh-Hans"},
        {"zh-Hant-TW", "zh-Hant"},
    };
    for (const auto& pair : regional) {
        SDL_SetHint(SDL_HINT_PREFERRED_LOCALES, pair.locale);
        l10nLocaleChanged();
        EXPECT(!std::strcmp(l10nLanguageCode(l10nLanguage()), pair.code));
    }
    SDL_SetHint(SDL_HINT_PREFERRED_LOCALES, "zz_ZZ");
    l10nLocaleChanged();
    EXPECT(l10nLanguage() == language("en")); // test build's default
    SDL_SetHint(SDL_HINT_PREFERRED_LOCALES, "fr_FR");
    l10nLocaleChanged();
    EXPECT(l10nLanguage() == fr);
    l10nSetLanguage(fr); // same effective language, but now fixed to French
    EXPECT(!l10nIsAutomatic());
    EXPECT(!std::strcmp(settingsGet("ui_language"), "fr"));
    SDL_SetHint(SDL_HINT_PREFERRED_LOCALES, "ja_JP");
    l10nLocaleChanged();
    EXPECT(l10nLanguage() == fr);
    char* saved = static_cast<char*>(SDL_LoadFile("l10ntest/settings.ini", nullptr));
    EXPECT(saved && std::strstr(saved, "ui_language=fr") && std::strstr(saved, "text_dialogue=disc"));
    SDL_free(saved);

    // English: the sources' own strings.
    l10nSetLanguage(0);
    EXPECT(!std::strcmp(tr("Audio"), "Audio"));
    const char* lit = "Display";
    EXPECT(tr(lit) == lit);

    // The missing log: each English string without a translation, once.
    FILE* f = std::fopen("l10ntest/missing.txt", "rb");
    EXPECT(f != nullptr);
    if (f) {
        char text[4096] = {0};
        size_t n = std::fread(text, 1, sizeof text - 1, f);
        std::fclose(f);
        text[n] = '\0';
        EXPECT(std::strstr(text, unknown) != nullptr);
        int count = 0;
        for (const char* p = text; (p = std::strstr(p, unknown)) != nullptr; p++) count++;
        EXPECT(count == 1);
        int labels = 0;
        for (const char* p = text; (p = std::strstr(p, "No such label")) != nullptr; p++) labels++;
        EXPECT(labels == 1);
        EXPECT(std::strncmp(text, "No such label\n", 14) == 0 || std::strstr(text, "\nNo such label\n") != nullptr);
        EXPECT(std::strstr(text, "##x") == nullptr);
        EXPECT(std::strstr(text, "##y") == nullptr);
        EXPECT(std::strstr(text, "\nNo such\\nlines\n") != nullptr);
        EXPECT(std::strstr(text, "No such\nlines") == nullptr);
    }

    std::printf("l10ntest: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
