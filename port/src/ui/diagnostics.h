// The settings menu's diagnostics (port/src/ui/diagnostics.cpp, written
// separately): what the menu calls of it. The calls are weak (sections.cpp),
// so the menu builds and links while diagnostics.cpp does not exist: each is
// called only when it is linked in.
//
//   diagnosticsPerfRows()   Display > Performance, after the GPU limit's rows:
//                           inside the Display page (opt::beginPage), its
//                           "Performance" group open. Rows (options.h), which
//                           say themselves whether they show, so Search finds
//                           them; what is no row asks opt::plain() itself.
//   diagnosticsPacksPage()  the Packs section, at its end: inside its "For
//                           pack makers" group. Rows alone, called in every
//                           pass of the page: the Search page's too, and
//                           while another category is open.
//
// Both are called in the menu's frame (the game paused), in every pass of
// their pages: the Search page's too.
//
//   diagnosticsReport()     the text of a bug report's report.txt: "key=value"
//                           lines on the port, the system, the disc, the
//                           changed settings and the moment, then the recent
//                           timings if any. No path, file or name of the
//                           player's is in it. On the main thread
//   diagnosticsFolder()     the folder of settings.ini, without a separator at
//                           its end: the logs are there (crashlog.h)
//   diagnosticsSaveZip()    the texts given as reports/<name>-<date>-<time>.zip
//                           in that folder (backup.h leaves reports/ out of
//                           the saves' backups): its path, or "" with the
//                           reason in SDL_GetError. On any thread

#ifndef PORT_UI_DIAGNOSTICS_H
#define PORT_UI_DIAGNOSTICS_H

#include <string>
#include <vector>

#include "system/backup.h"

void diagnosticsPerfRows();
void diagnosticsPacksPage();
std::string diagnosticsReport();
std::string diagnosticsFolder();
std::string diagnosticsSaveZip(const char* name, const std::vector<BackupReportFile>& files);

#endif
