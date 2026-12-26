# The disc swap's watch of the game (cd/swap.c) and the file tables' at a reset (cd/boot.c) from a hostile state
# (system/test/statehostile.h). tools/test_state_parts.py builds it with the memory checkers too.
# test: plain
xg_port_test(swaphostiletest src/cd/test/swaphostiletest.c PORT src/cd/boot.c LIBS SDL3::SDL3)
