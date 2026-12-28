# Restore a card block written by the menu, with synthetic text and Gear tables.
# test: plain
xg_gameplay_code(gameplay_loadsave_code "${XG_GAME_ROOT}/src/menu/m_801E3088.c"
    "${XG_GAME_ROOT}/src/menu/m_801C8D78.c" "${XG_GAME_ROOT}/src/main/dialog.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/game/main/convert.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/game/main/gauntlet_boot.c")
xg_gameplay_test(gameplay_loadsavetest SOURCES src/system/test/gameloadtest.c
    PORT src/system/gameid.c GAME gameplay_loadsave_code
    HOST src/card/savecheck.c ${XG_PW_TEST_PORT} src/system/pwmenu.c)
