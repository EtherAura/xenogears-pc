# The start's two notes (system/startnotes.c, included whole with settings.c): how to open the settings, and a new
# version; who sees them, how often, and which runs never do.
# test: planned
# run: startnotestest {scratch}
xg_port_test(startnotestest src/system/test/startnotestest.c DEFINES XG_UPDATER=1
    PORT src/update/update_manifest.c src/system/release.c
    third_party/monocypher/monocypher.c third_party/monocypher/monocypher-ed25519.c
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/monocypher" LIBS SDL3::SDL3 m)
