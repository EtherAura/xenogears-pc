# The machine's time and interrupts (system/hw.c), the BIOS events and root counters (system/libapi.c) and VSync's
# place (system/libetc.c) from a hostile state (system/test/statehostile.h). tools/test_state_parts.py builds it with
# the memory checkers too.
# test: plain
xg_port_test(clockhostiletest src/system/test/clockhostiletest.c LIBS SDL3::SDL3 m)
