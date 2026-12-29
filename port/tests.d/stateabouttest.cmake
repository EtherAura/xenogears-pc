# Save state descriptions, their header keys and cleanup, on synthetic files.
# test: planned
# run: stateabouttest {scratch}
xg_port_test(stateabouttest src/system/test/stateabouttest.c
    PORT src/system/stateabout.c src/system/statefile.c src/system/statecodec.c src/system/settings.c
    src/system/release.c third_party/monocypher/monocypher.c third_party/monocypher/monocypher-ed25519.c
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/monocypher" LIBS SDL3::SDL3 m)
