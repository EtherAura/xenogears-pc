# Keep contrast's line (gpu/scene_range.h): its loop on model pictures, over a change of view. No device needed.
# test: plain
xg_port_test(scene_rangetest src/gpu/test/scene_rangetest.c LIBS m)
