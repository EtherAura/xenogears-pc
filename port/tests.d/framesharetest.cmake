# The 4:3 frame behind a wide picture (vk.c HiTwin): random frames with every triangle made and drawn for both hi-res
# copies, and with the 4:3 one's taken from the wide one's and left out where nothing needs them, read back at any point
# as the same words. Needs a Vulkan device, as scenepairgputest; on all drivers but Intel's and NVIDIA's for Linux none is
# left out.
# test: plain
xg_port_test(framesharetest src/gpu/test/framesharetest.c src/gpu/test/testclock.c src/system/engine.c
    $<TARGET_OBJECTS:gpu_test_code>
    PORT src/system/settings.c src/system/speedup.c src/gte/precision.c src/system/cputime.c
    DEFINES XG_ENGINE_ENHANCED=1
    LIBS SDL3::SDL3 Vulkan::Headers m ${XG_GLSLANG_LIBS} ${XG_DAV1D_LIBS})
add_dependencies(framesharetest gpu_shaders)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(framesharetest PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()
