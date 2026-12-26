# The CPU copy of VRAM and what is remembered of its pixels (gpu/vram.c) from a hostile state
# (system/test/statehostile.h): the uploads, the screens read back, who drew where. tools/test_state_parts.py builds it
# with the memory checkers too.
# test: plain
xg_port_test(vramhostiletest src/gpu/test/vramhostiletest.c PORT src/gpu/libgpu.c src/gpu/gp0.c src/gpu/wide.c
    src/gpu/prim.c src/gpu/present.c src/gpu/notice.c LIBS SDL3::SDL3 m)
