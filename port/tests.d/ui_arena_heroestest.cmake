# The ready-made heroes in the party pickers of the versus battles and the boss gauntlet (ui/arena_saves.cpp), with
# stand-ins for the menu's rows and controls, the cards, the settings and the maker of the heroes.
# test: plain
xg_port_test(ui_arena_heroestest src/ui/test/arena_heroestest.cpp src/ui/arena_saves.cpp src/ui/heropage.cpp
    ${XG_IMGUI_TEST_SOURCES} CXX
    INCLUDES "${XG_IMGUI_DIR}" LIBS SDL3::SDL3)
