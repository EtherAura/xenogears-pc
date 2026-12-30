# Restart on Linux and FreeBSD replaces the running process (execve) after the exit handlers finish.
# test: plain
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" OR CMAKE_SYSTEM_NAME STREQUAL "FreeBSD")
    set(exec_restart_src src/system/engine.c)
    set(exec_restart_port src/system/quit.c src/system/settings.c src/system/cores.c src/system/net.c
        src/system/crashlog.c src/system/logaddress.c src/system/runlog.c src/system/symbols.c)
    set(exec_restart_libs SDL3::SDL3 pthread)
endif()
xg_port_test(execrestarttest src/system/test/execrestarttest.c ${exec_restart_src}
    PORT ${exec_restart_port} DEFINES XG_ENGINE_BOTH=1 XG_BOTH_RELEASES=1 LIBS ${exec_restart_libs})
