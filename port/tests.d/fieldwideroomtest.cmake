# test: plain
# Reuse wide.c from the field speed test. GC drops the renderer.
xg_port_test(fieldwideroomtest src/game/field/test/fieldwideroomtest.c
    $<TARGET_OBJECTS:fieldspeedtest_wide> PORT src/system/wide_room_note.c
    GC OPTIONS -fno-pie LINK_OPTIONS -no-pie)
