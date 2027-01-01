# Memory cards > Saves > Load, using made-up card images and the game's save reader.
# test: plain
xg_port_test(ui_card_loadtest src/ui/test/card_loadtest.cpp CXX
    PORT src/card/saves.c src/card/fs.c src/card/mcs.c src/card/image.c src/card/savecheck.c src/system/settings.c
    LIBS SDL3::SDL3)
