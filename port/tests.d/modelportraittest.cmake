# A fighter's small picture from its 3D model, on a made-up one; spoiled models read nothing outside the heap.
# test: plain
xg_gameplay_code(modelportrait_code "${CMAKE_CURRENT_SOURCE_DIR}/src/game/main/modelportrait.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/game/main/trig.c" "${CMAKE_CURRENT_SOURCE_DIR}/src/game/main/statetypes.c")
xg_port_test(modelportraittest src/game/main/test/modelportraittest.c
    $<$<NOT:$<BOOL:${WIN32}>>:$<TARGET_OBJECTS:modelportrait_code>>
    GC OPTIONS -fno-pie LINK_OPTIONS $<$<NOT:$<BOOL:${WIN32}>>:-no-pie> LIBS m)
