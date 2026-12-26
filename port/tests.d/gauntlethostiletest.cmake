# Boss gauntlet state (system/gauntlet.c, included whole) from a hostile state (system/test/statehostile.h): GC drops
# the launch and disc scan callers whose callees are missing, so it links on ELF hosts only. tools/test_state_parts.py
# builds it with the memory checkers too.
# test: plain
xg_port_test(gauntlethostiletest src/system/test/gauntlethostiletest.c GC)
