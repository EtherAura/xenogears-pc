# Saves backup (system/backup.c): a folder into a .zip and back, damaged archives refused, quitting mid-backup.
# test: plain
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(backup_quit src/system/quit.c)
endif()
xg_port_test(backuptest src/system/test/backuptest.c
    PORT src/system/backup.c src/system/settings.c src/system/statefile.c src/system/statecodec.c
    src/system/release.c third_party/monocypher/monocypher.c third_party/monocypher/monocypher-ed25519.c
    ${backup_quit} LIBS SDL3::SDL3 m)
if(backup_quit)
    target_link_options(backuptest PRIVATE
        -Wl,--wrap=SDL_ShowSaveFileDialog -Wl,--wrap=SDL_ShowOpenFileDialog
        -Wl,--wrap=SDL_WriteIO -Wl,--wrap=SDL_RenamePath -Wl,--wrap=SDL_CreateThreadRuntime)
endif()
