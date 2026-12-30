# The shader worker, including a failed start and two callers. No device needed.
# test: plain
xg_port_test(spvthreadtest src/gpu/test/spvthreadtest.c src/shared/spv_shared.c DEFINES XG_PACK_SHADERS=1
    PORT third_party/libchdr/deps/lzma-26.02/src/LzmaDec.c INCLUDES "${XG_GPU_SHADER_OUT}" LIBS SDL3::SDL3)
add_dependencies(spvthreadtest gpu_shader_words gpu_shader_pack)
