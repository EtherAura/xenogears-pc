# The game picture as a PNG, from the request through shutdown.
# test: planned
# run: picturefiletest {scratch}
xg_port_test(picturefiletest src/system/test/picturefiletest.c
    PORT src/gpu/dump.c src/system/settings.c LIBS SDL3::SDL3 m)
