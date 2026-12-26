# XG_QUIT_AT end-event schedule (system/quit_at.c, included whole) from a hostile state (system/test/statehostile.h):
# NaN, infinite, or far-future queued times. tools/test_state_parts.py builds it with the memory checkers too.
# test: plain
xg_port_test(quitathostiletest src/system/test/quitathostiletest.c LIBS SDL3::SDL3 m)
