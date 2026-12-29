# Ready-made heroes from the real disc images (card/heroes_game.c, party_game.c, heroes.c): Disc 1 and Disc 2 of the
# build's release, and a disc of the other one, refused. tools/port_tests.py plans it (Runner.plan_own).
# test: planned
xg_port_test(heroesdisctest src/card/test/heroesdisctest.c GC PORT src/card/heroes_game.c src/card/heroes.c
    src/card/heroes_names.c src/system/gametext_pack.c
    src/card/heroes_equip.c src/card/heroes_gear.c src/card/heroes_hand.c src/card/party_game.c
    src/card/party.c src/card/saves.c src/card/fs.c src/card/mcs.c src/card/image.c
    src/card/savecheck.c src/system/gametext_disc.c src/system/gametext_font.c src/cd/verify.c ${XG_DISC_PORT}
    src/system/settings.c LIBS SDL3::SDL3)
