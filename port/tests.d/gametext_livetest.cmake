# test: plain
xg_port_test(gametext_livetest src/system/test/gametext_livetest.c GC
    PORT src/system/gametext_live.c src/system/gametext_live_window.c
    src/system/gametext_font.c)
