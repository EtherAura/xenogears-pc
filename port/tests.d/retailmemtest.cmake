# The game's memory by PS1 address (system/retailmem.c, with memory.c's overlay loads and the PS1 heap's model) on a
# small schema of its own.
# test: plain
xg_port_test(retailmemtest src/system/test/retailmemtest.c src/game/main/retailheap.c PORT src/system/retailmem.c
    src/system/memory.c src/system/stateschema.c src/system/json.c src/system/statecodec.c)
