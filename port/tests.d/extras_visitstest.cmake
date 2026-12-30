# Visit records from the running story and two snapshots of it, without real cards or discs.
# test: planned extras
# run: extras_visitstest {scratch}
xg_port_test(extras_visitstest src/extras/test/visitstest.c
    PORT src/extras/save_vars.c src/system/gameid.c LIBS SDL3::SDL3 m)
