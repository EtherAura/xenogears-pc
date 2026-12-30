# A snapshot of a story or save, and the place and room counts. Drop the
# unused drawing function so this exercises the picker without a window.
# test: plain extras
xg_port_test(extras_treasuretest src/extras/test/treasuretest.cpp src/extras/save_choice.cpp
    PORT src/extras/save_vars.c CXX GC INCLUDES "${XG_IMGUI_DIR}")
