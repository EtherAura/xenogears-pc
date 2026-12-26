# Setup's disc selection across a restart into the other release, including a failed settings write.
# test: plain
xg_port_test(releasedisctest src/system/test/releasedisctest.c src/system/engine.c src/system/settings.c
    DEFINES XG_ENGINE_BOTH=1 XG_BOTH_RELEASES=1 LIBS SDL3::SDL3)
