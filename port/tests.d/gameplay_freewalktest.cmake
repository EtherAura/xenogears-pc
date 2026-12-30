# test: plain
xg_gameplay_code(gameplay_freewalk_code src/game/field/freewalk.c)
xg_gameplay_test(gameplay_freewalktest SOURCES src/system/test/freewalktest.c
    "${XG_ROOT}/src/main/psyq/libgte/ratan.c" $<TARGET_OBJECTS:gameplay_freewalk_code>)
target_link_libraries(gameplay_freewalktest PRIVATE m)
