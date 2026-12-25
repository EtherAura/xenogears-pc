# The metronome for two players (game/field/minigame_field.c, included whole): its counts with all their digits, whose
# turn is next and whose press answers the bank, in the US release's words.
# test: plain
xg_port_test(minigame_metrotest src/game/field/test/minigame_metrotest.c src/game/main/arena.c GC VERSION US)
