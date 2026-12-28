# test: plain
# The field's copy and the story rule with the real state passes, synthetic game data.
xg_port_test(storyendtest src/system/test/storyendtest.c src/game/field/storycopy.c GC
    PORT src/system/storyend.c src/system/statecodec.c LIBS SDL3::SDL3)
