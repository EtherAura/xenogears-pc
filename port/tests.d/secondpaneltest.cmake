# Real panel, catalogs and asset reader on synthetic US and JP discs.
# test: planned
# run: secondpaneltest-us US
# run: secondpaneltest-jp JP
xg_port_test(secondpaneltest src/ui/test/secondpaneltest.cpp src/ui/secondpanel.cpp src/ui/assets.cpp src/ui/l10n.cpp
    CXX GC PORT src/system/gametext_pack.c src/system/settings.c INCLUDES "${CMAKE_BINARY_DIR}/gen" LIBS SDL3::SDL3)
add_dependencies(secondpaneltest ui_jukebox_font ui_l10n)
