# The texture filter of a picture's 3D surfaces and sprites (gp0.c vramWrites): a grid of them has the same picture
# wherever in VRAM its texture and palette lie, beside the 4:3 frame and below it too, in a wide picture and in the 4:3
# one. Needs a Vulkan device, as framesharetest.
# test: plain
xg_port_test(widefiltertest src/gpu/test/widefiltertest.c src/gpu/test/testclock.c src/system/engine.c
    $<TARGET_OBJECTS:gpu_test_code>
    PORT src/system/settings.c src/system/speedup.c src/gte/precision.c src/system/cputime.c
    DEFINES XG_ENGINE_ENHANCED=1
    LIBS SDL3::SDL3 Vulkan::Headers m ${XG_GLSLANG_LIBS} ${XG_DAV1D_LIBS})
add_dependencies(widefiltertest gpu_shaders)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(widefiltertest PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()
