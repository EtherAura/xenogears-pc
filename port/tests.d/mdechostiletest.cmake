# The movie decoder's and the bitstream decoder's saved numbers (mdec/mdec.c, mdec/vlc.c) from a hostile state
# (system/test/statehostile.h). tools/test_state_parts.py builds it with the memory checkers too.
# test: plain
xg_port_test(mdechostiletest src/mdec/test/mdechostiletest.c)
