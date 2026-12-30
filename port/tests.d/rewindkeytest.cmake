# test: plain
# The keyboard poll and the menu's key, with the same settings and parser as the game.
xg_port_test(rewindkeytest src/system/test/rewindkeytest.c GC
    PORT src/system/rewindkey.c src/system/battlespeed.c src/system/settings.c LIBS SDL3::SDL3)
