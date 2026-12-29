# Lamp finder, shadows and ground pool (xg-rgcf.5.38): lamp with spill casts away from lamp,
# flat yellow bar is ignored, fire over sloping ground stands at its base and flickers only with
# Firelight flicker, sun shadow fades near a lamp while scenery shadow stays, pool lights dark
# ground and stays off on bright ground, walking between two lamps fades without jumping, and two
# runs produce identical words.
# test: plain
xg_port_test(scene_lamptest src/gpu/test/scene_lamptest.c src/gpu/test/testclock.c src/system/engine.c
    $<TARGET_OBJECTS:gpu_test_code>
    PORT src/system/settings.c src/system/speedup.c src/gte/precision.c src/system/cputime.c
    INCLUDES "${XG_GPU_SHADER_OUT}" DEFINES XG_ENGINE_ENHANCED=1
    LIBS SDL3::SDL3 Vulkan::Headers m ${XG_GLSLANG_LIBS} ${XG_DAV1D_LIBS})
add_dependencies(scene_lamptest gpu_shaders)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(scene_lamptest PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()
