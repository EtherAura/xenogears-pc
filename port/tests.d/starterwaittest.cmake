# A restart waits for the starter's last write, even if its main thread has already exited.
# test: plain
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(starter_code src/system/engine.c src/system/settings.c)
    set(starter_libs SDL3::SDL3 pthread)
endif()
xg_port_test(starterwaittest src/system/test/starterwaittest.c PORT ${starter_code} LIBS ${starter_libs})
