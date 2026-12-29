# One frame drawn repeatedly on the game's stack, the real clock (included
# by the test) and VSync, with a small game and a stand-in for the device.
# test: plain
xg_port_test(photoholdtest src/system/test/photoholdtest.c
    PORT src/system/photo.c src/system/photo_view.c src/system/photo_take.c src/system/gamestack.c src/system/libetc.c LIBS SDL3::SDL3 m)
