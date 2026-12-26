# Mirror match and party-vs-party statics (game/battle/mirror.c): hostile saved indices and counts stay in bounds.
# GC drops unused retail callees.
# test: plain
xg_port_test(mirrorstatictest src/game/battle/test/mirrorstatictest.c GC)
