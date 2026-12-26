# The wide picture's saved numbers (gpu/wide.c) from a hostile state (system/test/statehostile.h): the frame buffers
# and captures, the picture on show, the tagged packets and the arena. tools/test_state_parts.py builds it with the
# memory checkers too.
# test: plain
xg_port_test(widehostiletest src/gpu/test/widehostiletest.c PORT src/gpu/libgpu.c src/gpu/vram.c src/gpu/gp0.c
    src/gpu/prim.c src/gpu/present.c src/gpu/notice.c LIBS SDL3::SDL3 m)
