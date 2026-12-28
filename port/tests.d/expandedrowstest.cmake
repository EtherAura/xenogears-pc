# The rows expanded vertical framing adds below a frame buffer shorter than its display (gpu/wide.c): the battle
# selector's screens, by the game's own setup of them, show one picture at every flip, and the PS1's rows without the
# setting. The real display, command stream, wide picture and present layout on a VRAM in memory; no device needed.
# test: plain
xg_port_test(expandedrowstest src/gpu/test/expandedrowstest.c PORT src/gpu/libgpu.c src/gpu/vram.c src/gpu/gp0.c
    src/gpu/wide.c src/gpu/prim.c src/gpu/present.c src/gpu/notice.c GC LIBS SDL3::SDL3 m)
