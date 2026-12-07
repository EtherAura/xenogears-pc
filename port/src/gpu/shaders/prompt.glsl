/* The port's own button pictures, drawn in the style of the game's (its round
 * dark buttons, its solid combo shapes, its dialogue font's ink and outline),
 * with original 3x5 and 6x7 lettering. Pure unsigned arithmetic is shared with
 * C so the 1x cache, native dialogue, ImGui and Vulkan use the same pixels. */
#ifdef __STDC_VERSION__
#define P_UINT uint32_t
#define P_INLINE static inline
#else
#ifdef __cplusplus
#define P_UINT uint32_t
#define P_INLINE static inline
#else
#define P_UINT uint
#define P_INLINE
#endif
#endif

P_INLINE P_UINT promptLetter(P_UINT c) {
    switch (c) {
    case 65u: return 0x5beau;
    case 66u: return 0x3aebu;
    case 67u: return 0x624eu;
    case 68u: return 0x3b6bu;
    case 69u: return 0x72cfu;
    case 70u: return 0x12cfu;
    case 71u: return 0x6b4eu;
    case 72u: return 0x5bedu;
    case 73u: return 0x7497u;
    case 74u: return 0x2b24u;
    case 75u: return 0x5aedu;
    case 76u: return 0x7249u;
    case 77u: return 0x5bfdu;
    case 78u: return 0x5ffdu;
    case 79u: return 0x2b6au;
    case 80u: return 0x12ebu;
    case 81u: return 0x6b6au;
    case 82u: return 0x5aebu;
    case 83u: return 0x388eu;
    case 84u: return 0x2497u;
    case 85u: return 0x7b6du;
    case 86u: return 0x2b6du;
    case 87u: return 0x5fedu;
    case 88u: return 0x5aadu;
    case 89u: return 0x24adu;
    case 90u: return 0x72a7u;
    case 48u: return 0x7b6fu;
    case 49u: return 0x749au;
    case 50u: return 0x72a3u;
    case 51u: return 0x38a3u;
    case 52u: return 0x49edu;
    case 53u: return 0x79cfu;
    case 54u: return 0x7bceu;
    case 55u: return 0x2527u;
    case 56u: return 0x7befu;
    case 57u: return 0x79efu;
    case 61u: return 0x0e38u;
    case 91u: return 0x324bu;
    case 93u: return 0x6926u;
    case 59u: return 0x1410u;
    case 39u: return 0x0012u;
    case 44u: return 0x1400u;
    case 46u: return 0x2000u;
    case 47u: return 0x12a4u;
    case 92u: return 0x4889u;
    case 96u: return 0x0011u;
    case 43u: return 0x05d0u;
    case 45u: return 0x01c0u;
    case 60u: return 0x4454u;
    case 62u: return 0x1511u;
    case 94u: return 0x002au;
    case 118u: return 0x2a00u;
    default: return 0x2083u;
    }
}

/* Must stay in system/prompt.h's enum order, beginning at PAD_GLYPH_A. */
P_INLINE P_UINT promptLabel(P_UINT id) {
    switch (id) {
    case 4u: return 65u; case 5u: return 66u; case 6u: return 88u; case 7u: return 89u;
    case 8u: return 0x314cu; case 9u: return 0x3152u;
    case 10u: return 0x324cu; case 11u: return 0x3252u;
    case 12u: return 0x424cu; case 13u: return 0x4252u;
    case 14u: return 0x544cu; case 15u: return 0x5452u;
    case 16u: return 76u; case 17u: return 82u;
    case 18u: return 0x4c5au; case 19u: return 0x525au;
    case 20u: return 0x334cu; case 21u: return 0x3352u;
    case 22u: return 0x5453u; case 23u: return 0x4553u;
    case 24u: return 0x4b42u; case 25u: return 0x4e4du;
    case 26u: return 0x504fu; case 27u: return 0x4853u;
    case 28u: return 0x5243u; case 29u: return 43u; case 30u: return 45u;
    case 31u: return 94u; case 32u: return 118u; case 33u: return 60u; case 34u: return 62u;
    case 35u: return 83u; case 36u: return 69u; case 37u: return 87u; case 38u: return 78u;
    case 39u: return 0x2d2du;
    case 41u: return 0x5756u; case 42u: return 0x4447u; case 43u: return 0x5054u;
    case 44u: return 0x3150u; case 45u: return 0x3250u; case 46u: return 0x3350u; case 47u: return 0x3450u;
    case 48u: return 0x314du; case 49u: return 0x324du; case 50u: return 0x334du;
    case 51u: return 0x344du; case 52u: return 0x354du; case 53u: return 0x364du;
    case 54u: return 0x494du; case 55u: return 0x4143u;
    default: return 63u;
    }
}

/* The face letters A, B, X and Y: Xbox's (PAD_GLYPH_A...) and Nintendo's (PAD_GLYPH_NINTENDO_A...), 0-3;
 * any other glyph 4. */
P_INLINE P_UINT promptFace(P_UINT id) {
    id &= 255u;
    if (id >= 4u && id < 8u) return id - 4u;
    if (id >= 56u && id < 60u) return id - 56u;
    return 4u;
}

/* A face letter's rows, six pixels wide with two-pixel strokes as the game's own symbols have (bit 0 the
 * left). */
P_INLINE P_UINT promptBoldRow(P_UINT face, P_UINT row) {
    switch (face * 8u + row) {
    case 0u: return 0x0cu; case 1u: return 0x1eu; case 2u: return 0x33u; case 3u: return 0x33u;
    case 4u: return 0x3fu; case 5u: return 0x33u; case 6u: return 0x33u;
    case 8u: return 0x1fu; case 9u: return 0x33u; case 10u: return 0x33u; case 11u: return 0x1fu;
    case 12u: return 0x33u; case 13u: return 0x33u; case 14u: return 0x1fu;
    case 16u: return 0x33u; case 17u: return 0x33u; case 18u: return 0x1eu; case 19u: return 0x0cu;
    case 20u: return 0x1eu; case 21u: return 0x33u; case 22u: return 0x33u;
    case 24u: return 0x33u; case 25u: return 0x33u; case 26u: return 0x1eu;
    case 27u: case 28u: case 29u: case 30u: return 0x0cu;
    default: return 0u;
    }
}

/* The glyph's mark at (x, y) of its 12x12 picture, 1 or 0: a face letter's bold strokes (x 3-8, y 2-8),
 * else promptLabel's 3x5 lettering (y 4-8). */
P_INLINE P_UINT promptMark(P_UINT id, P_UINT x, P_UINT y) {
    P_UINT face = promptFace(id);
    if (face < 4u) {
        if (x < 3u || x >= 9u || y < 2u || y >= 9u) return 0u;
        return (promptBoldRow(face, y - 2u) >> (x - 3u)) & 1u;
    }
    P_UINT label = promptLabel(id & 255u), c = label & 255u, start = 4u;
    if (label > 255u) {
        start = x < 6u ? 2u : 6u;
        if (x >= 6u) c = label >> 8u;
    }
    if (x >= start && x < start + 3u && y >= 4u && y < 9u)
        return (promptLetter(c) >> ((y - 4u) * 3u + x - start)) & 1u;
    return 0u;
}

/* The squared distance of (x, y) from the picture's centre, in half pixels. */
P_INLINE P_UINT promptRadius2(P_UINT x, P_UINT y) {
    P_UINT dx = x * 2u > 11u ? x * 2u - 11u : 11u - x * 2u;
    P_UINT dy = y * 2u > 11u ? y * 2u - 11u : 11u - y * 2u;
    return dx * dx + dy * dy;
}

/* The dialogue font's picture (two bits a pixel: 0 clear, 1 the text's ink, 2 its outline), in the ink and
 * outline the font's own symbols have: a disc of ink in its outline, the mark cut out of it. */
P_INLINE P_UINT promptIndex(P_UINT id, P_UINT x, P_UINT y) {
    if (x >= 12u || y >= 12u) return 0u;
    P_UINT r2 = promptRadius2(x, y);
    if (r2 > 150u) return 0u;
    if (r2 > 110u) return 2u;
    return promptMark(id, x, y) != 0u ? 2u : 1u;
}

/* A face letter's colour (15-bit): Xbox's A green, B red, X blue, Y yellow; Nintendo's as the Super
 * Famicom's, A red, B yellow, X blue, Y green. Any other glyph: 0. */
P_INLINE P_UINT promptFaceColour(P_UINT id) {
    switch (id & 255u) {
    case 4u: return 0x1accu; case 5u: return 0x14dau; case 6u: return 0x6da6u; case 7u: return 0x12fdu;
    case 56u: return 0x18b9u; case 57u: return 0x16fdu; case 58u: return 0x6545u; case 59u: return 0x2a65u;
    default: return 0u;
    }
}

/* Each channel of a 15-bit colour times mul/16, plus add, at most 31. */
P_INLINE P_UINT promptShade(P_UINT c, P_UINT mul, P_UINT add) {
    P_UINT r = (c & 31u) * mul / 16u + add, g = ((c >> 5u) & 31u) * mul / 16u + add;
    P_UINT b = ((c >> 10u) & 31u) * mul / 16u + add;
    return (r > 31u ? 31u : r) | (g > 31u ? 31u : g) << 5u | (b > 31u ? 31u : b) << 10u;
}

/* The menus' and the battles' button (the game's round dark button, styles 0-2): the mark in the letter's
 * colour (other marks light grey) with a shadow below and right, a lit rim above and left, a dark edge. */
P_INLINE P_UINT promptButtonTexel(P_UINT id, P_UINT x, P_UINT y) {
    P_UINT r2 = promptRadius2(x, y), s = x + y;
    if (r2 > 150u) return 0u;
    if (r2 > 130u) return 0x0821u;
    if (r2 > 110u) return 0x1063u;
    if (promptMark(id, x, y) != 0u) return promptFace(id) < 4u ? promptFaceColour(id) : 0x5f18u;
    if (x > 0u && y > 0u && promptMark(id, x - 1u, y - 1u) != 0u) return 0x1084u;
    if (r2 > 64u && s < 9u) return 0x31aeu;
    if (r2 > 64u && s > 14u) return 0x18a5u;
    return 0x2529u;
}

/* The battle combo's solid shapes (style 3): a disc in the letter's colour (other glyphs grey), lit above
 * and left, shaded below and right, the mark near white with a shadow. */
P_INLINE P_UINT promptGemTexel(P_UINT id, P_UINT x, P_UINT y) {
    P_UINT r2 = promptRadius2(x, y), s = x + y;
    if (r2 > 140u) return 0u;
    P_UINT base = promptFace(id) < 4u ? promptFaceColour(id) : 0x4210u;
    if (promptMark(id, x, y) != 0u) return 0x77deu;
    if (x > 0u && y > 0u && promptMark(id, x - 1u, y - 1u) != 0u) return promptShade(base, 7u, 0u);
    if (r2 > 100u && s > 11u) return promptShade(base, 10u, 0u);
    if (s < 7u) return promptShade(base, 19u, 5u);
    if (s > 15u) return promptShade(base, 10u, 0u);
    return base;
}

/* A keycap's label at (x, y): one character centred, or two (seven bits each, the first in the low bits), in
 * promptLetter's 3x5 lettering on the key's top (y 3-7). */
P_INLINE P_UINT promptKeyMark(P_UINT label, P_UINT x, P_UINT y) {
    P_UINT c = label & 127u, second = (label >> 7u) & 127u, start = 4u;
    if (second != 0u) {
        start = x < 6u ? 2u : 6u;
        if (x >= 6u) c = second;
    }
    if (c != 0u && x >= start && x < start + 3u && y >= 3u && y < 8u)
        return (promptLetter(c) >> ((y - 3u) * 3u + x - start)) & 1u;
    return 0u;
}

/* A keycap's outline (1) and the clear corners outside it (2), else 0: a 12x12 square, its corners cut one
 * texel deep. The clear corners' neighbours are clear too: the Vulkan pass fills a quad's corner on its
 * diagonal from a neighbouring texel. */
P_INLINE P_UINT promptKeyEdge(P_UINT x, P_UINT y) {
    P_UINT dx = x < 11u - x ? x : 11u - x, dy = y < 11u - y ? y : 11u - y;
    if (dx + dy <= 1u) return 2u;
    if (dx + dy == 2u || dx == 0u || dy == 0u) return 1u;
    return 0u;
}

/* A keyboard key (button_symbols Keyboard): a light grey keycap with cut corners, a dark edge, a lit top
 * row, its front darker below, and the key's label dark on its top. */
P_INLINE P_UINT promptKeyTexel(P_UINT label, P_UINT x, P_UINT y) {
    P_UINT edge = promptKeyEdge(x, y);
    if (edge == 2u) return 0u;
    if (edge == 1u) return 0x1063u;
    if (y >= 9u) return 0x3dceu;
    if (promptKeyMark(label, x, y) != 0u) return 0x1084u;
    if (y == 1u) return 0x7bdeu;
    return 0x5ef7u;
}

/* The dialogue font's keycap: the key in the text's ink inside its outline, the label cut out of it. */
P_INLINE P_UINT promptKeyIndex(P_UINT label, P_UINT x, P_UINT y) {
    if (x >= 12u || y >= 12u) return 0u;
    P_UINT edge = promptKeyEdge(x, y);
    if (edge == 2u) return 0u;
    if (edge == 1u) return 2u;
    return promptKeyMark(label, x, y) != 0u ? 2u : 1u;
}

/* A glyph's 12x12 picture, 15-bit with the semi-transparency bit as the game's own button pictures have it
 * on every visible texel. id: the glyph, the style above it (texture_prompt.c: id >> 8; 3 the solid); with
 * 0x8000, a keycap and its label below (texturePromptId). */
P_INLINE P_UINT promptTexel(P_UINT id, P_UINT x, P_UINT y) {
    if (x >= 12u || y >= 12u) return 0u;
    P_UINT c = (id & 0x8000u) != 0u ? promptKeyTexel(id & 0x3fffu, x, y)
             : (id >> 8u) == 3u ? promptGemTexel(id, x, y) : promptButtonTexel(id, x, y);
    return c != 0u ? c | 0x8000u : 0u;
}
#undef P_UINT
#undef P_INLINE
