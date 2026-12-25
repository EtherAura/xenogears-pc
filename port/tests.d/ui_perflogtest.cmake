# The performance log's file (ui/perflog.h, xg-i6kna), in processes of the test's own: its whole text, the summary of a
# log still open at the process's exit (after SDL_Quit) and of one closed before it, a file that cannot be written to
# its end, and two logs of one second.
# test: plain
xg_port_test(ui_perflogtest src/ui/test/perflogtest.cpp CXX LIBS SDL3::SDL3)
