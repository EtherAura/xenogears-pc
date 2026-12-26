# The guard over a converted state (system/stateconvert.c stateConvertGuard): what stays of each word the game takes for
# an address, its memory's blocks and their parts, the platform's parts.
# test: plain
xg_port_test(stateguardtest src/system/test/stateguardtest.c
    PORT src/system/stateconvert.c src/system/stateschema.c src/system/json.c src/system/statecodec.c)
