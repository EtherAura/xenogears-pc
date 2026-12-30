# test: plain
# Each run reads the switch once. Give the signs and the effective leaders.
# run: partyleadtest-first 2cy 2yy
# run: partyleadtest-middle y2y y2y
# run: partyleadtest-last cy2 yy2
# run: partyleadtest-computer ccc yyy
# run: partyleadtest-short 2y 2yy
# run: partyleadtest-wrong x2? y2y
# run: partyleadtest-default yyy yyy
xg_port_test(partyleadtest src/system/test/partyleadtest.c PORT src/system/partylead.c LIBS SDL3::SDL3)
