// The built-in interface languages, once for all the parts of an executable with both releases
// (port/CMakeLists.txt XG_BOTH_RELEASES): each part's l10n.cpp only declares them (XG_SHARED_DATA), and
// this file, linked once outside the parts, defines them (gen/l10n_catalogs.h, tools/l10n.py embed).
#include "l10n_builtin.h"

#define XG_L10N_SHARED_DEFINITIONS
#include "l10n_catalogs.h"
