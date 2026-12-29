# Story dialogue and place names, with made-up game windows and the real page setter.
# test: plain
xg_port_test(secondtext_placestest src/system/test/secondtext_placestest.c GC PORT src/system/secondtext.c
    src/system/gametext_pages.c src/system/gametext_font.c src/system/battlespeed.c src/system/settings.c LIBS SDL3::SDL3)
