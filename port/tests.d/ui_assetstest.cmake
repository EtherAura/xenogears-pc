# The menu's font (ui/assets.cpp whole, xg-3ifka): the glyph each character gets on a Japanese and on a US disc and
# its picture, on made-up fonts behind stand-ins for the drive (no game data). The search for a Japanese image near a
# US game: the files it asks about and their order, on empty files in a temporary folder. Reading the look again after
# a failure (xg-95oer): the memory held, no search until it is whole, then a good read, with a made-up menu file.
# That file with damaged sizes (xg-i9ejq): refused, not read outside it. U+2019 drawn as ' (xg-n5q2n).
# test: plain
xg_port_test(ui_assetstest src/ui/test/assetstest.cpp CXX GC PORT src/system/gametext_pack.c
    INCLUDES "${CMAKE_BINARY_DIR}/gen" LIBS SDL3::SDL3)
add_dependencies(ui_assetstest ui_jukebox_font)
