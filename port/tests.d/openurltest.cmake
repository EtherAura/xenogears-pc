# A web page in the browser, a folder in the file manager (system/openurl.c): the addresses; nothing is opened.
# test: plain
xg_port_test(openurltest src/system/test/openurltest.c LIBS SDL3::SDL3)
