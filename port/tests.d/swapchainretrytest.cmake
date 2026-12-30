# Fake window, host clock and Vulkan entry points. No video driver or GPU required.
# test: plain
xg_port_test(swapchainretrytest src/gpu/test/swapchainretrytest.c src/gpu/test/testclock.c
    $<TARGET_OBJECTS:gpu_test_code>
    PORT src/system/settings.c src/system/engine.c src/system/speedup.c src/gte/precision.c src/system/cputime.c
    LINK_OPTIONS -Wl,--wrap=SDL_GetTicksNS -Wl,--wrap=SDL_GetWindowSizeInPixels -Wl,--wrap=SDL_GetWindowFlags
                 -Wl,--wrap=recording
    LIBS SDL3::SDL3 Vulkan::Headers m ${XG_GLSLANG_LIBS} ${XG_DAV1D_LIBS})
add_dependencies(swapchainretrytest gpu_shaders)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(swapchainretrytest PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()
