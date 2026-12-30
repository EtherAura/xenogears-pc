# test: plain
xg_gameplay_code(gameplay_worldwalk_enhanced_code "${XG_ROOT}/engine/src/worldmap/w_800907F4.c")
target_include_directories(gameplay_worldwalk_enhanced_code BEFORE PRIVATE "${XG_ROOT}/engine/include")
xg_port_test(gameplay_worldwalktest_enhanced src/system/test/worldwalktest.c src/game/worldmap/freewalk.c
    "${XG_ROOT}/src/main/psyq/libgte/ratan.c" $<TARGET_OBJECTS:gameplay_worldwalk_enhanced_code>
    DEFINES XG_ENGINE_ENHANCED=1 GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)
target_include_directories(gameplay_worldwalktest_enhanced BEFORE PRIVATE "${XG_ROOT}/engine/include")
