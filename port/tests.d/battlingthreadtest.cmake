# Battling's coroutine (game/battling/thread.c): it runs, waits and goes on; words of a save state from elsewhere lead
# to no stack but its own two, and a stackless load starts battlingMain's task.
# test: plain
xg_port_test(battlingthreadtest src/game/battling/test/battlingthreadtest.c)
