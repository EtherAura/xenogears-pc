# Ready-made heroes on invented Gear parts and shops.
# test: plain
xg_port_test(heroes_geartest src/card/test/heroes_geartest.c GC PORT src/card/heroes.c src/card/heroes_equip.c
    src/card/heroes_gear.c src/card/heroes_hand.c src/card/party.c src/card/saves.c src/card/fs.c src/card/mcs.c src/card/image.c
    src/card/savecheck.c src/system/gametext_disc.c src/system/gametext_font.c src/cd/verify.c ${XG_DISC_PORT}
    src/system/settings.c LIBS SDL3::SDL3)
