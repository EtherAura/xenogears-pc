/*
 * A shader module for a Vulkan 1.1 or 1.2 device (spirv_compat.c, xg-mrj.3.5): the renderer's shaders are
 * compiled for Vulkan 1.3 (SPIR-V 1.6, port/src/gpu/gpu.cmake), and a device below 1.3 takes SPIR-V 1.3 at
 * most. The same module, said in SPIR-V 1.3: what it computes does not change. And for a device without the
 * demotion to a helper invocation (xg-8tzb0), the same module with each discard ending the invocation.
 */
#ifndef PORT_GPU_SPIRV_COMPAT_H
#define PORT_GPU_SPIRV_COMPAT_H

#include <stddef.h>
#include <stdint.h>

/* words (count of them) as SPIR-V 1.3: a new array (free() it) of *outCount words, or NULL when refused: the
 * module uses something SPIR-V 1.3 has no way to say, or is not SPIR-V (why, in English, names it). A module of
 * 1.3 or below is copied as it is. Of the rest, every instruction stays as it is but for:
 *   - the version (1.6 -> 1.3);
 *   - OpEntryPoint's interface: SPIR-V 1.4 lists every global variable there, 1.3 only its Input and Output ones;
 *   - the image operands SignExtend and ZeroExtend (1.4; glslang adds them to every integer image's reads and
 *     writes), which change nothing for an image of a known format: the format's own type already says how a
 *     texel widens;
 *   - NonWritable on a Function or Private variable (1.4: glslang marks a const array so), a hint 1.3 has no
 *     place for: left out;
 *   - OpTerminateInvocation (1.6; GLSL terminateInvocation) as OpKill, which Vulkan gives the same meaning, and
 *     without the SPV_KHR_terminate_invocation the module may name for it;
 *   - OpSelect of vectors by one bool (1.4): the bool made a vector of bools first (OpCompositeConstruct, and the
 *     vector type when the module has none), as 1.3 asks;
 *   - OpExtension "SPV_EXT_demote_to_helper_invocation" where the module demotes (OpDemoteToHelperInvocation:
 *     core in 1.6, the extension's same instruction in 1.3; glslang makes every GLSL discard one when it targets
 *     1.6). */
uint32_t* spvCompatDowngrade(const uint32_t* words, size_t count, size_t* outCount, char* why, size_t whySize);

/* 1 when words (count of them) is SPIR-V newer than 1.3 (spvCompatDowngrade has work to do). */
int spvCompatNewer(const uint32_t* words, size_t count);

/* words (count of them, any version) for a device without the demotion to a helper invocation (the feature
 * shaderDemoteToHelperInvocation: VK_EXT_shader_demote_to_helper_invocation, core in Vulkan 1.3): every
 * OpDemoteToHelperInvocation (glslang's GLSL discard in SPIR-V 1.6) a call of a function that ends the invocation
 * (OpTerminateInvocation in SPIR-V 1.6, OpKill below it), and the capability and the extension the demotion was
 * declared with left out. A new array (free() it) of *outCount words, or NULL when refused (why names it).
 *
 * A demoted invocation goes on as a helper whose stores and outputs count for nothing; an ended one stops. The
 * pictures differ only where something after the discard takes the other invocations of its quad or subgroup:
 * a derivative, a sample at an implicit level of detail, a group or subgroup operation, a control barrier, the
 * fragment interlock. A module where one of those can run after a discard (in the discarding block, in a block
 * reachable from it, or in a function called there) is refused, as is one that asks whether it is a helper
 * (OpIsHelperInvocationEXT, the demotion's own). A module that does not demote is copied as it is, but for the
 * capability and the extension. */
uint32_t* spvCompatTerminate(const uint32_t* words, size_t count, size_t* outCount, char* why, size_t whySize);

/* words (count of them, any version) for a device without shaderStorageImageExtendedFormats / R16_UINT storage
 * images (e.g., Adreno 530 Vulkan 1.1): every R16ui OpTypeImage becomes R32ui, and StorageImageExtendedFormats
 * capability is removed when no other extended storage image format remains. */
uint32_t* spvCompatNoR16ui(const uint32_t* words, size_t count, size_t* outCount, char* why, size_t whySize);

/* words (count of them, any version) for a device whose maxPerStageDescriptorStorageImages is 4 (the Vulkan 1.1
 * baseline, e.g. Adreno 530): NonWritable storage image variables in set 0 whose binding is in bindingMask
 * (bit b = binding b) become sampled images (Sampled=1, Format=Unknown) read with OpImageFetch Lod 0. */
uint32_t* spvCompatSampledReadonly(const uint32_t* words, size_t count, uint32_t bindingMask, size_t* outCount,
                                   char* why, size_t whySize);

#endif /* PORT_GPU_SPIRV_COMPAT_H */
