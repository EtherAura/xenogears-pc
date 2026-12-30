# port/src/gpu: the Vulkan renderer (included by port/CMakeLists.txt).
#
# Only the Vulkan headers are linked: the loader comes from SDL at run time
# (SDL_Vulkan_GetVkGetInstanceProcAddr), the way SDL recommends, so nothing
# has to reach the executable's link line from the `platform` object library.
# The GLSL shaders in shaders/ are compiled with glslc into SPIR-V that the C
# includes as word arrays (build/.../gpu_shaders/<name>.spv.inc), each through
# its header (<name>.spv.h, tools/spv_header.py): the array xgSpv_<name>. An
# executable made of parts and an Android app hold them once (XG_SHARED_DATA,
# port/src/shared/spv_shared.c), on most systems packed (XG_PACK_SHADERS,
# tools/spv_pack.py) and unpacked at the start (spv_pack.c).
#
#   cmake --build build/pc/<you> --target gputest   # port/src/gpu/test: primitive tests
#
# Its tests are xg_port_test's (port/CMakeLists.txt): a test of a few of its
# files links them from port_test_code (PORT); the programs that run the whole
# layer link it from gpu_test_code (below), compiled once for all of them.

find_package(Vulkan REQUIRED COMPONENTS glslc)
target_link_libraries(platform PRIVATE Vulkan::Headers)

set(XG_GPU_DIR "${CMAKE_CURRENT_LIST_DIR}")
xg_port_test(interpolationtest src/gpu/test/interpolationtest.c PORT src/gpu/interpolation_core.c LIBS m)
# A painted view's scale (scene_cover.h, xg-2vsas): the painting's edges and a text box on wide screens. No device needed.
xg_port_test(scenecovertest src/gpu/test/scenecovertest.c LIBS m)
# What a painted view is told by (scene_span.h, xg-2vsas): only the polygons in the picture count. No device needed.
xg_port_test(scenespantest src/gpu/test/scenespantest.c LIBS m)
# TV colour's matrices (tvcolor.c, xg-bdf9): no device needed.
xg_port_test(tvcolortest src/gpu/test/tvcolortest.c PORT src/gpu/tvcolor.c LIBS m)
# The ordered passes' bounds, estimate, band planner and rectangle check (ordered.c, xg-trmx8): no device needed.
xg_port_test(orderedtest src/gpu/test/orderedtest.c PORT src/gpu/ordered.c LIBS m)
# The loader's driver filter (driverfilter.c, xg-auhu): its globs and which machines are worth one. No device needed.
xg_port_test(driverfiltertest src/gpu/test/driverfiltertest.c PORT src/gpu/driverfilter.c)
# The pipeline cache's file (pipelinecache.c, xg-rsej) on synthetic bytes: no device needed.
xg_port_test(pipelinecachetest src/gpu/test/pipelinecachetest.c PORT src/gpu/pipelinecache.c)
# The safe start's marker and record (safestart.c, xg-m4i71) on synthetic text: no device needed.
xg_port_test(safestarttest src/gpu/test/safestarttest.c PORT src/gpu/safestart.c)
# The driver's report of a lost device (devicefault.c, xg-08inj) on a faked driver: no device needed.
# (its file, compiled in port_test_code, takes the Vulkan headers as the renderer does)
target_link_libraries(port_test_code PRIVATE Vulkan::Headers)
xg_port_test(devicefaulttest src/gpu/test/devicefaulttest.c PORT src/gpu/devicefault.c LIBS Vulkan::Headers)
set(XG_GPU_SHADER_OUT "${CMAKE_CURRENT_BINARY_DIR}/gpu_shaders")
set(XG_GPU_SHADER_INCS)
# Pieces the shaders #include (filters.glsl): every shader is rebuilt when one changes.
file(GLOB XG_GPU_SHADER_HEADERS CONFIGURE_DEPENDS "${XG_GPU_DIR}/shaders/*.glsl")

# xg_gpu_shader(<source> <output name> [glslc options...])
function(xg_gpu_shader source name)
    if(ANDROID AND source STREQUAL "hires.frag")
        list(APPEND ARGN -DXG_ANDROID_HIRES)
    endif()
    set(out "${XG_GPU_SHADER_OUT}/${name}.spv.inc")
    string(REPLACE "." "_" ident "${name}")
    add_custom_command(
        OUTPUT "${out}" "${XG_GPU_SHADER_OUT}/${name}.spv.h"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${XG_GPU_SHADER_OUT}"
        COMMAND Vulkan::glslc --target-env=vulkan1.3 -O -mfmt=c ${ARGN} -o "${out}" "${XG_GPU_DIR}/shaders/${source}"
        COMMAND Python3::Interpreter "${XG_ROOT}/tools/spv_header.py" "${out}" ${ident} "${XG_GPU_SHADER_OUT}/${name}.spv.h"
        DEPENDS "${XG_GPU_DIR}/shaders/${source}" ${XG_GPU_SHADER_HEADERS} "${XG_ROOT}/tools/spv_header.py"
        ${XG_LOCAL_STEP}
        COMMENT "glslc ${name}"
        VERBATIM
    )
    set(_incs ${XG_GPU_SHADER_INCS} "${out}" "${XG_GPU_SHADER_OUT}/${name}.spv.h")
    set(_names ${XG_GPU_SHADER_NAMES} ${name})
    # Every optimised hires.frag variant also has a _pre counterpart built with
    # -DXG_PRE_LOOK so base pipelines use the release shader unchanged while all
    # pre-shader look options are off. Skip the four unoptimised fallback variants (*_o0.frag).
    if(source STREQUAL "hires.frag" AND NOT name MATCHES "_o0\\.frag$")
        string(REGEX REPLACE "\\.frag$" "_pre.frag" pre_name "${name}")
        set(pre_out "${XG_GPU_SHADER_OUT}/${pre_name}.spv.inc")
        string(REPLACE "." "_" pre_ident "${pre_name}")
        add_custom_command(
            OUTPUT "${pre_out}" "${XG_GPU_SHADER_OUT}/${pre_name}.spv.h"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${XG_GPU_SHADER_OUT}"
            COMMAND Vulkan::glslc --target-env=vulkan1.3 -O -mfmt=c ${ARGN} -DXG_PRE_LOOK -o "${pre_out}" "${XG_GPU_DIR}/shaders/${source}"
            COMMAND Python3::Interpreter "${XG_ROOT}/tools/spv_header.py" "${pre_out}" ${pre_ident} "${XG_GPU_SHADER_OUT}/${pre_name}.spv.h"
            DEPENDS "${XG_GPU_DIR}/shaders/${source}" ${XG_GPU_SHADER_HEADERS} "${XG_ROOT}/tools/spv_header.py"
            ${XG_LOCAL_STEP}
            COMMENT "glslc ${pre_name}"
            VERBATIM
        )
        list(APPEND _incs "${pre_out}" "${XG_GPU_SHADER_OUT}/${pre_name}.spv.h")
        list(APPEND _names ${pre_name})
    endif()
    set(XG_GPU_SHADER_INCS ${_incs} PARENT_SCOPE)
    set(XG_GPU_SHADER_NAMES ${_names} PARENT_SCOPE)
endfunction()

xg_gpu_shader(draw.vert draw.vert)
xg_gpu_shader(draw.frag draw.frag)
xg_gpu_shader(draw.frag draw_interlock.frag -DINTERLOCK)
xg_gpu_shader(draw.vert draw_wide.vert -DWIDE)
xg_gpu_shader(draw.frag draw_wide.frag -DWIDE)
xg_gpu_shader(draw.frag draw_wide_interlock.frag -DINTERLOCK -DWIDE)
xg_gpu_shader(present.vert present.vert)
xg_gpu_shader(present.frag present.frag)
xg_gpu_shader(present.frag present_o0.frag -O0)
xg_gpu_shader(present.frag present_picture.frag -DPICTURE_PREPASS)
xg_gpu_shader(present.frag present_nearest.frag -DNEAREST_LOOKUP)
xg_gpu_shader(rotate.frag rotate.frag)
# The hi-res copy (hires.c): its draws into the copy of VRAM and of the wide
# target, and its transfers.
xg_gpu_shader(hires.vert hires.vert)
xg_gpu_shader(hires.vert hires_wide.vert -DWIDE)
xg_gpu_shader(hires.vert hires_coarse.vert -DCOARSE)
xg_gpu_shader(hires.vert hires_wide_coarse.vert -DWIDE -DCOARSE)
xg_gpu_shader(hires.frag hires.frag)
xg_gpu_shader(hires.frag hires_interlock.frag -DINTERLOCK)
xg_gpu_shader(hires.frag hires_wide.frag -DWIDE)
xg_gpu_shader(hires.frag hires_wide_interlock.frag -DINTERLOCK -DWIDE)
# upscale_large=half: large 3D batches at N/2, each fragment a 2x2 block (hires.c, vk.c drawHiBatch).
xg_gpu_shader(hires.frag hires_coarse.frag -DCOARSE)
xg_gpu_shader(hires.frag hires_coarse_interlock.frag -DINTERLOCK -DCOARSE)
xg_gpu_shader(hires.frag hires_wide_coarse.frag -DWIDE -DCOARSE)
xg_gpu_shader(hires.frag hires_wide_coarse_interlock.frag -DINTERLOCK -DWIDE -DCOARSE)
# The four plain ones again without spirv-opt (-O0 after the rule's -O): a driver that refuses the optimised
# one (the Galaxy S20's Adreno 650, its 2021 compiler: 'PSEUDOIMUL32 must not be seen here', xg-10frl) is given
# these instead (vk.c createHiPipelines). The same source, the same pictures.
xg_gpu_shader(hires.frag hires_o0.frag -O0)
xg_gpu_shader(hires.frag hires_wide_o0.frag -DWIDE -O0)
xg_gpu_shader(hires.frag hires_coarse_o0.frag -DCOARSE -O0)
xg_gpu_shader(hires.frag hires_wide_coarse_o0.frag -DWIDE -DCOARSE -O0)
# The scene's depth image and the depth of field (scene.c): the same draws
# with DEPTH also write each replaced pixel's view depth; light.comp lights
# the scene by it and dof.comp blurs by it.
xg_gpu_shader(hires.vert hires_depth.vert -DDEPTH)
xg_gpu_shader(hires.vert hires_wide_depth.vert -DWIDE -DDEPTH)
xg_gpu_shader(hires.vert hires_coarse_depth.vert -DCOARSE -DDEPTH)
xg_gpu_shader(hires.vert hires_wide_coarse_depth.vert -DWIDE -DCOARSE -DDEPTH)
xg_gpu_shader(hires.frag hires_depth.frag -DDEPTH)
xg_gpu_shader(hires.frag hires_depth_interlock.frag -DINTERLOCK -DDEPTH)
xg_gpu_shader(hires.frag hires_wide_depth.frag -DWIDE -DDEPTH)
xg_gpu_shader(hires.frag hires_wide_depth_interlock.frag -DINTERLOCK -DWIDE -DDEPTH)
xg_gpu_shader(hires.frag hires_shared_interlock.frag -DINTERLOCK -DFUSED)
xg_gpu_shader(hires.frag hires_shared_depth_interlock.frag -DINTERLOCK -DFUSED -DDEPTH)
xg_gpu_shader(hires.frag hires_shared_msaa.frag -DINTERLOCK -DFUSED -DMSAA)
xg_gpu_shader(hires.frag hires_shared_depth_msaa.frag -DINTERLOCK -DFUSED -DMSAA -DDEPTH)
xg_gpu_shader(hires.frag hires_coarse_depth.frag -DCOARSE -DDEPTH)
xg_gpu_shader(hires.frag hires_coarse_depth_interlock.frag -DINTERLOCK -DCOARSE -DDEPTH)
xg_gpu_shader(hires.frag hires_wide_coarse_depth.frag -DWIDE -DCOARSE -DDEPTH)
xg_gpu_shader(hires.frag hires_wide_coarse_depth_interlock.frag -DINTERLOCK -DWIDE -DCOARSE -DDEPTH)
xg_gpu_shader(hires.frag hires_msaa.frag -DINTERLOCK -DMSAA)
xg_gpu_shader(hires.frag hires_wide_msaa.frag -DINTERLOCK -DMSAA -DWIDE)
xg_gpu_shader(hires.frag hires_coarse_msaa.frag -DINTERLOCK -DMSAA -DCOARSE)
xg_gpu_shader(hires.frag hires_wide_coarse_msaa.frag -DINTERLOCK -DMSAA -DWIDE -DCOARSE)
xg_gpu_shader(hires.frag hires_depth_msaa.frag -DINTERLOCK -DMSAA -DDEPTH)
xg_gpu_shader(hires.frag hires_wide_depth_msaa.frag -DINTERLOCK -DMSAA -DWIDE -DDEPTH)
xg_gpu_shader(hires.frag hires_coarse_depth_msaa.frag -DINTERLOCK -DMSAA -DCOARSE -DDEPTH)
xg_gpu_shader(hires.frag hires_wide_coarse_depth_msaa.frag -DINTERLOCK -DMSAA -DWIDE -DCOARSE -DDEPTH)
xg_gpu_shader(dof.comp dof.comp)
xg_gpu_shader(dof.comp dof_composite.comp -DDOF_COMPOSITE)
xg_gpu_shader(dof.comp dof_pair.comp -DDOF_COMPOSITE -DPAIR_COMPOSITE)
# A painted view's scale at its scene's end, for the hi-res copies and the 1x wide target.
xg_gpu_shader(scene_cover.comp scene_cover.comp)
xg_gpu_shader(scene_cover.comp scene_cover_native.comp -DNATIVE)
# Some phone drivers refuse every pass of a lighting module that grows too large
# (spirvcompattest holds them to a size): the composite, the fog and particle passes
# with particles by place, and the paired composite with two copies of the lighting
# math are modules of their own. The paired draw keeps both ways of drawing the
# particles in light_pair.comp. light_one_view.comp is that composite for a
# single view (vk_scene.c, sceneCompileLightB).
xg_gpu_shader(light.comp light.comp -DNO_PARTICLE_PLACE -DNO_COMPOSITE)
xg_gpu_shader(light.comp light_composite.comp -DCOMPOSITE_PASS)
xg_gpu_shader(light.comp light_places.comp -DPLACE_PASSES)
xg_gpu_shader(light.comp light_pair.comp -DPAIR_COMPOSITE -DPAIR_ONCE)
xg_gpu_shader(light.comp light_pair_twice.comp -DPAIR_COMPOSITE -DPAIR_TWICE)
xg_gpu_shader(light.comp light_one_view.comp -DPAIR_COMPOSITE -DPAIR_ONCE -DONE_VIEW)
xg_gpu_shader(light.comp light_lamps.comp -DLAMP_PASSES)
xg_gpu_shader(hires_util.frag hires_util.frag)
xg_gpu_shader(pack_mip.comp pack_mip.comp)
xg_gpu_shader(capture.frag capture.frag)
xg_gpu_shader(draw.frag draw_ordered.frag -DORDERED_LIST)
xg_gpu_shader(draw.frag draw_wide_ordered.frag -DORDERED_LIST -DWIDE)
xg_gpu_shader(hires.frag hires_ordered.frag -DORDERED_LIST)
xg_gpu_shader(hires.frag hires_wide_ordered.frag -DORDERED_LIST -DWIDE)
xg_gpu_shader(hires.frag hires_coarse_ordered.frag -DORDERED_LIST -DCOARSE)
xg_gpu_shader(hires.frag hires_wide_coarse_ordered.frag -DORDERED_LIST -DWIDE -DCOARSE)
xg_gpu_shader(hires.vert hires_coarse_ordered.vert -DORDERED_LIST -DCOARSE)
xg_gpu_shader(hires.vert hires_wide_coarse_ordered.vert -DORDERED_LIST -DWIDE -DCOARSE)
xg_gpu_shader(ordered.comp ordered.comp)
# A registered scene's batches in GPU ordering mode: the lists carry each
# operation's depth and the resolve stores the last writer's (xg-rgcf.5.3).
xg_gpu_shader(hires.frag hires_ordered_depth.frag -DORDERED_LIST -DDEPTH)
xg_gpu_shader(hires.frag hires_wide_ordered_depth.frag -DORDERED_LIST -DWIDE -DDEPTH)
xg_gpu_shader(hires.vert hires_ordered_depth.vert -DORDERED_LIST -DDEPTH)
xg_gpu_shader(hires.vert hires_wide_ordered_depth.vert -DORDERED_LIST -DWIDE -DDEPTH)
xg_gpu_shader(hires.frag hires_coarse_ordered_depth.frag -DORDERED_LIST -DCOARSE -DDEPTH)
xg_gpu_shader(hires.frag hires_wide_coarse_ordered_depth.frag -DORDERED_LIST -DWIDE -DCOARSE -DDEPTH)
xg_gpu_shader(hires.vert hires_coarse_ordered_depth.vert -DORDERED_LIST -DCOARSE -DDEPTH)
xg_gpu_shader(hires.vert hires_wide_coarse_ordered_depth.vert -DORDERED_LIST -DWIDE -DCOARSE -DDEPTH)
xg_gpu_shader(ordered.comp ordered_depth.comp -DDEPTH)
xg_gpu_shader(hires.frag hires_ordered_msaa.frag -DORDERED_LIST -DORDERED_MSAA)
xg_gpu_shader(hires.frag hires_wide_ordered_msaa.frag -DORDERED_LIST -DORDERED_MSAA -DWIDE)
xg_gpu_shader(hires.frag hires_coarse_ordered_msaa.frag -DORDERED_LIST -DORDERED_MSAA -DCOARSE)
xg_gpu_shader(hires.frag hires_wide_coarse_ordered_msaa.frag -DORDERED_LIST -DORDERED_MSAA -DWIDE -DCOARSE)
xg_gpu_shader(hires.frag hires_ordered_depth_msaa.frag -DORDERED_LIST -DORDERED_MSAA -DDEPTH)
xg_gpu_shader(hires.frag hires_wide_ordered_depth_msaa.frag -DORDERED_LIST -DORDERED_MSAA -DWIDE -DDEPTH)
xg_gpu_shader(hires.frag hires_coarse_ordered_depth_msaa.frag -DORDERED_LIST -DORDERED_MSAA -DCOARSE -DDEPTH)
xg_gpu_shader(hires.frag hires_wide_coarse_ordered_depth_msaa.frag -DORDERED_LIST -DORDERED_MSAA -DWIDE -DCOARSE -DDEPTH)
xg_gpu_shader(ordered.comp ordered_msaa.comp -DORDERED_MSAA)
xg_gpu_shader(ordered.comp ordered_depth_msaa.comp -DORDERED_MSAA -DDEPTH)
# The lists' direct passes (vk.c hiDirectRun): opaque faces, fills and seam strips through a scratch
# colour attachment, in the device's own primitive order, and the copy back.
xg_gpu_shader(hires.frag hires_direct.frag -DDIRECT)
xg_gpu_shader(hires.frag hires_wide_direct.frag -DDIRECT -DWIDE)
xg_gpu_shader(direct.comp direct.comp)
xg_gpu_shader(draw.frag draw_direct.frag -DDIRECT)
xg_gpu_shader(draw.frag draw_wide_direct.frag -DDIRECT -DWIDE)
xg_gpu_shader(direct.comp direct_native.comp -DNATIVE)
# ... and a registered scene's, whose faces also give it their depth.
xg_gpu_shader(hires.frag hires_direct_depth.frag -DDIRECT -DDEPTH)
xg_gpu_shader(hires.frag hires_wide_direct_depth.frag -DDIRECT -DWIDE -DDEPTH)
xg_gpu_shader(direct.comp direct_depth.comp -DDEPTH)
xg_gpu_shader(hires.frag hires_direct_coarse.frag -DDIRECT -DCOARSE)
xg_gpu_shader(hires.frag hires_wide_direct_coarse.frag -DDIRECT -DCOARSE -DWIDE)
xg_gpu_shader(hires.frag hires_direct_coarse_depth.frag -DDIRECT -DCOARSE -DDEPTH)
xg_gpu_shader(hires.frag hires_wide_direct_coarse_depth.frag -DDIRECT -DCOARSE -DWIDE -DDEPTH)
xg_gpu_shader(direct.comp direct_coarse.comp -DCOARSE)
xg_gpu_shader(direct.comp direct_coarse_depth.comp -DCOARSE -DDEPTH)
# ... and the scene's edges smoothed in them instead of multisampled (vk.c gvkSceneEdges): the faces'
# builds say how near each fragment is to its triangle's edge, the copy back mixes it with its neighbour.
xg_gpu_shader(hires.vert hires_smooth.vert -DSMOOTH)
xg_gpu_shader(hires.vert hires_wide_smooth.vert -DSMOOTH -DWIDE)
xg_gpu_shader(hires.vert hires_depth_smooth.vert -DSMOOTH -DDEPTH)
xg_gpu_shader(hires.vert hires_wide_depth_smooth.vert -DSMOOTH -DWIDE -DDEPTH)
xg_gpu_shader(hires.frag hires_direct_smooth.frag -DDIRECT -DSMOOTH)
xg_gpu_shader(hires.frag hires_wide_direct_smooth.frag -DDIRECT -DSMOOTH -DWIDE)
xg_gpu_shader(hires.frag hires_direct_depth_smooth.frag -DDIRECT -DSMOOTH -DDEPTH)
xg_gpu_shader(hires.frag hires_wide_direct_depth_smooth.frag -DDIRECT -DSMOOTH -DWIDE -DDEPTH)
xg_gpu_shader(direct.comp direct_smooth.comp -DSMOOTH)
xg_gpu_shader(direct.comp direct_depth_smooth.comp -DSMOOTH -DDEPTH)
# VK_EXT_shader_tile_image (tile-based GPUs): the target as the pass's colour attachment: VRAM
# (vk.c drawTile), the wide target and the hi-res copies (vk.c tileHiPass, tileWidePass).
xg_gpu_shader(draw.frag draw_tile.frag -DTILE_IMAGE)
xg_gpu_shader(draw.frag draw_wide_tile.frag -DTILE_IMAGE -DWIDE)
xg_gpu_shader(hires.frag hires_tile.frag -DTILE_IMAGE)
xg_gpu_shader(hires.frag hires_wide_tile.frag -DTILE_IMAGE -DWIDE)
# ... and a registered scene's, with its depth plane as a second attachment (vk.c tileHiDepthPass).
xg_gpu_shader(hires.frag hires_tile_depth.frag -DTILE_IMAGE -DDEPTH)
xg_gpu_shader(hires.frag hires_wide_tile_depth.frag -DTILE_IMAGE -DWIDE -DDEPTH)
# VK_EXT_rasterization_order_attachment_access (tile-based GPUs without
# shader_tile_image, e.g. Adreno 840): rasterization-ordered subpassLoad.
xg_gpu_shader(draw.frag draw_roaa.frag -DTILE_IMAGE -DTILE_ROAA)
xg_gpu_shader(draw.frag draw_wide_roaa.frag -DTILE_IMAGE -DTILE_ROAA -DWIDE)
xg_gpu_shader(hires.frag hires_roaa.frag -DTILE_IMAGE -DTILE_ROAA)
xg_gpu_shader(hires.frag hires_wide_roaa.frag -DTILE_IMAGE -DTILE_ROAA -DWIDE)
xg_gpu_shader(hires.frag hires_roaa_depth.frag -DTILE_IMAGE -DTILE_ROAA -DDEPTH)
xg_gpu_shader(hires.frag hires_wide_roaa_depth.frag -DTILE_IMAGE -DTILE_ROAA -DWIDE -DDEPTH)
xg_gpu_shader(draw.vert draw_ordered.vert -DORDERED_LIST)
xg_gpu_shader(draw.vert draw_wide_ordered.vert -DORDERED_LIST -DWIDE)
xg_gpu_shader(hires.vert hires_ordered.vert -DORDERED_LIST)
xg_gpu_shader(hires.vert hires_wide_ordered.vert -DORDERED_LIST -DWIDE)

add_custom_target(gpu_shaders DEPENDS ${XG_GPU_SHADER_INCS})
add_dependencies(platform gpu_shaders)
target_include_directories(platform PRIVATE "${XG_GPU_SHADER_OUT}")
# Every shader's header (the tests that go through all of them).
set(xg_spv_all "/* Every shader's header (port/src/gpu/gpu.cmake; generated). */\n")
foreach(name IN LISTS XG_GPU_SHADER_NAMES)
    string(APPEND xg_spv_all "#include \"${name}.spv.h\"\n")
endforeach()
file(GENERATE OUTPUT "${XG_GPU_SHADER_OUT}/xg_spv_all.h" CONTENT "${xg_spv_all}")
# ... and their names as one list, XG_SPV_LIST(X): X(identifier, "file name") for each (the tests, and the pack below).
set(xg_spv_list "/* Every shader by name (port/src/gpu/gpu.cmake; generated). */\n#define XG_SPV_LIST(X)")
foreach(name IN LISTS XG_GPU_SHADER_NAMES)
    string(REPLACE "." "_" ident "${name}")
    string(APPEND xg_spv_list " \\\n    X(${ident}, \"${name}\")")
endforeach()
file(GENERATE OUTPUT "${XG_GPU_SHADER_OUT}/xg_spv_list.h" CONTENT "${xg_spv_list}\n")
# The shaders as a program keeps them that keeps them once (XG_SHARED_DATA, port/CMakeLists.txt): their words as one
# struct, which its code names, and what it carries, those words packed (XG_PACK_SHADERS, tools/spv_pack.py) or as
# they are, the struct's initialiser (xg_spv_plain.inc).
set(xg_spv_plain "/* Every shader's words, in XgSpvWords' order (port/src/gpu/gpu.cmake; generated). */\n")
foreach(name IN LISTS XG_GPU_SHADER_NAMES)
    string(APPEND xg_spv_plain "#include \"${name}.spv.inc\"\n,\n")
endforeach()
file(GENERATE OUTPUT "${XG_GPU_SHADER_OUT}/xg_spv_plain.inc" CONTENT "${xg_spv_plain}")
set(XG_GPU_SHADER_WORDS "${XG_GPU_SHADER_OUT}/xg_spv_words.h")
set(XG_GPU_SHADER_PACK "${XG_GPU_SHADER_OUT}/xg_spv_pack.inc")
add_custom_command(
    OUTPUT "${XG_GPU_SHADER_WORDS}"
    COMMAND Python3::Interpreter "${XG_ROOT}/tools/spv_pack.py" words "${XG_GPU_SHADER_OUT}/xg_spv_list.h" "${XG_GPU_SHADER_WORDS}"
    DEPENDS "${XG_GPU_SHADER_OUT}/xg_spv_list.h" ${XG_GPU_SHADER_INCS} "${XG_ROOT}/tools/spv_pack.py"
    ${XG_LOCAL_STEP}
    COMMENT "Declaring the shaders (tools/spv_pack.py)"
    VERBATIM
)
add_custom_command(
    OUTPUT "${XG_GPU_SHADER_PACK}"
    COMMAND Python3::Interpreter "${XG_ROOT}/tools/spv_pack.py" pack "${XG_GPU_SHADER_OUT}/xg_spv_list.h" "${XG_GPU_SHADER_PACK}"
    DEPENDS "${XG_GPU_SHADER_OUT}/xg_spv_list.h" ${XG_GPU_SHADER_INCS} "${XG_ROOT}/tools/spv_pack.py"
    ${XG_LOCAL_STEP}
    COMMENT "Packing the shaders (tools/spv_pack.py)"
    VERBATIM
)
add_custom_target(gpu_shader_words DEPENDS "${XG_GPU_SHADER_WORDS}")
add_custom_target(gpu_shader_pack DEPENDS "${XG_GPU_SHADER_PACK}")
add_dependencies(gpu_shader_words gpu_shaders)
add_dependencies(gpu_shader_pack gpu_shaders)

# The wrapper header can stay identical when shader words change. Depend
# on both outputs, even when a compiler cache rewrites the include paths.
set_property(SOURCE src/gpu/vk.c src/gpu/vk_present.c src/gpu/vk_scene.c src/gpu/test/spirvcompattest.c
    APPEND PROPERTY OBJECT_DEPENDS ${XG_GPU_SHADER_INCS})

# Every shader said in SPIR-V 1.3 for a Vulkan 1.1 or 1.2 device (spirv_compat.c, xg-mrj.3.5), and checked by
# spirv-val for Vulkan 1.1 where spirv-val is installed. No device needed.
xg_port_test(spirvcompattest src/gpu/test/spirvcompattest.c PORT src/gpu/spirv_compat.c
    INCLUDES "${XG_GPU_SHADER_OUT}")
add_dependencies(spirvcompattest gpu_shaders)
# The shader presets' SPIR-V reader (spirv.c) on modules the test builds: a block's members, size and member limit,
# samplers, names, and the modules it refuses.
xg_port_test(spirvreflecttest src/gpu/test/spirvreflecttest.c PORT src/gpu/spirv.c)

xg_port_test(texturecachetest src/gpu/test/texturecachetest.c PORT src/gpu/texture.c src/gpu/vram.c)
xg_port_test(provenancetest src/gpu/test/provenancetest.c PORT src/gpu/texture.c src/gpu/vram.c)

# The JPEG decoder (jpeg.c: the shader presets' JPEG pictures) on known pictures and damaged data.
xg_port_test(jpegtest src/gpu/test/jpegtest.c PORT src/gpu/jpeg.c DEFINES XG_ROOT="${XG_ROOT}" LIBS m)
# The WebM reader (webm.c: a pack's movie videos) on files the test writes: its index, reads, refusals; files cut short.
xg_port_test(webmtest src/gpu/test/webmtest.c PORT src/gpu/webm.c LIBS SDL3::SDL3)
# The shader presets' reader (slangp.c) on files the test writes: parameters, #reference, refusals, line numbers.
# And on the recommended looks' files (tools/shader_presets.py), which it finds from XG_ROOT.
xg_port_test(slangptest src/gpu/test/slangptest.c PORT src/gpu/slangp.c DEFINES XG_ROOT="${XG_ROOT}" LIBS SDL3::SDL3)
# The movie pack's readers (moviepack.c) without a GPU or a video: how far ahead they read, the pictures held, by size.
xg_port_test(moviepackreadertest src/gpu/test/moviepackreadertest.c PORT src/gpu/moviepack.c src/gpu/pngfast.c
    src/system/settings.c LIBS SDL3::SDL3)
# AV1 movie videos (av1video.c): each frame's picture and what it costs the decoder; without dav1d, the refusal alone.
xg_port_test(av1videotest src/gpu/test/av1videotest.c PORT src/gpu/webm.c DEFINES XG_ROOT="${XG_ROOT}" LIBS SDL3::SDL3 m)
if(XG_DAV1D_LIBS)
    target_compile_definitions(av1videotest PRIVATE XG_HAVE_DAV1D=1)
    target_include_directories(av1videotest PRIVATE "${XG_DAV1D_INCLUDE}")
    target_link_libraries(av1videotest PRIVATE ${XG_DAV1D_LIBS})
endif()

# The texture packs without a GPU: texture.c and vram.c with the pack layer and the settings.
set(XG_GPU_PACK_TEST_PORT src/gpu/texture.c src/gpu/vram.c src/gpu/texture_pack.c src/gpu/texture_beetle.c
    src/gpu/texture_beetle_find.c src/gpu/texture_dump.c src/gpu/pngfast.c src/system/settings.c src/system/engine.c
    src/system/cputime.c)
xg_port_test(texturepacktest src/gpu/test/texturepacktest.c PORT ${XG_GPU_PACK_TEST_PORT} LIBS SDL3::SDL3)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_compile_definitions(texturepacktest PRIVATE XG_TEST_PACK_DIR)
    target_link_options(texturepacktest PRIVATE -Wl,--wrap=enginePackDir)
endif()
xg_port_test(portraitpacktest src/gpu/test/portraitpacktest.c PORT ${XG_GPU_PACK_TEST_PORT} src/gpu/portrait_pack.c
    LIBS SDL3::SDL3)
# Beetle PSX HW packs without a GPU: upload names, ownership, palettes, the folder's rules,
# samples (one image, composites), precedence against the texture pack, the A/B.
xg_port_test(beetlepacktest src/gpu/test/beetlepacktest.c PORT ${XG_GPU_PACK_TEST_PORT} LIBS SDL3::SDL3)
# Cel HUD libraries without a GPU: sprites.txt parsing, budget, outcome counts.
xg_port_test(celpacktest src/gpu/test/celpacktest.c PORT ${XG_GPU_PACK_TEST_PORT} src/gpu/texture_cel.c
    LIBS SDL3::SDL3)
xg_port_test(glyphtest src/gpu/test/glyphtest.c PORT ${XG_GPU_PACK_TEST_PORT} src/gpu/texture_glyph.c
    LIBS SDL3::SDL3)

# Packets are read and written through the game's punned views (P_TAG, OTag,
# GP0 words), as the game code itself is compiled: no strict aliasing.
file(GLOB XG_GPU_SOURCES CONFIGURE_DEPENDS "${XG_GPU_DIR}/*.c")
set_source_files_properties(${XG_GPU_SOURCES} PROPERTIES COMPILE_OPTIONS -fno-strict-aliasing)

# The whole GPU layer for the test programs that run it, compiled once for all of them as xg_port_test compiles
# (port/src, the game's headers, PLATFORM_PC, VERSION_<XG_VERSION>, no strict aliasing, each function in its
# own section for the programs that link with GC, and on MinGW no unwind tables, whose records keep what GC
# would drop), with the shaders and the optional glslang and dav1d as in the game.
add_library(gpu_test_code OBJECT EXCLUDE_FROM_ALL ${XG_GPU_SOURCES})
add_dependencies(gpu_test_code gpu_shaders)
target_include_directories(gpu_test_code PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src" "${XG_GAME_ROOT}/include"
    "${XG_GPU_SHADER_OUT}")
target_compile_definitions(gpu_test_code PRIVATE PLATFORM_PC VERSION_${XG_VERSION})
target_compile_options(gpu_test_code PRIVATE -fno-strict-aliasing ${XG_WIN32_LAYOUT_OPTIONS}
    -ffunction-sections -fdata-sections $<$<BOOL:${MINGW}>:-fno-asynchronous-unwind-tables;-fno-unwind-tables>)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(gpu_test_code PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()
target_link_libraries(gpu_test_code PRIVATE SDL3::SDL3 Vulkan::Headers)
if(XG_GLSLANG_LIBS)
    target_compile_definitions(gpu_test_code PRIVATE XG_HAVE_GLSLANG=1)
    target_link_libraries(gpu_test_code PRIVATE ${XG_GLSLANG_LIBS})
endif()
if(XG_DAV1D_LIBS)
    target_compile_definitions(gpu_test_code PRIVATE XG_HAVE_DAV1D=1)
    target_include_directories(gpu_test_code PRIVATE "${XG_DAV1D_INCLUDE}")
endif()

# Test programs (not part of `all`): the GPU layer with a minimal clock.
#   gputest      primitives with known results (test/gputest.c)
#   renderbench  offscreen wall and GPU timings with generated textures (test/renderbench.c)
#   scenepairgputest  paired and independent scene draws, dust, blur, particles, pass statistics and a
#                painted view's scale
#   gpucase      a GP0 operation list (the black-box measurements' workloads)
#   gpureplay    a LIBGPU call trace recorded in PCSX-Redux, compared with its VRAM
#   presenttest  every display mode at several window sizes through the
#                present pass (test/presenttest.c)
#   slangtest    shader presets on the present pass (test/slangtest.c)
#   moviepacktest  a pack's movie pictures on the present pass (test/moviepacktest.c)
#   presentfiltertest  the present pass's filters on pictures of known shape
#                (test/presentfiltertest.c)
#   driverfiltergputest  only the chosen device's driver stays loaded where another GPU's would
#                (test/driverfiltergputest.c)
#   pipelinecachegputest  the pipelines' cache on a device: its file written, taken again,
#                and refused when it is not whole or not the device's
#                (test/pipelinecachegputest.c)
foreach(tool renderbench celgputest orderedgputest scenepairgputest driverfiltergputest pipelinecachegputest cpueffecttest highrefreshtest interpolationgputest gputest gpucase gpureplay presenttest presentfiltertest verticaltest distortiontest transitiontest geometrytest texturetest texturefiltertest textureedgetest texturepackgputest portraitgputest glyphgputest promptgputest slangtest moviepacktest autoresolutiontest)
    if(NOT XG_GPU_SOURCES OR NOT EXISTS "${XG_GPU_DIR}/test/${tool}.c")
        continue()
    endif()
    # present.c keeps its display options in settings.ini (port/src/system/settings.c).
    set(clock "${XG_GPU_DIR}/test/testclock.c")
    set(test_engine src/system/engine.c)
    if(tool STREQUAL "highrefreshtest")
        set(clock "${XG_GPU_DIR}/../system/hw.c"
            "${XG_GPU_DIR}/../spu/core.c" "${XG_GPU_DIR}/../spu/binaural.c" "${XG_GPU_DIR}/../spu/voice.c"
            "${XG_GPU_DIR}/../spu/reverb.c" "${XG_GPU_DIR}/../spu/tables.c"
            "${XG_GPU_DIR}/../spu/cdin.c")
    elseif(tool STREQUAL "scenepairgputest")
        # The shared test engine turns off lighting and depth of field.
        # Compile the Enhanced engine for the scene preparation checks.
        set(test_engine)
    endif()
    xg_port_test(${tool} "${XG_GPU_DIR}/test/${tool}.c" ${clock} $<TARGET_OBJECTS:gpu_test_code>
        PORT src/system/settings.c ${test_engine} src/system/speedup.c src/gte/precision.c src/system/cputime.c
        INCLUDES "${XG_GPU_SHADER_OUT}" DEFINES XG_ROOT="${XG_ROOT}" LIBS SDL3::SDL3 Vulkan::Headers m)
    add_dependencies(${tool} gpu_shaders)
    if(XG_GLSLANG_LIBS)
        # shader presets (shaderchain.c) with the compiler, as in the game
        target_compile_definitions(${tool} PRIVATE XG_HAVE_GLSLANG=1)
        target_link_libraries(${tool} PRIVATE ${XG_GLSLANG_LIBS})
    endif()
    if(XG_DAV1D_LIBS)
        # AV1 movie videos (av1video.c) with the decoder, as in the game
        target_compile_definitions(${tool} PRIVATE XG_HAVE_DAV1D=1)
        target_include_directories(${tool} PRIVATE "${XG_DAV1D_INCLUDE}")
        target_link_libraries(${tool} PRIVATE ${XG_DAV1D_LIBS})
    endif()
    if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${tool} PRIVATE -Wall -Wextra -Wno-unused-parameter)
    endif()
endforeach()
target_sources(scenepairgputest PRIVATE src/system/engine.c)
target_compile_definitions(scenepairgputest PRIVATE XG_ENGINE_ENHANCED=1)
target_compile_options(highrefreshtest PRIVATE -ffunction-sections -fdata-sections)
target_link_options(highrefreshtest PRIVATE -Wl,--gc-sections)
if(MINGW)
    target_compile_options(highrefreshtest PRIVATE -fno-asynchronous-unwind-tables -fno-unwind-tables)
endif()
target_sources(distortiontest PRIVATE "${XG_ROOT}/src/field/f_800A47D4.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/game/field/wide_distort.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/game/main/retailheap.c")

# Compile the actual transition bodies without the unrelated movie/loader
# functions in the same overlay translation unit (COFF keeps their refptrs).
set(XG_TRANSITION_FIXTURE "${CMAKE_CURRENT_BINARY_DIR}/fixtures/transition_fixture.c")
add_custom_command(OUTPUT "${XG_TRANSITION_FIXTURE}"
    COMMAND Python3::Interpreter "${XG_ROOT}/tools/transition_fixture.py"
            "${XG_ROOT}/src/field/f_800A55B8.c" "${XG_TRANSITION_FIXTURE}"
    DEPENDS "${XG_ROOT}/tools/transition_fixture.py" "${XG_ROOT}/tools/splice.py"
            "${XG_ROOT}/src/field/f_800A55B8.c"
    VERBATIM)
target_sources(transitiontest PRIVATE "${XG_TRANSITION_FIXTURE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/game/field/wide_transition.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/game/main/retailheap.c"
               "${XG_ROOT}/port/src/gte/gte.c" "${XG_ROOT}/port/src/gte/libgte.c"
               "${XG_ROOT}/port/src/game/main/trig.c")
target_compile_options(transitiontest PRIVATE -ffunction-sections -fdata-sections)
target_link_options(transitiontest PRIVATE -Wl,--gc-sections)
if(MINGW)
    # COFF unwind records retain otherwise unused LIBGTE functions.
    target_compile_options(transitiontest PRIVATE -fno-asynchronous-unwind-tables -fno-unwind-tables)
endif()

# Exercise the actual captured-background body in verticaltest; discard its
# unrelated projection entry point, whose game math is not needed here. Its
# wide pieces are port/src/game/main/wide_background.c.
target_sources(verticaltest PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/game/main/wide_background.c")
target_compile_options(verticaltest PRIVATE -ffunction-sections -fdata-sections)
target_link_options(verticaltest PRIVATE -Wl,--gc-sections)
