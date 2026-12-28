# Deathblow strings and counts, checked against one attack at a time.
# test: plain
# run: gameplay_coachtest-default ""
# run: gameplay_coachtest-other 2
xg_gameplay_test(gameplay_coachtest SOURCES src/game/main/test/coachtest.c src/game/main/coach.c)
