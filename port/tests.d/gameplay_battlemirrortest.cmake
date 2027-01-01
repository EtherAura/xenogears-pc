# Observe the real sprite transform, picture and optional shadow in each engine.
# test: plain
xg_gameplay_code(gameplay_battlemirror_code "${XG_GAME_ROOT}/src/main/sprite.c")
xg_port_test(gameplay_battlemirrortest src/game/battle/test/battlemirrortest.c
    $<TARGET_OBJECTS:gameplay_battlemirror_code>
    DEFINES XG_ENGINE_ENHANCED=${XG_ENGINE_ENHANCED}
    PORT src/gte/libgte.c src/gte/gte.c src/gte/precision.c GC LIBS m
    OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)
