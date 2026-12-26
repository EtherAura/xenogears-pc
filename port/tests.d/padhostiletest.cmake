# The pads' buffers (system/pad.c, included whole) from a hostile state (system/test/statehostile.h): GC drops the
# rest of pad.c, whose callees are missing, so it links on ELF hosts only. tools/test_state_parts.py builds it with the
# memory checkers too.
# test: plain
xg_port_test(padhostiletest src/system/test/padhostiletest.c GC LIBS SDL3::SDL3)
