# The photo screen's real input, camera and draw lists, with no window or GPU.
# test: plain
xg_port_test(ui_phototest src/ui/test/phototest.cpp src/ui/photo.cpp src/ui/photo_frame.cpp src/ui/photo_pose.cpp src/ui/l10n.cpp
    src/ui/place_names.cpp src/extras/field_locations.cpp ${XG_IMGUI_TEST_SOURCES} CXX
    PORT src/system/photo_view.c src/system/photo_sheet.c src/system/settings.c INCLUDES "${XG_IMGUI_DIR}" "${CMAKE_BINARY_DIR}/gen" LIBS SDL3::SDL3 m)
add_dependencies(ui_phototest ui_l10n)
