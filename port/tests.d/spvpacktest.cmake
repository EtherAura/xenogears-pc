# The shaders as a program carries them that keeps them once, as they are or packed (shared/spv_shared.c,
# gpu/spv_pack.c, tools/spv_pack.py): every one is what glslc wrote, damaged packs are refused. No device needed.
# test: plain
xg_port_test(spvpacktest src/gpu/test/spvpacktest.c src/gpu/spv_pack.c DEFINES XG_SPV_PACK_TEST=1
    PORT third_party/libchdr/deps/lzma-26.02/src/LzmaDec.c INCLUDES "${XG_GPU_SHADER_OUT}")
add_dependencies(spvpacktest gpu_shaders gpu_shader_words gpu_shader_pack)
set_property(SOURCE src/gpu/test/spvpacktest.c APPEND PROPERTY OBJECT_DEPENDS
    ${XG_GPU_SHADER_INCS} "${XG_GPU_SHADER_WORDS}" "${XG_GPU_SHADER_PACK}")
