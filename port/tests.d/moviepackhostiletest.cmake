# The movie pack's place in the movie (gpu/moviepack.c) from a hostile state (system/test/statehostile.h), without a
# GPU, a video or a file. tools/test_state_parts.py builds it with the memory checkers too.
# test: plain
xg_port_test(moviepackhostiletest src/gpu/test/moviepackhostiletest.c PORT src/gpu/pngfast.c LIBS SDL3::SDL3)
