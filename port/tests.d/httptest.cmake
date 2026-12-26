# One HTTPS request through the system's own HTTPS (system/http.c), against a server the test starts on 127.0.0.1: GET,
# POST, errors with a body, redirects, answers too long, cut off or never given, and a cancel.
# test: plain
xg_port_test(httptest src/system/test/httptest.c PORT src/system/http.c
    LIBS SDL3::SDL3 $<$<BOOL:${WIN32}>:winhttp> $<$<BOOL:${WIN32}>:ws2_32>)
