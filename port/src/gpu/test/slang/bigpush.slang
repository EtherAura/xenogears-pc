#version 450
// Push constants past the 256 bytes the chain writes (272 here): refused when
// the preset loads, as a shader that does not compile.
layout(push_constant) uniform Push {
    vec4 pad[16];
    vec4 SourceSize;
} params;

#include "common.inc"

#pragma stage fragment
layout(location = 0) in vec2 vTexCoord;
layout(location = 0) out vec4 FragColor;
layout(set = 0, binding = 2) uniform sampler2D Source;

void main() {
    FragColor = vec4(texture(Source, vTexCoord).rgb * params.SourceSize.x * params.pad[3].x, 1.0);
}
