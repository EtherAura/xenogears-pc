# A random battle without a change of music, in a room or on the world map: what a score is by its name, when the
# song goes on, and the stopped copy the world map leaves.
# test: plain
xg_gameplay_code(gameplay_battlemusic_code "${CMAKE_CURRENT_SOURCE_DIR}/src/game/main/songkind.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/game/main/battlemusic.c" "${CMAKE_CURRENT_SOURCE_DIR}/src/game/main/sound_pc.c"
    "${XG_GAME_ROOT}/src/main/sound.c" "${XG_GAME_ROOT}/src/main/sequencer.c")
xg_gameplay_test(gameplay_battlemusictest SOURCES src/system/test/battlemusictest.c GAME gameplay_battlemusic_code)
