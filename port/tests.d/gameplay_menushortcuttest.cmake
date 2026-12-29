# The game's main menu loop and dispatcher, with a synthetic room, world map and menu pages.
# test: plain
xg_gameplay_code(gameplay_menushortcut_code "${XG_GAME_ROOT}/src/menu/m_801C531C.c" "${XG_GAME_ROOT}/src/main/pad.c")
xg_port_test(gameplay_menushortcuttest src/game/menu/test/menushortcuttest.c ${XG_MENU_SHORTCUT}
    $<TARGET_OBJECTS:gameplay_menushortcut_code> PORT src/system/fieldspeed.c
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie> LIBS SDL3::SDL3)
