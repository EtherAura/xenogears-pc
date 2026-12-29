# World map photo with the game's two camera builders and the software GTE.
# test: plain
xg_gameplay_code(photoworld_code "${XG_GAME_ROOT}/src/worldmap/w_80094A5C.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/game/worldmap/photo_worldmap.c")
xg_port_test(photoworldtest src/game/worldmap/test/photoworldtest.c
    $<TARGET_OBJECTS:photoworld_code> $<TARGET_OBJECTS:gameplay_worldmapentryinput_code>
    PORT src/system/photo_view.c src/gte/libgte.c src/gte/gte.c src/gte/precision.c GC LIBS SDL3::SDL3 m
    OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)
