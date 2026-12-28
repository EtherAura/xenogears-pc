# Battling's picture between and the CPU tile hints, with a stand-in renderer.
# test: plain
xg_port_test(vrambetweentest src/gpu/test/vrambetweentest.c PORT src/gpu/libgpu.c src/gpu/gp0.c src/gpu/wide.c
    src/gpu/prim.c src/gpu/present.c src/gpu/notice.c LIBS SDL3::SDL3 m)
