# What photo mode's camera asks for, without the game: turns, tilts, distance
# and shift round a target, their limits, and the developer switches.
# test: plain
xg_port_test(photoviewtest src/system/test/photoviewtest.c PORT src/system/photo_view.c LIBS SDL3::SDL3 m)
