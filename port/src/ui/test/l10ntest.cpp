// The interface's languages (l10n.h): the built-in Japanese catalog, a
// player's catalogs (one overriding the built-in, one a new language), the
// entries a catalog may not use (printf conversions that differ, fuzzy, an
// ImGui id, a damaged line), id suffixes, a word's senses (NC_), the English
// fallback without the game's font, and locale selection and the missing-string
// log. Its files go in the folder named by its argument, else in a new folder in
// the system's temporary folder, removed when every check passes.

#include "ui/l10n.h"

extern "C" {
#include "system/settings.h"
}

#include <SDL3/SDL.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <filesystem>
#include <string>

static bool gameFont = true;
namespace skin {
bool native() { return gameFont; }
}

static int checks, failures;
#include "test/check.h"

// The folder the test's files go in (UTF-8), and a file in it.
static std::string dir;
static std::string at(const char* name) { return dir + "/" + name; }

static void write(const std::string& path, const char* text) {
    if (!SDL_SaveFile(path.c_str(), text, std::strlen(text))) {
        std::fprintf(stderr, "l10ntest: cannot write %s: %s\n", path.c_str(), SDL_GetError());
        std::exit(2);
    }
}

static int language(const char* code) {
    for (int i = 0; i < l10nLanguageCount(); i++)
        if (!std::strcmp(l10nLanguageCode(i), code)) return i;
    return -1;
}

// A catalog of a language of its own: `entry` between two sound ones.
static void writeAround(const std::string& code, const std::string& entry) {
    write(at((code + ".po").c_str()),
          ("msgid \"\"\nmsgstr \"Language: " + code + "\\n\"\n\nmsgid \"Audio\"\nmsgstr \"Suono\"\n\n" + entry +
           "\nmsgid \"Display\"\nmsgstr \"Schermo\"\n").c_str());
}

// The text shown for `english`, and what it was instead.
#define EXPECT_TEXT(english, text) EXPECTF(!std::strcmp(tr(english), text), "\"%s\"", tr(english))

int main(int argc, char** argv) {
    std::filesystem::path temporary;
    if (argc > 1) {
        dir = argv[1];
    } else {
        std::error_code error;
        temporary = std::filesystem::temp_directory_path(error);
        if (error) {
            std::fprintf(stderr, "l10ntest: no temporary folder (%s); name a folder as the argument\n",
                         error.message().c_str());
            return 2;
        }
        temporary /= "xg-l10ntest-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        auto name = temporary.u8string();
        dir.assign(name.begin(), name.end());
    }
    if (!SDL_CreateDirectory(dir.c_str())) {
        std::fprintf(stderr, "l10ntest: cannot make %s: %s\n", dir.c_str(), SDL_GetError());
        return 2;
    }
    SDL_setenv_unsafe("XG_SETTINGS", at("settings.ini").c_str(), 1);
    write(at("settings.ini"), "ui_language=en\ntext_dialogue=disc\n");
    write(at("ja.po"),
          "msgid \"\"\nmsgstr \"Language: ja\\n\"\n\n"
          "# a player's correction of a built-in entry\n"
          "msgid \"Display\"\nmsgstr \"表示\"\n");
    write(at("it.po"),
          "msgid \"\"\nmsgstr \"\"\n\"Language: it-CH\\n\"\n\"X-Language-Name: Italiano (Svizzera)\\n\"\n\n"
          "msgid \"Audio\"\nmsgstr \"Suono\"\n\n"
          "msgid \"Use\"\nmsgstr \"Applica\"\n\n"
          "msgid \"Scratch Action\"\nmsgstr \"Azione\"\n\n"
          "#, c-format\nmsgid \"Slot %d: %s\"\nmsgstr \"Slot %s: %d\"\n\n"
          "#, fuzzy\nmsgid \"Back\"\nmsgstr \"Indietro\"\n\n"
          "msgid \"Cancel\"\nmsgstr \"Annulla##x\"\n\n"
          "#, c-format\nmsgid \"%d save%s, %d free block%s\"\nmsgstr \"%d salvataggi%.0s, %d blocchi liberi%.0s\"\n\n"
          "msgid \"Two \"\n\"lines\"\nmsgstr \"Due \"\n\"righe\"\n\n"
          "msgctxt \"status\"\nmsgid \"Sleep\"\nmsgstr \"Sonno\"\n\n"
          "msgid \"Sleep\"\nmsgstr \"Attesa\"\n\n"
          "msgid \"Stop\"\nmsgstr \"Ferma\"\n\n"
          "#~ msgid \"Old\"\n#~ msgstr \"Vecchio\"\n");
    SDL_RemovePath(at("missing.txt").c_str());
    SDL_setenv_unsafe("XG_LANG_DIR", dir.c_str(), 1);
    SDL_setenv_unsafe("XG_UI_LANGUAGE", "ja_JP", 1);
    SDL_setenv_unsafe("XG_L10N_MISSING", at("missing.txt").c_str(), 1);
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
    EXPECT(!std::strcmp(tr("Removes the white flash when a battle starts and the screen shatters, and the full-screen flashes when performing attacks. Fades to and from black stay as they are. Off: the original."),
                       "バトル開始時に画面が割れるときの白いフラッシュと、攻撃時の画面全体のフラッシュをなくします。黒へのフェードアウト・フェードインはそのままです。オフで原作どおりです。"));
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
    EXPECT(!std::strcmp(tr("Use##aspect"), "Applica##aspect"));
    EXPECT(l10nSerial() != serial);
    EXPECT(!std::strcmp(tr("Audio"), "Suono"));
    const char* firstAction = tr("Scratch Action##first");
    const char* secondAction = tr("Scratch Action##second");
    EXPECT(!std::strcmp(firstAction, "Azione##first"));
    EXPECT(!std::strcmp(secondAction, "Azione##second"));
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
    EXPECT(!std::strcmp(tr("Use##aspect"), "Use##aspect"));
    EXPECT(trc("status", "Sleep")[0] == 'S' && !std::strcmp(trc("status", "Sleep"), "Sleep"));
    EXPECT(!std::strcmp(tr(NC_("status", "Sleep")), "Sleep"));
    EXPECT(!std::strcmp(tr(NC_("button", "Set##size")), "Set##size"));
    l10nSetLanguage(it);
    EXPECT(!std::strcmp(tr("Use##aspect"), "Applica##aspect"));
    std::snprintf(buf, sizeof buf, tr("%d save%s, %d free block%s"), 2, "s", 13, "s");
    EXPECT(!std::strcmp(buf, "2 salvataggi, 13 blocchi liberi"));
    gameFont = false;
    EXPECT(!std::strcmp(tr("Audio"), "Suono")); // Latin: ImGui's own font draws it
    gameFont = true;

    // A reload keeps the chosen language and the texts handed out.
    const char* before = tr("Audio");
    const char* beforeLabel = tr("Audio##test");
    write(at("it.po"), "msgid \"\"\nmsgstr \"Language: it-CH\\n\"\n\nmsgid \"Audio\"\nmsgstr \"Musica\"\n");
    l10nReload();
    EXPECT(l10nLanguage() == language("it-CH"));
    EXPECT(!std::strcmp(tr("Audio"), "Musica"));
    EXPECT(!std::strcmp(before, "Suono"));
    EXPECT(!std::strcmp(tr("Audio##test"), "Musica##test"));
    EXPECT(!std::strcmp(beforeLabel, "Suono##test"));

    // A damaged entry is never used: its English comes back, the entries before
    // it stay, and those after it too unless its line could not be read.
    writeAround("qaa", "msgid \"Two lines\"\nmsgstr \"Due \"\nrighe\"\n"); // no opening quote
    writeAround("qab", "msgid \"Stop\"\nmsgstr \"Ferma\n");                // no closing quote
    writeAround("qac", "msgid \"Press A now\"\nmsgstr \"Premi \"A\" ora\"\n");
    writeAround("qad", "msgid \"Audio\"x\"\nmsgstr \"Altro\"\n");
    writeAround("qae", "msgid \"Press \\\"A\\\" now\" \t\nmsgstr \"Premi \"  \t\r\n\"\\\"A\\\" ora\"\t \n"); // sound
    writeAround("qaf", "msgctxt \"sta\"tus\"\nmsgid \"Audio\"\nmsgstr \"Altro\"\n");
    writeAround("qag", "msgid \"Two \"\n\"lines\"\nmsgstr \"Due \"\n\"ri\"ghe\"\n\"!\"\n");
    // A damaged header: no code or name from it, so the file's name is both.
    write(at("qah.po"), "msgid \"\"\nmsgstr \"\"\n\"Language: qai\\n\"\n\"X-Language-Name: \"Altro\"\\n\"\n\n"
                        "msgid \"Audio\"\nmsgstr \"Suono\"\n");
    l10nReload();
    l10nSetLanguage(language("qaa"));
    EXPECT_TEXT("Audio", "Suono");
    EXPECT_TEXT("Two lines", "Two lines");
    EXPECT_TEXT("Display", "Display");
    l10nSetLanguage(language("qab"));
    EXPECT_TEXT("Audio", "Suono");
    EXPECT_TEXT("Stop", "Stop");
    EXPECT_TEXT("Display", "Display");
    l10nSetLanguage(language("qac"));
    EXPECT_TEXT("Audio", "Suono");
    EXPECT_TEXT("Press A now", "Press A now");
    EXPECT_TEXT("Display", "Schermo");
    l10nSetLanguage(language("qad"));
    EXPECT_TEXT("Audio", "Suono");
    EXPECT_TEXT("Display", "Schermo");
    l10nSetLanguage(language("qae"));
    EXPECT_TEXT("Audio", "Suono");
    EXPECT_TEXT("Press \"A\" now", "Premi \"A\" ora");
    EXPECT_TEXT("Display", "Schermo");
    l10nSetLanguage(language("qaf"));
    EXPECT_TEXT("Audio", "Suono");
    EXPECT_TEXT(NC_("sta", "Audio"), "Suono");
    EXPECT_TEXT("Display", "Schermo");
    l10nSetLanguage(language("qag"));
    EXPECT_TEXT("Audio", "Suono");
    EXPECT_TEXT("Two lines", "Two lines");
    EXPECT_TEXT("Display", "Schermo");
    EXPECT(language("qai") < 0 && language("qah") > 0);
    EXPECT(!std::strcmp(l10nLanguageName(language("qah")), "qah"));
    l10nSetLanguage(language("qah"));
    EXPECT_TEXT("Audio", "Suono");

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
#ifdef VERSION_JP
    EXPECT(l10nLanguage() == language("ja")); // test build's default
#else
    EXPECT(l10nLanguage() == language("en")); // test build's default
#endif
    SDL_SetHint(SDL_HINT_PREFERRED_LOCALES, "fr_FR");
    l10nLocaleChanged();
    EXPECT(l10nLanguage() == fr);
    l10nSetLanguage(fr); // same effective language, but now fixed to French
    EXPECT(!l10nIsAutomatic());
    EXPECT(!std::strcmp(settingsGet("ui_language"), "fr"));
    SDL_SetHint(SDL_HINT_PREFERRED_LOCALES, "ja_JP");
    l10nLocaleChanged();
    EXPECT(l10nLanguage() == fr);
    char* saved = static_cast<char*>(SDL_LoadFile(at("settings.ini").c_str(), nullptr));
    EXPECT(saved && std::strstr(saved, "ui_language=fr") && std::strstr(saved, "text_dialogue=disc"));
    SDL_free(saved);

    // Switching the F1 setting applies and saves each selection immediately.
    EXPECT(SDL_SetHintWithPriority(SDL_HINT_PREFERRED_LOCALES, "ja_JP,fr_FR", SDL_HINT_OVERRIDE));
    const struct {
        int selection;
        int effective;
        const char* display;
        const char* code;
    } transitions[] = {
        {L10N_AUTOMATIC, ja, "表示", "auto"},
        {fr, fr, "Affichage", "fr"},
        {L10N_AUTOMATIC, ja, "表示", "auto"},
    };
    for (const auto& step : transitions) {
        l10nSetLanguage(step.selection);
        EXPECT(l10nIsAutomatic() == (step.selection == L10N_AUTOMATIC));
        EXPECT(l10nLanguage() == step.effective);
        EXPECT(!std::strcmp(tr("Display"), step.display));

        char* persisted = static_cast<char*>(SDL_LoadFile(at("settings.ini").c_str(), nullptr));
        EXPECT(persisted != nullptr);
        if (persisted) {
            const std::string lines = std::string("\n") + persisted;
            EXPECT(lines.find(std::string("\nui_language=") + step.code + "\n") != std::string::npos);
            EXPECT(lines.find("\ntext_dialogue=disc\n") != std::string::npos);
            SDL_free(persisted);
        }
    }

    // English: the sources' own strings.
    l10nSetLanguage(0);
    EXPECT(!std::strcmp(tr("Audio"), "Audio"));
    const char* lit = "Display";
    EXPECT(tr(lit) == lit);

    // The missing log: each English string without a translation, once.
    char* text = static_cast<char*>(SDL_LoadFile(at("missing.txt").c_str(), nullptr));
    EXPECT(text != nullptr);
    if (text) {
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
        SDL_free(text);
    }

    std::printf("l10ntest: %d checks, %d failed\n", checks, failures);
    if (failures)
        std::printf("l10ntest: its files are in %s\n", dir.c_str());
    else if (!temporary.empty()) {
        std::error_code error;
        std::filesystem::remove_all(temporary, error);
    }
    return failures != 0;
}
