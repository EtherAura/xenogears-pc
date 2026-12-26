# Restart the combined executable after its path or execute permissions change.
# test: plain
xg_port_test(restartpathtest src/system/test/restartpathtest.c src/system/engine.c
    PORT src/system/net.c DEFINES XG_ENGINE_BOTH=1 XG_BOTH_RELEASES=1
    LIBS SDL3::SDL3 $<$<BOOL:${WIN32}>:ws2_32>)
