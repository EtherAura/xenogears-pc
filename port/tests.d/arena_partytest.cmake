# The party a match starts with (system/arena.c): the kept game's, a new game's or a save's record, on made-up games
# and records; and the requests refused.
# test: plain
xg_port_test(arena_partytest src/system/test/arena_partytest.c GC PORT src/system/arena.c src/system/minigame.c
    LIBS SDL3::SDL3)
