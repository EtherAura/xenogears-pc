# The question at the start after a crash, and the window "Report a problem" (ui/report.cpp, xg-06zbk): pad, mouse,
# finger and keyboard, what the buttons open and when, the same crash not asked about again. Nothing is opened; its
# settings file is in the scratch folder that it gets as its argument.
# test: planned
# run: crashquestiontest {scratch}
xg_port_test(crashquestiontest src/ui/test/crashquestiontest.cpp src/ui/report.cpp ${XG_IMGUI_TEST_SOURCES} CXX
    DEFINES XG_UPDATER=1 PORT src/system/settings.c third_party/qrcodegen/qrcodegen.c
    INCLUDES "${XG_IMGUI_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/third_party/qrcodegen" LIBS SDL3::SDL3)
