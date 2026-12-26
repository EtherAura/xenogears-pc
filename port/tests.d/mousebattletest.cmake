# Click battle targets projected by the port's GTE across a photo and a load.
# test: plain
xg_port_test(mousebattletest src/system/test/mousebattletest.c
    PORT src/system/mouse_battle.c src/gte/gte.c src/gte/precision.c LIBS m)
