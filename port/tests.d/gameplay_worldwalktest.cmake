# test: plain
set(worldwalk_original gameplay_worldmapentryinput_code)
if(XG_ENGINE_OWN STREQUAL "enhanced")
    # The entry test follows the configured engine. Keep this test on the Original.
    set(worldwalk_original gameplay_worldwalk_original_code)
    xg_gameplay_code(${worldwalk_original} "${XG_ROOT}/src/worldmap/w_800907F4.c")
    target_include_directories(${worldwalk_original} BEFORE PRIVATE "${XG_ROOT}/include")
endif()
xg_port_test(gameplay_worldwalktest src/system/test/worldwalktest.c src/game/worldmap/freewalk.c
    "${XG_ROOT}/src/main/psyq/libgte/ratan.c" $<TARGET_OBJECTS:${worldwalk_original}>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)
target_include_directories(gameplay_worldwalktest BEFORE PRIVATE "${XG_ROOT}/include")
