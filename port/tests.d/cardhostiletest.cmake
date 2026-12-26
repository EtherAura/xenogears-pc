# The memory cards' driver (card/bu.c, card/image.c) from a hostile state (system/test/statehostile.h): the accesses,
# the turn, the files, the search, and the driver's event in the state's queue. tools/test_state_parts.py builds it with
# the memory checkers too.
# test: plain
xg_port_test(cardhostiletest src/card/test/cardhostiletest.c PORT src/card/fs.c src/card/image.c LIBS SDL3::SDL3)
