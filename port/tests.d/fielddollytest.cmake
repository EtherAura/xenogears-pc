# Manual field camera turns in the Enhanced engine.
# test: plain
xg_gameplay_code(fielddolly_code "${XG_ROOT}/engine/src/field/f_80072140.c"
    "${XG_ROOT}/engine/src/field/f_8008FA38.c")
target_include_directories(fielddolly_code BEFORE PRIVATE "${XG_ROOT}/engine/include")
xg_port_test(fielddollytest src/game/field/test/fielddollytest.c $<TARGET_OBJECTS:fielddolly_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)
target_include_directories(fielddollytest BEFORE PRIVATE "${XG_ROOT}/engine/include")
