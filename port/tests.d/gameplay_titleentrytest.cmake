# Only New Game at the title starts a fresh game record.
# test: plain
xg_gameplay_code(gameplay_titleentry_code "${XG_GAME_ROOT}/src/menu/m_801C531C.c")
xg_gameplay_test(gameplay_titleentrytest SOURCES src/system/test/titleentrytest.c
    $<TARGET_OBJECTS:gameplay_titleentry_code>)
