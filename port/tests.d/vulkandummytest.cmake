# A window under a video driver without Vulkan, SDL's dummy one (xg-qpeie): the renderer comes up headless instead of
# asking SDL which extensions the window's surface needs, which crashed. Needs a Vulkan device, as framesharetest.
# test: plain
xg_port_test(vulkandummytest src/gpu/test/vulkandummytest.c src/gpu/test/testclock.c
    $<TARGET_OBJECTS:gpu_test_code>
    PORT src/system/settings.c src/system/engine.c src/system/speedup.c src/gte/precision.c src/system/cputime.c
    LIBS SDL3::SDL3 Vulkan::Headers m ${XG_GLSLANG_LIBS} ${XG_DAV1D_LIBS})
add_dependencies(vulkandummytest gpu_shaders)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(vulkandummytest PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()
