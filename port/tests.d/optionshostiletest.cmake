# Boot start options (system/options.c, included whole) from a hostile state (system/test/statehostile.h): the
# requested variable count, variable indices, and party member ids. tools/test_state_parts.py builds it with the
# memory checkers too.
# test: plain
xg_port_test(optionshostiletest src/system/test/optionshostiletest.c)
