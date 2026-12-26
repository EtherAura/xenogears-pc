# Dummy windows, software readback and fullscreen failures (secondwindow.c included whole).
# test: planned
# run: secondwindowtest {scratch}/settings.ini
xg_port_test(secondwindowtest src/gpu/test/secondwindowtest.c
    PORT src/system/secondscreen.c src/system/settings.c LIBS SDL3::SDL3)
