# The line a person would say next, read from made-up room scripts, beside the game's own script runner and handlers.
# test: plain
xg_gameplay_code(talknext_code "${XG_GAME_ROOT}/src/field/f_80096644.c"
    "${XG_GAME_ROOT}/src/field/f_80095F24.c"
    "${XG_GAME_ROOT}/src/field/f_80086D8C.c"
    "${XG_GAME_ROOT}/src/field/f_8009BB0C.c")
xg_port_test(talknexttest src/game/field/test/talknexttest.c
    $<TARGET_OBJECTS:fieldflagbranch_code> $<TARGET_OBJECTS:talknext_code> $<TARGET_OBJECTS:fieldaction_code>
    PORT src/extras/talk_next.c src/extras/gallery_refs.c
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)
