# Battle module statics (game/battle/com.c, gearpose.c, widetest.c, preview.c, fxview.c, enemyinfo.c, and
# battle_fx_screen_ripple/fxview.c): hostile saved values stay within bounds. GC drops unused retail callees.
# test: plain
xg_port_test(battlestatictest src/game/battle/test/battlestatictest.c src/game/main/hudtext.c GC)
