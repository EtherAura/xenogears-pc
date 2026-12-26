# GIF picture durations on the battle preview's clock.
# test: plain extras
xg_port_test(extras_giftimingtest src/extras/test/giftimingtest.c
    INCLUDES "${XG_EXTRAS_DIR}" LIBS m)
