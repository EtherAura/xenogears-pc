# Changes to second_screen and the panel on a controlled clock (secondscreen.c included whole).
# test: plain
xg_port_test(secondscreentest src/system/test/secondscreentest.c
    PORT src/system/settings.c LIBS SDL3::SDL3)
