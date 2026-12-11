#version 450

// Pre-rotation (vk.c, xg-mrj.3.9): the picture as the player sees it (the
// present pass's image, the window's size and orientation) into a swapchain
// image of the display's own orientation, turned `quarter` quarter turns
// clockwise, texel for texel. HDR output decodes the composed SDR image,
// scales it to paper white, then encodes it for the swapchain's color space.

layout(set = 0, binding = 0) uniform sampler2D picture;
layout(push_constant) uniform Turn {
    int quarter;
    float whiteLevel; // zero for SDR; otherwise paper white in scRGB units
    float highlightRange; // extra brightness for highlights, in paper-white units
    int pq; // encode BT.2020 and ST 2084 for an HDR10 swapchain
} turn;

layout(location = 0) out vec4 color;

vec3 srgbToLinear(vec3 srgb) {
    return mix(pow((srgb + 0.055) / 1.055, vec3(2.4)), srgb / 12.92, lessThanEqual(srgb, vec3(0.04045)));
}

vec3 hdr10(vec3 scRgb) {
    // Linear BT.709 to linear BT.2020. scRGB uses 80 nits for 1.0;
    // ST 2084 normalizes luminance to 10,000 nits before encoding.
    const mat3 toBt2020 = mat3(
        0.627404, 0.069097, 0.016391,
        0.329283, 0.919540, 0.088013,
        0.043313, 0.011362, 0.895595);
    vec3 l = pow(clamp(toBt2020 * scRgb * (80.0 / 10000.0), 0.0, 1.0), vec3(2610.0 / 16384.0));
    return pow((3424.0 / 4096.0 + (2413.0 / 128.0) * l) / (1.0 + (2392.0 / 128.0) * l),
               vec3(2523.0 / 32.0));
}

void main() {
    ivec2 at = ivec2(gl_FragCoord.xy);
    ivec2 size = textureSize(picture, 0);
    ivec2 from = at;
    if (turn.quarter == 1) {
        from = ivec2(at.y, size.y - 1 - at.x);
    } else if (turn.quarter == 2) {
        from = size - 1 - at;
    } else if (turn.quarter == 3) {
        from = ivec2(size.x - 1 - at.y, at.x);
    }
    color = texelFetch(picture, clamp(from, ivec2(0), size - 1), 0);
    if (turn.whiteLevel > 0.0) {
        // Give the bright cores room above white while keeping the dim
        // edges of a glow or beam at their reference brightness.
        float peak = max(color.r, max(color.g, color.b));
        float emission = (1.0 - color.a) * smoothstep(0.60, 0.92, peak);
        float gain = 1.0 + emission * turn.highlightRange;
        vec3 linear = srgbToLinear(color.rgb) * (turn.whiteLevel * gain);
        color = vec4(turn.pq != 0 ? hdr10(linear) : linear, 1.0);
    }
}
