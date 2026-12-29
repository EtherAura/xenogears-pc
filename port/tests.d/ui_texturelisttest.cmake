# The textures a menu's renderer gives back at the game's end, with no game, window or GPU.
# test: plain
xg_port_test(ui_texturelisttest src/ui/test/texturelisttest.cpp ${XG_IMGUI_TEST_SOURCES} CXX
    INCLUDES "${XG_IMGUI_DIR}")
