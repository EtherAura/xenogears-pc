# Ready-made heroes (card/heroes.c) on made-up tables, their numbers and moves held against the game's own level-ups.
# test: plain
xg_gameplay_test(heroestest SOURCES src/card/test/heroestest.c GAME gameplay_reward_code
    PORT src/card/heroes.c src/card/heroes_equip.c src/card/heroes_gear.c src/card/heroes_hand.c
    src/card/party.c src/card/saves.c src/card/fs.c src/card/mcs.c src/card/image.c
    src/card/savecheck.c src/system/gametext_disc.c src/cd/verify.c ${XG_DISC_PORT})
