# Which device takes render passes by default on Android (gpu/vk_dxt.h, as vk.c asks it), on made-up properties:
# the PowerVR DXT-48-1536 on Vulkan 1.3 and 1.4 with nothing chosen, and no other. No device needed.
# test: plain
xg_port_test(dxtselecttest src/gpu/test/dxtselecttest.c LIBS Vulkan::Headers)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(dxtselecttest PRIVATE -Wall -Wextra)
endif()
