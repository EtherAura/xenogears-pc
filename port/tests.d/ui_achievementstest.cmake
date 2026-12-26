# System > Achievements UI, settings.ini neutrality, unavailable notices, token lifecycle,
# unlock toast queue, progress/challenge/disconnect overlays, progress list, and badge cache
# (ui/achievements.cpp, system/achievements.c, system/settings.c, gpu/pngfast.c): loopback 127.0.0.1 only.
# test: plain
xg_port_test(ui_achievementstest src/ui/test/achievementstest.cpp src/ui/achievements.cpp
    ${XG_IMGUI_TEST_SOURCES} CXX
    PORT src/system/achievements.c src/system/http.c src/system/settings.c src/gpu/pngfast.c ${XG_RCHEEVOS_SOURCES}
    INCLUDES "${XG_IMGUI_DIR}"
             "${CMAKE_CURRENT_SOURCE_DIR}/third_party/rcheevos/include"
             "${CMAKE_CURRENT_SOURCE_DIR}/third_party/rcheevos/src"
    LIBS SDL3::SDL3 m $<$<BOOL:${WIN32}>:winhttp> $<$<BOOL:${WIN32}>:ws2_32>)
