# The menu's newly pressed buttons and sound after the choice of pad.
# test: plain
xg_gameplay_code(gameplay_battleinput_code "${XG_GAME_ROOT}/src/battle/b_80089B50.c")
xg_port_test(gameplay_battleinputtest src/game/battle/test/battleinputtest.c
    $<TARGET_OBJECTS:gameplay_battleinput_code>
    PORT src/system/battlecam.c src/system/settings.c GC LIBS SDL3::SDL3 m
    OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)
