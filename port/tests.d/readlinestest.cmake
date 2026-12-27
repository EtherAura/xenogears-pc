# The lines read in each game (system/readlines.c, included whole, with gameid.c): a text's number and where it ends,
# new games, saves, states and the rewind, the files and what is wrong with them. No disc.
# test: planned
# run: readlinestest {scratch}
xg_port_test(readlinestest src/system/test/readlinestest.c PORT src/system/gameid.c LIBS SDL3::SDL3 m)
