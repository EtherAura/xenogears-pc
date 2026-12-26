# What a restart starts (system/engine.c whole, as the file with both engines and both releases builds it): the
# arguments and variables of the new process for a change of engine, the setup screen again, the other release's
# setup screen and an update, each really started.
# test: plain
xg_port_test(enginerestarttest src/system/test/enginerestarttest.c GC PORT src/system/settings.c LIBS SDL3::SDL3
    DEFINES XG_ENGINE_BOTH=1 XG_BOTH_RELEASES=1)
