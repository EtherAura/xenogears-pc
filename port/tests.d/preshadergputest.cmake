# Per-element pre-shader pixelate, blur, PS1 RGB555 dither, 3D edge snap,
# 256-colour sprite palettes and .slangp stacking (xg-l9341).
# test: planned
# run: preshadergputest {scratch:pre}
# run: preshadergputest-restart {scratch:pre} restart
xg_port_test(preshadergputest src/gpu/test/preshadergputest.c src/gpu/test/testclock.c
    $<TARGET_OBJECTS:gpu_test_code>
    PORT src/system/settings.c src/system/engine.c src/system/speedup.c src/gte/precision.c src/system/cputime.c
    INCLUDES "${XG_GPU_SHADER_OUT}" DEFINES XG_ROOT="${XG_ROOT}"
    LIBS SDL3::SDL3 Vulkan::Headers m)
add_dependencies(preshadergputest gpu_shaders)
if(XG_GLSLANG_LIBS)
    target_compile_definitions(preshadergputest PRIVATE XG_HAVE_GLSLANG=1)
    target_link_libraries(preshadergputest PRIVATE ${XG_GLSLANG_LIBS})
endif()
if(XG_DAV1D_LIBS)
    target_compile_definitions(preshadergputest PRIVATE XG_HAVE_DAV1D=1)
    target_include_directories(preshadergputest PRIVATE "${XG_DAV1D_INCLUDE}")
    target_link_libraries(preshadergputest PRIVATE ${XG_DAV1D_LIBS})
endif()
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(preshadergputest PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()
