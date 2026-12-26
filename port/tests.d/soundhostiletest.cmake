# The sound chip (system/spu.c, spu/core.c) from a hostile state (system/test/statehostile.h): the voices' places and
# levels, the capture buffers' place, the headphones' history, the last sync. tools/test_state_parts.py builds it with
# the memory checkers too.
# test: plain
xg_port_test(soundhostiletest src/system/test/soundhostiletest.c PORT src/spu/core.c src/spu/voice.c src/spu/reverb.c
    src/spu/tables.c src/spu/binaural.c LIBS m)
