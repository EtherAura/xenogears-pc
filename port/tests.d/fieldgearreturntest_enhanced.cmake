# fieldgearreturntest with the Enhanced engine's copy of the code.
# test: plain
xg_gameplay_code(fieldgearreturn_enhanced_code "${XG_ROOT}/engine/src/field/f_800A19B0.c" VERSION JP)
target_include_directories(fieldgearreturn_enhanced_code BEFORE PRIVATE "${XG_ROOT}/engine/include")
xg_port_test(fieldgearreturntest_enhanced src/game/field/test/fieldgearreturntest.c
    $<TARGET_OBJECTS:fieldgearreturn_enhanced_code> VERSION JP
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)
target_include_directories(fieldgearreturntest_enhanced BEFORE PRIVATE "${XG_ROOT}/engine/include")
