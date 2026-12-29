# A Gear asked for a program its model lacks, played by the game's own interpreter on a made-up model.
# test: plain
xg_gameplay_code(gameplay_gearprogram_code "${CMAKE_CURRENT_SOURCE_DIR}/src/game/battle/gearprogram.c")
xg_port_test(gearprogramtest src/game/battle/test/gearprogramtest.c
    $<TARGET_OBJECTS:gameplay_gearprogram_code>
    $<TARGET_OBJECTS:gameplay_mechaslots_code> $<TARGET_OBJECTS:gameplay_mechatracks_code>
    PORT src/gte/libgte.c src/gte/gte.c src/gte/precision.c GC LIBS m
    OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)
