# Bokeh, water glints, metal sheen, leaf shadows (xg-rgcf.5.36), the light water throws (xg-rgcf.5.39),
# reflections (xg-rgcf.5.12), lamp halos/shadows (xg-rgcf.5.37, .38) and particles by place (xg-rgcf.5.35) at Off: the picture is, word for word,
# the one of the same shaders built without these effects' code (NO_BOKEH; NO_GLINTS, NO_SHEEN, NO_LEAVES,
# NO_REFLECTIONS, NO_WATER_LIGHT, NO_LAMPS and NO_PARTICLE_PLACE), on every
# pipeline that draws it. Those builds are this test's alone, in a folder of their own: the game's shaders are not
# touched. Needs a Vulkan device, as scenepairgputest, and the Enhanced engine's settings.
# test: plain
set(game_shaders "${XG_GPU_SHADER_OUT}")
set(XG_GPU_SHADER_OUT "${CMAKE_CURRENT_BINARY_DIR}/scene_effects_offtest_shaders")
set(XG_GPU_SHADER_INCS)
xg_gpu_shader(dof.comp dof_no_bokeh.comp -DNO_BOKEH)
xg_gpu_shader(dof.comp dof_composite_no_bokeh.comp -DNO_BOKEH -DDOF_COMPOSITE)
xg_gpu_shader(dof.comp dof_pair_no_bokeh.comp -DNO_BOKEH -DDOF_COMPOSITE -DPAIR_COMPOSITE)
xg_gpu_shader(light.comp light_before.comp -DNO_GLINTS -DNO_SHEEN -DNO_LEAVES -DNO_REFLECTIONS -DNO_WATER_LIGHT -DNO_LAMPS -DNO_PARTICLE_PLACE)
xg_gpu_shader(light.comp light_pair_before.comp -DNO_GLINTS -DNO_SHEEN -DNO_LEAVES -DNO_REFLECTIONS -DNO_WATER_LIGHT -DNO_LAMPS -DNO_PARTICLE_PLACE -DPAIR_COMPOSITE)
xg_port_test(scene_effects_offtest src/gpu/test/scene_effects_offtest.c src/gpu/test/testclock.c src/system/engine.c
    $<TARGET_OBJECTS:gpu_test_code> ${XG_GPU_SHADER_INCS}
    PORT src/system/settings.c src/system/speedup.c src/gte/precision.c src/system/cputime.c
    INCLUDES "${game_shaders}" "${XG_GPU_SHADER_OUT}" DEFINES XG_ENGINE_ENHANCED=1
    LIBS SDL3::SDL3 Vulkan::Headers m ${XG_GLSLANG_LIBS} ${XG_DAV1D_LIBS})
add_dependencies(scene_effects_offtest gpu_shaders)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(scene_effects_offtest PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()
