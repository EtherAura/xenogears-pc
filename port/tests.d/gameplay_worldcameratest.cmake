# The world camera target in the real update loop, including scripted headings.
# test: plain
xg_port_test(gameplay_worldcameratest src/system/test/worldcameratest.c
    $<TARGET_OBJECTS:gameplay_worldmapentryinput_code>
    PORT src/system/freecam.c src/system/settings.c GC LIBS SDL3::SDL3 m
    OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie>)
