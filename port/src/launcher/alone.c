/*
 * One engine's part of an executable with both, linked alone (port/CMakeLists.txt
 * XG_ENGINE_PART: the build inside an XG_ENGINE=both build). The part's objects
 * have no main: theirs is the engine's entry (port/src/main.c XG_ENGINE_ENTRY),
 * which the executable with both calls from its own main
 * (port/src/launcher/engines.c). This is that main for the same objects linked
 * as an executable of their own, which the payload audit reads
 * (tools/payloadcheck.py). It is not handed out and no setting starts it: it
 * holds one engine and behaves as if the other were in it too.
 */
#include "../system/engine.h"

int XG_ENGINE_ENTRY(int argc, char** argv);

int main(int argc, char** argv) {
    int code = XG_ENGINE_ENTRY(argc, argv);
    return code == ENGINE_PASS ? 1 : code; /* the setting names the engine that is not here */
}
