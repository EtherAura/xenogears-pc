# The local player's head, from the whole field tick to the platform's display point.
# test: plain
xg_port_test(minigame_markertest src/game/field/test/minigame_markertest.c src/game/main/arena.c GC
    PORT src/system/minigame.c)
