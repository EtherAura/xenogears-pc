// What a bug report takes from this run (report.cpp): the facts for the form's address (reportform.h), and the ZIP
// that the player adds to the form.

#ifndef PORT_UI_REPORTFILES_H
#define PORT_UI_REPORTFILES_H

#include <string>

#include "reportform.h"

namespace menu {

// The newest crash: the text of its log, and when that was written ("YYYY-MM-DD HH:MM" as the player's clock has it).
// Both "" when there is none, or it is more than two weeks old.
struct ReportCrash {
    std::string log, when;
};
ReportCrash reportCrash();

// Always in English. With a crash's log what ran then, and in crashId what crashed (readCrash).
ReportFacts reportFacts(const std::string& crashLog, std::string& crashId);

// Saves reports/xenogears-report-<date>-<time>.zip beside settings.ini: report.txt (diagnostics.h), and with `logs`
// what the game wrote (system/crashlog.h), crashLog among it. Its path; "" with the reason in SDL_GetError.
std::string reportSave(bool logs, const std::string& crashLog);

} // namespace menu

#endif
