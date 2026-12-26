# The copy of a module the field keeps through the gear shop (system/memory.c) after a hostile state
# (system/test/statehostile.h). tools/test_state_parts.py builds it with the memory checkers too.
# test: plain
xg_port_test(memoryhostiletest src/system/test/memoryhostiletest.c)
