# Ready-made heroes on synthetic shop and item tables, compared with the game's equipment calculations.
# test: plain
xg_gameplay_test(heroes_equiptest SOURCES src/card/test/heroes_equiptest.c src/card/heroes_game.c src/card/heroes_names.c
    GAME gameplay_bugfix_save_code PORT src/card/heroes.c src/card/heroes_equip.c src/card/heroes_gear.c src/card/heroes_hand.c
    src/card/party.c src/card/saves.c src/card/fs.c src/card/mcs.c src/card/image.c
    src/card/savecheck.c src/system/gametext_disc.c src/system/gametext_pack.c
    src/cd/verify.c ${XG_DISC_PORT})
# Supply made-up compressed members to the real reader and LZSS decoder.
target_compile_definitions(heroes_equiptest PRIVATE gtImageFile=heroTestFile gtImageMember=heroTestMember
    gtImageRegion=heroTestRegion)
