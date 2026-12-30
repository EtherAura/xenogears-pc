# The volume sliders' choices, timing and gain on a made-up clock.
# test: plain extras
xg_port_test(extras_volumesampletest src/extras/test/volumesampletest.c PORT src/extras/volume_sample.c
    INCLUDES "${XG_EXTRAS_DIR}")
