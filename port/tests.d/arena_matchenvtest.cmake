# The harness's match request, XG_ARENA_MATCH (system/arena.c envMatch): what each request asks for, the ones refused
# with a line, and each made only once; one child run per request. Ready-made heroes are the real maker's.
# test: plain
xg_port_test(arena_matchenvtest src/system/test/arena_matchenvtest.c GC PORT src/system/arena.c src/system/minigame.c
    src/card/heroes.c src/card/heroes_equip.c src/card/heroes_gear.c src/card/heroes_hand.c LIBS SDL3::SDL3)
