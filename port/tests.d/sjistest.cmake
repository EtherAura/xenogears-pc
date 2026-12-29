# Check the fallback against Linux iconv and, when present, Japanese disc 1 (tools/port_tests.py).
# test: planned
xg_port_test(sjistest src/extras/test/sjistest.c src/extras/disc.c GC
    PORT src/cd/verify.c ${XG_DISC_PORT} LIBS SDL3::SDL3 m)
target_compile_options(sjistest PRIVATE $<$<BOOL:${WIN32}>:-fno-asynchronous-unwind-tables;-fno-unwind-tables>)
