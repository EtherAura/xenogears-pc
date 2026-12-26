# The asset browser's WAV exports on synthetic banks (xg-ghmpl).
# test: planned extras
# run: extras_browserwavtest {scratch}
xg_port_test(extras_browserwavtest src/extras/test/browserwavtest.cpp src/extras/export_manifest.cpp
    src/extras/verbs.cpp CXX GC PORT src/extras/writers.c
    INCLUDES "${XG_EXTRAS_DIR}" "${XG_IMGUI_DIR}" LIBS SDL3::SDL3 m)
