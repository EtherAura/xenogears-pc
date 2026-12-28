# What a bug report takes from the game (ui/reportfiles.cpp, xg-06zbk): its ZIP's texts, the logs only if the player
# leaves them in and without a folder of the player's, the newest crash, the form's facts. Its logs are in the scratch
# folder that it gets as its argument.
# test: planned
# run: ui_reportfilestest {scratch}
xg_port_test(ui_reportfilestest src/ui/test/reportfilestest.cpp src/ui/reportfiles.cpp src/ui/buildrev.cpp CXX
    PORT src/system/settings.c INCLUDES "${CMAKE_BINARY_DIR}/gen" "${XG_IMGUI_DIR}" LIBS SDL3::SDL3)
add_dependencies(ui_reportfilestest ui_buildrev)
