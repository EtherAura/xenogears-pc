# The dialogue backlog's capture (backlog.c, xg-htn.57): the printer's calls
# as dialog.c makes them, the screens, captions, its controls.
# test: plain
xg_port_test(backlogtest src/system/test/backlogtest.c GC PORT src/system/backlog.c src/system/settings.c
    src/system/selectchord.c src/system/gametext_pages.c src/system/gametext_font.c LIBS SDL3::SDL3 m)
