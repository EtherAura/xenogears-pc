# Where a save state was made, in words (ui/place_names.h): every area of the rooms' table is shown or left out by
# name, a room's area, each of the game's modes, and the label for what has no name.
# test: plain
xg_port_test(ui_place_namestest src/ui/test/place_namestest.cpp src/ui/place_names.cpp
    src/extras/field_locations.cpp CXX)
