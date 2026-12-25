# The launcher's choice of engine and release (launcher/engines.c whole, in the file with both releases): the entries
# asked, their order, their arguments and the two pick variables, on stand-in entries.
# test: plain
xg_port_test(launcher_enginestest src/launcher/test/enginestest.c DEFINES XG_BOTH_RELEASES=1)
