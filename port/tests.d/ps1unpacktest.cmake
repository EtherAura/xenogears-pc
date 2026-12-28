# A PS1 state in one stream, in pieces and inside another file.
# test: plain
xg_port_test(ps1unpacktest src/system/test/ps1unpacktest.c PORT src/system/ps1state.c src/system/ps1unpack.c
    third_party/puff/puff.c third_party/libchdr/deps/zstd-1.6.0/zstddeclib.c
    LIBS SDL3::SDL3)
