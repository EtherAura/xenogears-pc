# Achievements client (casual mode only; system/achievements.c) and PS1 disc fingerprint (cd/verify.c):
# synthetic ISO fingerprint, local 127.0.0.1 fake server (login, load, User-Agent, casual-only, unlock,
# standing-still progress preservation, disc change, automated-run refusal, stalled-server shutdown).
# test: plain
xg_port_test(achievementstest src/system/test/achievementstest.c
    PORT src/system/achievements.c src/system/http.c src/cd/verify.c ${XG_DISC_PORT} ${XG_RCHEEVOS_SOURCES}
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/rcheevos/include"
             "${CMAKE_CURRENT_SOURCE_DIR}/third_party/rcheevos/src"
    OPTIONS -Wall -Wextra -Wno-unused-parameter
    LIBS SDL3::SDL3 m $<$<BOOL:${WIN32}>:winhttp> $<$<BOOL:${WIN32}>:ws2_32>)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # The two processes script their own replies without opening network sockets.
    target_compile_definitions(achievementstest PRIVATE XG_PENDING_PROCESS_TEST)
    target_link_options(achievementstest PRIVATE -Wl,--wrap=httpSend)
endif()
