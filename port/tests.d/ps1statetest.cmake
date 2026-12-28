# A made-up program and PS1 memory, plain and gzip.
# test: plain
xg_port_test(ps1statetest src/system/test/ps1statetest.c PORT src/system/ps1state.c src/system/ps1unpack.c
    third_party/puff/puff.c third_party/libchdr/deps/zstd-1.6.0/zstddeclib.c
    LIBS SDL3::SDL3)
