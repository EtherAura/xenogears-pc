# Versus battle setup and party Gear changes with the game's slot placement and HP conversion.
# test: plain
xg_gameplay_code(versusfight_code "${XG_GAME_ROOT}/src/battle/b_80085350.c"
    "${XG_GAME_ROOT}/src/battle/b_80089B50.c" "${XG_GAME_ROOT}/src/battle/b_800941A4.c")
xg_port_test(versusfighttest src/game/battle/test/versusfighttest.c $<TARGET_OBJECTS:versusfight_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)
