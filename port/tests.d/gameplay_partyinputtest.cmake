# test: plain
# run: gameplay_partyinputtest-unset unset
xg_gameplay_code(gameplay_partyinput_code "${XG_GAME_ROOT}/src/battle/b_80089B50.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/game/battle/versus.c")
xg_gameplay_test(gameplay_partyinputtest SOURCES src/game/battle/test/partyinputtest.c
    GAME gameplay_partyinput_code HOST src/system/partylead.c)
