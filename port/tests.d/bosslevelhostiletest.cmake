# The bosses' numbers at the party's level (system/boss_level.c, included whole) from a hostile state
# (system/test/statehostile.h). tools/test_state_parts.py builds it with the memory checkers too.
# test: plain
xg_port_test(bosslevelhostiletest src/system/test/bosslevelhostiletest.c)
