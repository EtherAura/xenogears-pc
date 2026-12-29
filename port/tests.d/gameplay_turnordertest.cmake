# Who acts next in battle, as it is shown: the log's line, the column, and the settings.
# test: plain
# run: gameplay_turnordertest-write write {scratch:saved}/settings.ini
# run: gameplay_turnordertest-read read {scratch:saved}/settings.ini
xg_gameplay_code(gameplay_turnorder_code "${CMAKE_CURRENT_SOURCE_DIR}/src/game/main/turnorder.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/game/main/turnforecast.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/game/main/turnpicture.c")
xg_gameplay_test(gameplay_turnordertest SOURCES src/game/main/test/turnordertest.c GAME gameplay_turnorder_code)
