// The commit this build was made from, and the day: from a header made again at each build (cmake/buildrev.cmake),
// which no other file includes. A new commit so recompiles this file alone.
#include "buildrev.h"
#include "ui_buildrev.h"

const char* buildRevision() {
    return XG_BUILD_REV;
}

const char* buildDay() {
    return XG_BUILD_DAY;
}
