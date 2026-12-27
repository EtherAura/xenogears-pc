# Who acts next in battle: the forecast against the game's own clock on made-up battles, and the switch.
# test: plain
# run: gameplay_turnordertest-unset ""
# run: gameplay_turnordertest-other 2
xg_gameplay_code(gameplay_turnorder_code "${CMAKE_CURRENT_SOURCE_DIR}/src/game/main/turnorder.c")
xg_gameplay_test(gameplay_turnordertest SOURCES src/game/main/test/turnordertest.c PORT ${XG_PW_TEST_PORT}
    GAME gameplay_turnorder_code gameplay_combat_code gameplay_pwb_code gameplay_cheats_code HOST src/gte/libgte.c)
if(NOT WIN32)
    # The functions the combat test wraps, rand() among them.
    get_target_property(xg_combat_wraps gameplay_combattest LINK_OPTIONS)
    list(FILTER xg_combat_wraps INCLUDE REGEX "--wrap=")
    target_link_options(gameplay_turnordertest PRIVATE ${xg_combat_wraps})
endif()
