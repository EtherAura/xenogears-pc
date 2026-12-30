# A field's return from a battle in the Japanese release's code (src/field/f_800A19B0.c): the party's sprites keep out of
# the state from before it when somebody has changed between on foot and a Gear.
# test: plain
xg_gameplay_code(fieldgearreturn_code "${XG_ROOT}/src/field/f_800A19B0.c" VERSION JP)
xg_port_test(fieldgearreturntest src/game/field/test/fieldgearreturntest.c $<TARGET_OBJECTS:fieldgearreturn_code> VERSION JP
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)
