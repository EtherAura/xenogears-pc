# Game identity state (system/gameid.c, included whole) from a hostile state (system/test/statehostile.h): every
# saved value is an unsigned id or boolean, safe without holding. tools/test_state_parts.py builds it with the memory
# checkers too.
# unheld: passes
# test: plain
xg_port_test(gameidhostiletest src/system/test/gameidhostiletest.c LIBS SDL3::SDL3)
