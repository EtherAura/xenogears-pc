// The commit this build was made from, and the day (buildrev.cpp).
#ifndef PORT_UI_BUILDREV_H
#define PORT_UI_BUILDREV_H

const char* buildRevision(); // its short hash, with "+changes" when the sources differ from it; "unknown" without git
const char* buildDay();      // YYYY-MM-DD

#endif
