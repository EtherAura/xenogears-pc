# Player 2's keyboard (system/arena.c pcArenaKeyboard): the port it plays on through a minigame match, Battling and a
# versus battle, and the menu's checkbox while one of them runs.
# test: plain
xg_port_test(arena_keyboardtest src/system/test/arena_keyboardtest.c GC PORT src/system/arena.c src/system/minigame.c
    LIBS SDL3::SDL3)
