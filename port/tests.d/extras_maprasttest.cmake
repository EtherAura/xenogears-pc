# The CPU rasteriser of the map viewer's exports (extras/maprast.c): untextured lines and quads in one colour, a very
# long line's full colours too, and a shaded quad (xg-it778).
# test: plain extras
xg_port_test(extras_maprasttest src/extras/test/maprasttest.c PORT src/extras/maprast.c
    INCLUDES "${XG_EXTRAS_DIR}" LIBS m)
