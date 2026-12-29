# Made-up equipment, shops and name banks through the party maker, the real text decoder and the heroes' menu mode.
# test: plain
xg_port_test(heroes_handtest src/card/test/heroes_handtest.c src/card/heroes_names.c GC
    PORT src/card/heroes.c src/card/heroes_equip.c src/card/heroes_hand.c src/card/heroes_gear.c
    src/card/party.c src/card/saves.c src/card/savecheck.c src/system/gametext_disc.c src/system/gametext_pack.c
    src/system/heromenu.c
    LIBS SDL3::SDL3)
target_compile_definitions(heroes_handtest PRIVATE gtImageFile=handTestFile gtImageMember=handTestMember
    gtImageRegion=handTestRegion)
