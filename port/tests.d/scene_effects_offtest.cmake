# Bokeh, water glints and metal sheen at Off (xg-rgcf.5.45): the picture is, word for word, the one of the same shaders
# built without that effect's code (NO_BOKEH, NO_GLINTS, NO_SHEEN), on every pipeline that draws it. Those builds are
# this test's alone, in a folder of their own: the game's shaders are not touched. Needs a Vulkan device, as
# scenepairgputest, and the Enhanced engine's settings.
# test: plain
set(game_shaders "${XG_GPU_SHADER_OUT}")
set(XG_GPU_SHADER_OUT "${CMAKE_CURRENT_BINARY_DIR}/scene_effects_offtest_shaders")
set(XG_GPU_SHADER_INCS)
xg_gpu_shader(dof.comp dof_no_bokeh.comp -DNO_BOKEH)
xg_gpu_shader(dof.comp dof_composite_no_bokeh.comp -DNO_BOKEH -DDOF_COMPOSITE)
xg_gpu_shader(dof.comp dof_pair_no_bokeh.comp -DNO_BOKEH -DDOF_COMPOSITE -DPAIR_COMPOSITE)
xg_gpu_shader(light.comp light_no_glints.comp -DNO_GLINTS)
xg_gpu_shader(light.comp light_pair_no_glints.comp -DNO_GLINTS -DPAIR_COMPOSITE)
xg_gpu_shader(light.comp light_no_sheen.comp -DNO_SHEEN)
xg_gpu_shader(light.comp light_pair_no_sheen.comp -DNO_SHEEN -DPAIR_COMPOSITE)
xg_port_test(scene_effects_offtest src/gpu/test/scene_effects_offtest.c src/gpu/test/testclock.c src/system/engine.c
    $<TARGET_OBJECTS:gpu_test_code> ${XG_GPU_SHADER_INCS}
    PORT src/system/settings.c src/system/speedup.c src/gte/precision.c src/system/cputime.c
    INCLUDES "${game_shaders}" "${XG_GPU_SHADER_OUT}" DEFINES XG_ENGINE_ENHANCED=1
    LIBS SDL3::SDL3 Vulkan::Headers m ${XG_GLSLANG_LIBS} ${XG_DAV1D_LIBS})
add_dependencies(scene_effects_offtest gpu_shaders)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(scene_effects_offtest PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()
