# Saves backup (system/backup.c): a folder into a .zip and back; damaged archives refused.
# test: plain
xg_port_test(backuptest src/system/test/backuptest.c PORT src/system/backup.c src/system/settings.c LIBS SDL3::SDL3 m)
