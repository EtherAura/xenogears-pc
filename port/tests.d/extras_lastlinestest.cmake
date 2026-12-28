# The last texts of each game (extras/lastlines.c, included whole, with gameid.c for its file's place), fed from a
# made-up backlog: the list's limits, texts that grow or are said twice, games in turn, the file and what is wrong
# with it, and which texts are the player's own story's. No disc.
# test: planned extras
# run: extras_lastlinestest {scratch}
xg_port_test(extras_lastlinestest src/extras/test/lastlinestest.c PORT src/system/gameid.c
    INCLUDES "${XG_EXTRAS_DIR}" LIBS SDL3::SDL3 m)
