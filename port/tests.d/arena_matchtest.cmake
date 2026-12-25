# A local match's life (system/arena.c): asked, on, started again by a soft reset, ended, the kept game back, and its
# swap to disc 1.
# test: plain
xg_port_test(arena_matchtest src/system/test/arena_matchtest.c GC PORT src/system/arena.c src/system/minigame.c
    LIBS SDL3::SDL3)
