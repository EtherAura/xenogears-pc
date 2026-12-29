# A photo's frame and caption: the same layout at every size, no word outside, in every language, with no window or GPU.
# test: plain
xg_port_test(ui_photo_frametest src/ui/test/photo_frametest.cpp src/ui/photo_frame.cpp src/ui/skin.cpp src/ui/l10n.cpp
    src/ui/place_names.cpp src/extras/field_locations.cpp ${XG_IMGUI_TEST_SOURCES} CXX
    PORT src/system/settings.c INCLUDES "${XG_IMGUI_DIR}" "${CMAKE_BINARY_DIR}/gen" LIBS SDL3::SDL3)
add_dependencies(ui_photo_frametest ui_l10n)
