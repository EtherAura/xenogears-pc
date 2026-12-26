# Tables TSV bytes, failed writes and Export all (xg-0e5un).
# test: planned extras
# run: extras_tableexporttest {scratch}
xg_port_test(extras_tableexporttest src/extras/test/tableexporttest.cpp CXX GC PORT src/extras/writers.c
    INCLUDES "${XG_EXTRAS_DIR}" "${XG_IMGUI_DIR}" LIBS SDL3::SDL3 m)
