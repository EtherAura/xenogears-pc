# Two languages at once: the window whose line is swapped, the press, and the panel over it, with made-up windows.
# test: plain
xg_port_test(secondtexttest src/system/test/secondtexttest.c GC PORT src/system/secondtext.c
    src/system/gametext_pages.c src/system/gametext_font.c src/system/battlespeed.c src/system/settings.c LIBS SDL3::SDL3)
