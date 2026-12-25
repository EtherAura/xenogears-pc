# Whether a process is another copy of the game (system/gamecopy.c), on processes it starts: a copy of itself while it
# runs and after its end, and another program.
# test: plain
xg_port_test(gamecopytest src/system/test/gamecopytest.c PORT src/system/gamecopy.c LIBS SDL3::SDL3)
