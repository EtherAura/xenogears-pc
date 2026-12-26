# Battling's fire fade speeds up its own theme while the Gears load. A song the players chose keeps its tempo.
# test: plain
xg_gameplay_code(battlingsong_code "${XG_GAME_ROOT}/src/battling/bl_80083DCC.c")
xg_port_test(battlingsongtest src/game/battling/test/battlingsongtest.c src/game/battling/arena.c
    $<TARGET_OBJECTS:battlingsong_code>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)
