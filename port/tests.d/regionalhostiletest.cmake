# The movie the Japanese cutscene audio and the captions go by (cd/regional.c) from a hostile state
# (system/test/statehostile.h): its places on both discs. tools/test_state_parts.py builds it with the memory checkers
# too.
# test: plain
xg_port_test(regionalhostiletest src/cd/test/regionalhostiletest.c PORT src/cd/swapbytes.c LIBS SDL3::SDL3)
