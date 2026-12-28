# The extras picker's directory listing and navigation.
# test: planned extras
# run: extras_pickerlisttest {scratch}
xg_port_test(extras_pickerlisttest src/extras/test/pickerlisttest.cpp ${XG_IMGUI_TEST_SOURCES} CXX GC
    INCLUDES "${XG_EXTRAS_DIR}" "${XG_IMGUI_DIR}" LIBS SDL3::SDL3 m)
