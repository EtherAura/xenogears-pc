# The game text arena and proportional printer (system/gametext.c) and the glyph snapshot bank
# (system/gametext_font.c) from a hostile state (system/test/statehostile.h): GC drops unused disc and pack code,
# so it links on ELF hosts only. tools/test_state_parts.py builds it with the memory checkers too.
# test: plain
xg_port_test(gametexthostiletest src/system/test/gametexthostiletest.c GC LIBS SDL3::SDL3)
