# The SPU's CD input (spu/cdin.c) from a hostile state (system/test/statehostile.h): its queue's head and count, its
# resampler's place. tools/test_state_parts.py builds it with the memory checkers too.
# test: plain
xg_port_test(cdinhostiletest src/spu/test/cdinhostiletest.c PORT src/spu/tables.c)
