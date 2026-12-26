# The game's title overlay, with an ImGui font and a clock driven by the test.
# test: plain
xg_port_test(ui_titlecardtest src/ui/test/titlecardtest.cpp src/ui/titlecard.cpp ${XG_IMGUI_TEST_SOURCES} CXX
    INCLUDES "${XG_IMGUI_DIR}")
