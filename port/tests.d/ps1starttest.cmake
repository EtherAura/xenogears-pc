# Enter a room from synthetic PS1 memory and a disc's programs.
# test: plain
xg_port_test(ps1starttest src/system/test/ps1starttest.c PORT src/system/ps1start.c src/system/options.c
    src/system/ps1state.c src/system/ps1unpack.c src/card/party.c src/card/savecheck.c
    third_party/puff/puff.c third_party/libchdr/deps/zstd-1.6.0/zstddeclib.c
    LIBS SDL3::SDL3)
