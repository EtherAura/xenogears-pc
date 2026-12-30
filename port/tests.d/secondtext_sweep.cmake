# Check word counts here. Supply discs and packs for the sweep (secondtext_sweep.c).
# test: plain
xg_port_test(secondtext_sweep src/system/test/secondtext_sweep.c GC
    PORT src/system/gametext_live.c src/system/gametext_second.c src/system/gametext_pages.c src/system/gametext_font.c
    src/system/gametext_pack.c src/system/gametext_disc.c src/cd/verify.c ${XG_DISC_PORT} src/system/settings.c
    LIBS SDL3::SDL3)
