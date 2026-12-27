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

/* Older PowerVR DXT compilers refuse the native draw pipeline with the
 * glyph switches inlined. Keep the same lookup data in C, C++ and GLSL. */
#if defined(__STDC_VERSION__) || defined(__cplusplus)
#define P_TABLE(name, size) static const P_UINT name[size] = {
#define P_END }
#else
#define P_TABLE(name, size) const uint name[size] = uint[size](
#define P_END )
#endif

/* Pack two 16-bit entries per word in the larger tables. */
#define P_PAIR(lo, hi) ((lo) | ((hi) << 16u))

P_INLINE P_UINT promptLetter(P_UINT c) {
    if (c == 118u) return 0x2a00u; /* down arrow */
    P_TABLE(letters, 29)
        P_PAIR(0x0012u, 0x2083u), P_PAIR(0x2083u, 0x2083u), P_PAIR(0x05d0u, 0x1400u), P_PAIR(0x01c0u, 0x2000u),
        P_PAIR(0x12a4u, 0x7b6fu), P_PAIR(0x749au, 0x72a3u), P_PAIR(0x38a3u, 0x49edu), P_PAIR(0x79cfu, 0x7bceu),
        P_PAIR(0x2527u, 0x7befu), P_PAIR(0x79efu, 0x2083u), P_PAIR(0x1410u, 0x4454u), P_PAIR(0x0e38u, 0x1511u),
        P_PAIR(0x2083u, 0x2083u), P_PAIR(0x5beau, 0x3aebu), P_PAIR(0x624eu, 0x3b6bu), P_PAIR(0x72cfu, 0x12cfu),
        P_PAIR(0x6b4eu, 0x5bedu), P_PAIR(0x7497u, 0x2b24u), P_PAIR(0x5aedu, 0x7249u), P_PAIR(0x5bfdu, 0x5ffdu),
        P_PAIR(0x2b6au, 0x12ebu), P_PAIR(0x6b6au, 0x5aebu), P_PAIR(0x388eu, 0x2497u), P_PAIR(0x7b6du, 0x2b6du),
        P_PAIR(0x5fedu, 0x5aadu), P_PAIR(0x24adu, 0x72a7u), P_PAIR(0x324bu, 0x4889u), P_PAIR(0x6926u, 0x002au),
        P_PAIR(0x2083u, 0x0011u)
    P_END;
    P_UINT index = c - 39u;
    if (index >= 58u) return 0x2083u;
    return (letters[index >> 1u] >> ((index & 1u) * 16u)) & 0xffffu;
}

/* Must stay in system/prompt.h's enum order, beginning at PAD_GLYPH_A. */
P_INLINE P_UINT promptLabel(P_UINT id) {
    P_TABLE(labels, 26)
        P_PAIR(65u, 66u), P_PAIR(88u, 89u), P_PAIR(0x314cu, 0x3152u), P_PAIR(0x324cu, 0x3252u),
        P_PAIR(0x424cu, 0x4252u), P_PAIR(0x544cu, 0x5452u), P_PAIR(76u, 82u), P_PAIR(0x4c5au, 0x525au),
        P_PAIR(0x334cu, 0x3352u), P_PAIR(0x5453u, 0x4553u), P_PAIR(0x4b42u, 0x4e4du), P_PAIR(0x504fu, 0x4853u),
        P_PAIR(0x5243u, 43u), P_PAIR(45u, 94u), P_PAIR(118u, 60u), P_PAIR(62u, 83u),
        P_PAIR(69u, 87u), P_PAIR(78u, 0x2d2du), P_PAIR(63u, 0x5756u), P_PAIR(0x4447u, 0x5054u),
        P_PAIR(0x3150u, 0x3250u), P_PAIR(0x3350u, 0x3450u), P_PAIR(0x314du, 0x324du), P_PAIR(0x334du, 0x344du),
        P_PAIR(0x354du, 0x364du), P_PAIR(0x494du, 0x4143u)
    P_END;
    P_UINT index = id - 4u;
    if (index >= 52u) return 63u;
    return (labels[index >> 1u] >> ((index & 1u) * 16u)) & 0xffffu;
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
    P_TABLE(rows, 32)
        0x0cu, 0x1eu, 0x33u, 0x33u, 0x3fu, 0x33u, 0x33u, 0u,
        0x1fu, 0x33u, 0x33u, 0x1fu, 0x33u, 0x33u, 0x1fu, 0u,
        0x33u, 0x33u, 0x1eu, 0x0cu, 0x1eu, 0x33u, 0x33u, 0u,
        0x33u, 0x33u, 0x1eu, 0x0cu, 0x0cu, 0x0cu, 0x0cu, 0u
    P_END;
    P_UINT index = face * 8u + row;
    return index < 32u ? rows[index] : 0u;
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
    id &= 255u;
    P_TABLE(colours, 8)
        0x1accu, 0x14dau, 0x6da6u, 0x12fdu,
        0x18b9u, 0x16fdu, 0x6545u, 0x2a65u
    P_END;
    if (id >= 4u && id < 8u) return colours[id - 4u];
    if (id >= 56u && id < 60u) return colours[id - 52u];
    return 0u;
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

/* For tile renderers, keep the glyph logic out of the per-fragment draw
 * shader. A key with two characters is two independent halves, so 128
 * patterns cover every pair. A single character has its own placement.
 * IDs 60..255 all use the same fallback mark. */
#define PROMPT_WORDS ((2u * 61u + 2u * 128u) * 72u)
P_INLINE P_UINT promptTileIndex(P_UINT id, P_UINT x, P_UINT y) {
    P_UINT slot;
    if ((id & 0x8000u) != 0u) {
        P_UINT first = id & 127u, second = (id >> 7u) & 127u;
        slot = second == 0u ? 122u + first : 250u + (x < 6u ? first : second);
    } else {
        P_UINT mark = id & 255u;
        slot = ((id >> 8u) == 3u ? 61u : 0u) + (mark < 60u ? mark : 60u);
    }
    return (slot * 12u + y) * 12u + x;
}

#if defined(__STDC_VERSION__) || defined(__cplusplus)
P_INLINE void promptBuildTable(P_UINT* words) {
    for (P_UINT slot = 0; slot < PROMPT_WORDS / 72u; ++slot) {
        P_UINT id = slot < 61u ? slot : slot < 122u ? 0x300u | (slot - 61u)
                  : slot < 250u ? 0x8000u | (slot - 122u) : 0x8000u | ((slot - 250u) * 129u);
        for (P_UINT y = 0; y < 12u; ++y) {
            for (P_UINT x = 0; x < 12u; x += 2u)
                *words++ = P_PAIR(promptTexel(id, x, y), promptTexel(id, x + 1u, y));
        }
    }
}
#elif defined(TILE_IMAGE)
uint promptTileTexel(uint id, uint x, uint y) {
    if (x >= 12u || y >= 12u) return 0u;
    uint pixel = promptTileIndex(id, x, y);
    uint word = pixel >> 1u;
#ifdef PROMPT_IN_SAMPLES
    uint packed = pixels[pixels.length() - PROMPT_WORDS + word];
#else
    uint packed = uint(spans[spans.length() - PROMPT_WORDS / 4u + (word >> 2u)][word & 3u]);
#endif
    return (packed >> ((pixel & 1u) * 16u)) & 65535u;
}
#define promptTexel promptTileTexel
#endif

#undef P_UINT
#undef P_INLINE
#undef P_TABLE
#undef P_END
#undef P_PAIR
