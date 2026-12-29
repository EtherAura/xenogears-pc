# Photo mode's Select+Circle: what the game is handed from the press to the last release, and Circle as the run.
# test: plain
xg_port_test(photochordtest src/system/test/photochordtest.c
    PORT src/system/selectchord.c src/system/photo_mode.c src/system/settings.c LIBS SDL3::SDL3)
