# Gameplay saved state (system/gameplay.c, included whole) from a hostile state (system/test/statehostile.h): every
# saved value is safe without holding. tools/test_state_parts.py builds it with the memory checkers too.
# unheld: passes
# test: plain
xg_port_test(gameplayhostiletest src/system/test/gameplayhostiletest.c)
