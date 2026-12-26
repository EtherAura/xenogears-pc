# The extras picker reads just the current folder (xg-e6d1d).
# test: planned extras
# run: extras_pickerlisttest {scratch}
xg_port_test(extras_pickerlisttest src/extras/test/pickerlisttest.cpp CXX GC
    INCLUDES "${XG_EXTRAS_DIR}" "${XG_IMGUI_DIR}" LIBS SDL3::SDL3 m)
if(WIN32)
    # The PE linker resolves the unused drawing code too.
    target_sources(extras_pickerlisttest PRIVATE ${XG_IMGUI_TEST_SOURCES})
endif()
