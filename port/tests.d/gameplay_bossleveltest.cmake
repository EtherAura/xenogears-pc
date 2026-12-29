# A gauntlet's bosses at the party's level on made-up parties and bosses: against the battle's own damage formulas, with
# the difficulty on top, and through what their scripts read and set.
# test: plain
xg_gameplay_test(gameplay_bossleveltest SOURCES src/system/test/bossleveltest.c PORT src/system/boss_level.c
    ${XG_PW_TEST_PORT} GAME gameplay_deathblow_code gameplay_pwb_code)
