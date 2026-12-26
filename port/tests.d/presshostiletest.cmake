# LIBPRESS's saved transfers (mdec/libpress.c), with the decoders', from a hostile state
# (system/test/statehostile.h). tools/test_state_parts.py builds it with the memory checkers too.
# test: plain
xg_port_test(presshostiletest src/mdec/test/presshostiletest.c PORT src/mdec/mdec.c src/mdec/vlc.c)
