# The game's own tint over a finished scene (gpu/scene_tint.h), read from the ordering table before it is drawn.
# test: plain
xg_port_test(scene_tinttest src/gpu/test/scene_tinttest.c LIBS m)
