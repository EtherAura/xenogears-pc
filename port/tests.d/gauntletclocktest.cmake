# The gauntlet timer's text and placement against the touch pad.
# test: plain
xg_port_test(gauntletclocktest src/system/test/gauntletclocktest.c PORT src/system/touch.c src/system/settings.c
    LIBS SDL3::SDL3 m)
