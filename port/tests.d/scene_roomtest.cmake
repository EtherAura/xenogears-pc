# The room the scene effects go by (gpu/scene_room.h): a room that is left keeps its own until the next is loaded.
# test: plain
xg_port_test(scene_roomtest src/gpu/test/scene_roomtest.c LIBS m)
