# A drawing turned and posed for a photo, by the game's own actor code.
# test: plain
xg_gameplay_code(photopose_code "${XG_GAME_ROOT}/src/main/sprite_actor.c")
xg_port_test(photoposetest src/game/field/test/photoposetest.c $<TARGET_OBJECTS:photopose_code>
    PORT src/system/photo_view.c GC LIBS SDL3::SDL3 m
    OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)
