# Which engine and which release a start stays with (system/engine.c whole, as the file with both engines and both
# releases builds it): the setting, XG_ENGINE_PICK and XG_RELEASE_PICK, each case in a process of its own.
# test: plain
xg_port_test(system_enginetest src/system/test/enginetest.c GC PORT src/system/settings.c LIBS SDL3::SDL3
    DEFINES XG_ENGINE_BOTH=1 XG_BOTH_RELEASES=1)
