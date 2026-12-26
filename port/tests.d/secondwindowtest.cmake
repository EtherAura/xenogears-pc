# Two dummy windows, software renderer readback and the saved close setting.
# test: planned
# run: secondwindowtest {scratch}/settings.ini
xg_port_test(secondwindowtest src/gpu/test/secondwindowtest.c
    PORT src/gpu/secondwindow.c src/system/secondscreen.c src/system/settings.c LIBS SDL3::SDL3)
