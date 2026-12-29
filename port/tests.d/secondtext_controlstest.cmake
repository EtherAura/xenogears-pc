# The second language and its controls, with a temporary text pack.
# test: planned
# run: secondtext_controlstest {scratch}
xg_port_test(secondtext_controlstest src/system/test/secondtext_controlstest.c GC
    PORT src/system/secondtext.c src/system/battlespeed.c src/system/selectchord.c src/system/settings.c src/system/gametext_pack.c
    src/system/gametext_pages.c src/system/gametext_font.c src/system/photo_mode.c
    LIBS SDL3::SDL3)
