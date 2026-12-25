# The ways between fields and the names they carry (extras/tables.c) on made-up scripts; the test includes tables.c
# itself, the disc and its script reader stubbed.
# test: plain extras
xg_port_test(extras_tablesexitstest src/extras/test/tablesexitstest.c PORT src/extras/gallery_refs.c
    INCLUDES "${XG_EXTRAS_DIR}" LIBS SDL3::SDL3 m)
