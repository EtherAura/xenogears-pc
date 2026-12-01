#version 450
// Each picture pixel as a 2 x 2 block (nearest, scale 2 in the preset); black
// unless its own name's size (DoubledSize, the pass's own output) is known.
#pragma name Doubled
layout(push_constant) uniform Push {
    vec4 DoubledSize;
} params;

#include "common.inc"

#pragma stage fragment
layout(location = 0) in vec2 vTexCoord;
layout(location = 0) out vec4 FragColor;
layout(set = 0, binding = 2) uniform sampler2D Source;

void main() {
    FragColor = texture(Source, vTexCoord) * (params.DoubledSize.xy == global.OutputSize.xy ? 1.0 : 0.0);
}
