# A card start through the restart dispatcher and the real undo writer.
# test: planned
# run: loadsavetest {scratch}
# run: loadsavetest-no-folder none
xg_port_test(loadsavetest src/system/test/loadsavetest.c GC PORT
    src/system/battlespeed.c
    src/system/options.c src/system/reset.c src/system/stateusable.c
    src/card/image.c src/card/fs.c src/card/mcs.c src/card/saves.c src/card/savecheck.c
    src/system/stateslots.c src/system/stateabout.c src/system/statefile.c src/system/statecodec.c
    src/system/settings.c src/system/release.c third_party/monocypher/monocypher.c
    third_party/monocypher/monocypher-ed25519.c LIBS SDL3::SDL3 m)
