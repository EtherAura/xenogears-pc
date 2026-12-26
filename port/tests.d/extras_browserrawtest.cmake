# The asset browser's raw exports on a stub disc, including a failed close (xg-nrboz).
# test: planned extras
# run: extras_browserrawtest {scratch}
xg_port_test(extras_browserrawtest src/extras/test/browserrawtest.cpp src/extras/export_manifest.cpp
    src/extras/verbs.cpp CXX GC PORT src/extras/writers.c
    INCLUDES "${XG_EXTRAS_DIR}" "${XG_IMGUI_DIR}" LIBS SDL3::SDL3 m)
