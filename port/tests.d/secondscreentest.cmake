# Changes to second_screen and the single picture per opening.
# test: plain
xg_port_test(secondscreentest src/system/test/secondscreentest.c
    PORT src/system/secondscreen.c src/system/settings.c LIBS SDL3::SDL3)
