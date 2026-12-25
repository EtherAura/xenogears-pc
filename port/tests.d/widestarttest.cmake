# A match started from a game in progress (system/arena.c) shows none of that game's textures: the field's first
# picture, its wide copy with the margins, and the capture it fades out; the game's own conversion of that picture
# (gameplay_fieldmovie_code: f_800A55B8.c) and the real wide picture (gpu/wide.c), on a VRAM in memory.
# test: plain
xg_port_test(widestarttest src/gpu/test/widestarttest.c $<TARGET_OBJECTS:gameplay_fieldmovie_code>
    PORT src/system/arena.c src/system/minigame.c src/gpu/wide.c
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie> LIBS SDL3::SDL3 Vulkan::Headers m)
