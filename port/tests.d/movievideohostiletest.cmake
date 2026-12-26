# The movies' video from another image (cd/movievideo.c) from a hostile state (system/test/statehostile.h): the movie's
# and the read run's sectors. tools/test_state_parts.py builds it with the memory checkers too.
# test: plain
xg_port_test(movievideohostiletest src/cd/test/movievideohostiletest.c PORT src/cd/swapbytes.c LIBS SDL3::SDL3)
