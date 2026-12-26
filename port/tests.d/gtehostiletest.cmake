# The GTE's and LIBGTE's saved numbers (gte/gte.c, gte/libgte.c) from a hostile state (system/test/statehostile.h):
# the fractional projected vertices and the matrix stack depth. tools/test_state_parts.py builds it with the memory
# checkers too.
# test: plain
xg_port_test(gtehostiletest src/gte/test/gtehostiletest.c PORT src/gte/precision.c LIBS m)
