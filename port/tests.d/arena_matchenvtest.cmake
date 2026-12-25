# The harness's match request, XG_ARENA_MATCH (system/arena.c envMatch): what each request asks for, the ones refused
# with a line, and each made only once; one child run per request.
# test: plain
xg_port_test(arena_matchenvtest src/system/test/arena_matchenvtest.c GC PORT src/system/arena.c src/system/minigame.c
    LIBS SDL3::SDL3)
