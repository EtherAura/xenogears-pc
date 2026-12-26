# Versus battle statics (game/battle/versus.c): hostile saved planMode, drawAt, planLen, opDraws, and outcomeCount
# stay within bounds. GC drops unused retail callees.
# test: plain
xg_port_test(versusstatictest src/game/battle/test/versusstatictest.c GC)
