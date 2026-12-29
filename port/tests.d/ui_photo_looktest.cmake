# The Look's list in the photo screen's real panel, with no game, window or GPU.
# test: plain
xg_port_test(ui_photo_looktest src/ui/test/photo_looktest.cpp src/ui/photo.cpp src/ui/photo_look.cpp src/ui/l10n.cpp
    ${XG_IMGUI_TEST_SOURCES} CXX PORT src/system/photo_view.c src/system/settings.c
    INCLUDES "${XG_IMGUI_DIR}" "${CMAKE_BINARY_DIR}/gen" LIBS SDL3::SDL3 m)
add_dependencies(ui_photo_looktest ui_l10n)
