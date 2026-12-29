# A held battle, with the real photo phase, view settings and ordering table links.
# test: plain
xg_port_test(photobattletest src/game/battle/test/photobattletest.c src/game/battle/photo_battle.c
    PORT src/system/photo_view.c src/gpu/prim.c GC LIBS SDL3::SDL3 m)
