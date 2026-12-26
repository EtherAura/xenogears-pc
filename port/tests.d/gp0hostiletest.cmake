# The GPU command stream's saved numbers (gpu/gp0.c) from a hostile state (system/test/statehostile.h): the drawing
# environment, a command, a line strip or an image cut short, the texture cache and the walks owed to it.
# tools/test_state_parts.py builds it with the memory checkers too.
# test: plain
xg_port_test(gp0hostiletest src/gpu/test/gp0hostiletest.c PORT src/gpu/libgpu.c src/gpu/vram.c src/gpu/wide.c
    src/gpu/prim.c src/gpu/present.c src/gpu/notice.c LIBS SDL3::SDL3 m)
