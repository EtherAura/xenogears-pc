# Battle speed and field/transition speedup state (system/battlespeed.c, system/fieldspeed.c, included whole) from a
# hostile state (system/test/statehostile.h): sinceShown bounds and cadence. tools/test_state_parts.py builds it with
# the memory checkers too.
# test: plain
xg_port_test(battlespeedhostiletest src/system/test/battlespeedhostiletest.c LIBS SDL3::SDL3)
