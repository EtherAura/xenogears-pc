# The room's actors in and out of a photo.
# test: plain
xg_port_test(photofieldtest src/game/field/test/photofieldtest.c src/game/field/photo_field.c
    PORT src/system/photo_view.c LIBS m)
