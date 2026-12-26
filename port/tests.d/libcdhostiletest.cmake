# LIBCD's and the streaming library's saved numbers (cd/libcd.c, cd/stream.c), with the drive's under them, from a
# hostile state (system/test/statehostile.h): a file read by callbacks, a movie's ring, on a made-up disc.
# tools/test_state_parts.py builds it with the memory checkers too.
# test: plain
xg_port_test(libcdhostiletest src/cd/test/libcdhostiletest.c PORT src/cd/drive.c src/cd/xa.c src/cd/swapbytes.c LIBS m)
