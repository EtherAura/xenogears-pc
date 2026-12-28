# A second reading of one dialogue entry. Images in memory, packs in scratch.
# test: planned
# run: gametext_secondtest {scratch}
xg_port_test(gametext_secondtest src/system/test/gametext_secondtest.c GC PORT src/system/gametext_second.c
    src/system/gametext_font.c src/system/gametext_pack.c src/system/gametext_names.c src/extras/gallery_refs.c
    src/cd/verify.c ${XG_DISC_PORT} src/system/settings.c LIBS SDL3::SDL3)
