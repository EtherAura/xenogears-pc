# Separate processes give the preview and Gallery fresh process-wide streams.
# test: planned extras
# run: extras_audioretrytest 1
# run: extras_audioretrytest-unavailable 3
# run: extras_audioretrytest-ready 0
xg_port_test(extras_audioretrytest src/extras/test/audioretrytest.cpp CXX GC
    PORT src/extras/preview.c src/extras/gallery_movie.c
    INCLUDES "${XG_EXTRAS_DIR}" "${XG_IMGUI_DIR}" LIBS SDL3::SDL3 m)
