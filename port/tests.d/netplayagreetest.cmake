# What both machines must work out alike before a match (system/netplay.c whole): which discs play together, and a
# minigame match's characters from the host's and the joiner's. The disc's report is the test's own.
# test: plain
xg_port_test(netplayagreetest src/system/test/netplayagreetest.c GC PORT src/system/netplay_core.c src/system/net.c
    src/system/settings.c src/system/minigame.c LIBS SDL3::SDL3 $<$<BOOL:${WIN32}>:ws2_32>)
