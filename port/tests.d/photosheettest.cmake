# The drawings of a person's sheet, beside what the game's own code draws of it.
# test: plain
xg_gameplay_code(photosheet_code "${XG_GAME_ROOT}/src/main/sprite.c" "${CMAKE_CURRENT_SOURCE_DIR}/src/game/main/trig.c")
xg_port_test(photosheettest src/game/field/test/photosheettest.c $<TARGET_OBJECTS:photosheet_code>
    PORT src/system/photo_sheet.c src/gpu/prim.c src/gte/libgte.c src/gte/gte.c src/gte/precision.c GC LIBS m
    OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)
