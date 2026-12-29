# The live chord filter, both layouts and the game's own digital pad reader.
# test: plain
xg_gameplay_code(selectchord_pad "${XG_GAME_ROOT}/src/main/pad.c")
xg_port_test(selectchordtest src/system/test/selectchordtest.c $<TARGET_OBJECTS:selectchord_pad>
    PORT src/system/selectchord.c src/system/gameplay.c GC OPTIONS -fno-pie
    LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie> LIBS SDL3::SDL3)
