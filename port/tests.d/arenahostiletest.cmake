# Battle arena and versus request state (system/arena.c, included whole) from a hostile state
# (system/test/statehostile.h): GC drops the rest of arena.c whose callees are missing, so it links on ELF hosts only.
# tools/test_state_parts.py builds it with the memory checkers too.
# test: plain
xg_port_test(arenahostiletest src/system/test/arenahostiletest.c GC LIBS SDL3::SDL3)
