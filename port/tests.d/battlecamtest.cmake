# The battle camera shared by both engines, with a stepped clock and pad.
# test: plain
# run: battlecamtest-write {scratch:camera} write
# run: battlecamtest-read {scratch:camera} read
xg_port_test(battlecamtest src/system/test/battlecamtest.c
    PORT src/system/battlecam.c src/system/photo_view.c src/system/settings.c LIBS SDL3::SDL3 m)
