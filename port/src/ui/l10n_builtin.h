// The built-in interface languages' tables (gen/l10n_catalogs.h, tools/l10n.py embed): l10n.cpp reads them,
// and with both releases in one executable port/src/shared/l10n_shared.cpp holds the one copy every part reads.
#pragma once

struct L10nPair {
    const char* english;
    const char* text;
};
struct L10nBuiltin {
    const char* code;
    const char* name;
    const L10nPair* pairs;
    int count;
};
