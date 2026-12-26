# Game-main module statics (game/main/statetypes.c, retailheap.c, text_image.c, arena.c, gauntlet.c, render.c):
# hostile saved values stay in bounds under ASan and UBSan.
# test: plain
xg_port_test(mainstatictest src/game/main/test/mainstatictest.c)
