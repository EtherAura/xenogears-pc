# The CD drive's saved numbers (cd/drive.c) and the XA decoder's (cd/xa.c) from a hostile state
# (system/test/statehostile.h), on a made-up disc. tools/test_state_parts.py builds it with the memory checkers too.
# test: plain
xg_port_test(drivehostiletest src/cd/test/drivehostiletest.c PORT src/cd/xa.c src/cd/swapbytes.c LIBS m)
