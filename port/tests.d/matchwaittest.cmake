# The wait between asking for a match and its first picture (system/matchwait.c): when the picture and the sound are
# held, when its vblanks run on the stepped clock, and that all of it is as before afterwards.
# test: plain
xg_port_test(matchwaittest src/system/test/matchwaittest.c PORT src/system/matchwait.c LIBS SDL3::SDL3)
