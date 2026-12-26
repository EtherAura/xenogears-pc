# LIBGPU's and the TIM reader's saved numbers (gpu/libgpu.c, gpu/prim.c) from a hostile state
# (system/test/statehostile.h): the display area, the DrawSync callback and the TIM cursor.
# tools/test_state_parts.py builds it with the memory checkers too.
# test: plain
xg_port_test(gpuhostiletest src/gpu/test/gpuhostiletest.c PORT src/gpu/vram.c src/gpu/gp0.c src/gpu/wide.c
    src/gpu/present.c src/gpu/notice.c LIBS SDL3::SDL3 m)
