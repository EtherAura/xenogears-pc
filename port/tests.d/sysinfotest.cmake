# The system, the graphics chip and its driver for a bug report (system/sysinfo.c): os-release files, one line each.
# test: plain
xg_port_test(sysinfotest src/system/test/sysinfotest.c PORT src/system/sysinfo.c)
