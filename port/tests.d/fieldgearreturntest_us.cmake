# fieldgearreturntest with the US release's code, which leaves the party's sprites as the field has set them up.
# test: plain
xg_gameplay_code(fieldgearreturn_us_code "${XG_ROOT}/src/field/f_800A19B0.c" VERSION US)
xg_port_test(fieldgearreturntest_us src/game/field/test/fieldgearreturntest.c $<TARGET_OBJECTS:fieldgearreturn_us_code>
    VERSION US GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)
