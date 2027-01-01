// The lamps' finder, halos, shadows and pool (xg-rgcf.5.37, .38; compiled as
// light_lamps.comp with -DLAMP_PASSES, included by light.comp so both modules
// share their bindings, push constants, block slots and small helpers without
// sharing workgroup memory). Passes count from 40 (vk_internal.h LIGHT_LAMPS):
//   40  lampLight   quarter grid: dim surroundings' brightness and share, fire
//                   colour, lit share, and lit colour and depth
//   41  lampSpill   quarter grid: spill ratio of the dim pixels near each lit
//                   quarter pixel over those farther out
//   42  lampJoin    quarter grid: spread spill (12 PS1 px) and fire colour and
//                   nearest depth (24 PS1 px) across the connected bright part,
//                   writing the lamps into quarterGlow (negative depth: a fire)
//   43  lampHalo    quarter grid: gather the uncut single-scattered halo into
//                   quarterWide, with luma-weighted lamp depth (1/16 view units)
//                   for the composite's depth cut
//   44  lampCells   4x4 quarter-pixel cells (16x16 PS1 px): summarise lamp
//                   position, own light, colour and fire sign into quarterE
//   45  lampPick    one 8x8 group per character ground point: measure sprite
//                   height, pick the winning lamp cluster and smooth-walk blend,
//                   apply fire flicker/sway, write into LAMP_SLOT + 2 + 2k
//                   plus one group for detected room lights without a placed set
//   46  lampPool    quarter grid: light from nearby lamp cells on dark-painted
//                   ground into quarterGlow
//   47  lampShadow  PS1 grid: each character's point-light shadow (3x3 distance-
//                   softened) into shadowImg.g, and pool cut by it into tempC.

const float LAMP_BRIGHT_LO = 0.82, LAMP_BRIGHT_HI = 0.90;
const float LAMP_STAND_LO = 1.5, LAMP_STAND_HI = 2.1;
const float LAMP_SPILL_LO = 2.0, LAMP_SPILL_HI = 2.7;
const float LAMP_NEAR_MIN = 0.05;
const float LAMP_PART = 0.001;      // sum(lit) / 16: a quarter pixel in a bright part
const float LAMP_KEEP = 0.003125;   // sum(w) / 16 (0.05 / 16): a quarter pixel kept as a lamp
const float LAMP_FIRE_MARK = 0.3;   // fire colour above this: flickers and stands upright at its base
const float LAMP_REACH = 10.0;      // halo Gaussian sigma, PS1 pixels at the focus
const float LAMP_DEPTH_SCALE = 16.0; // depth in quarterWide.a divided by this so float16 never overflows
const int LAMP_SCAN = 20;           // quarter pixels each way (80 PS1 px: lamps down to 0.42 focus)
const int LAMP_SPAN = 8 + 2 * LAMP_SCAN;
const float LAMP_PICK_REACH = 160.0; // PS1 pixels at the focus: farthest lamp that casts a character's shadow
const float LAMP_CLUSTER = 40.0;     // PS1 pixels at the focus: sources within this of the strongest are one lamp
const float LAMP_LOW = 0.15;         // character heights: a lamp lower than this over the foot casts none
const float LAMP_MAX_LEN = 2.5;      // character heights: farthest a lamp's shadow reaches
const float LAMP_FADE_H = 0.8;       // character heights: casting height over which shadow fades from feet
const float LAMP_FADE_LEN = 1.6;     // character heights: shadow length over which shadow fades from feet
const float LAMP_OUTSHINE_LO = -4.0;       // log10(1e-4): lamp rule starts
const float LAMP_OUTSHINE_HI = -2.6989700; // log10(2e-3): lamp rule is whole
const float LAMP_POOL_REACH = 3.0;   // character heights: how far a lamp's pool lights dark ground
const float LAMP_POOL_DARK_LO = 0.20, LAMP_POOL_DARK_HI = 0.27; // shown dim surroundings where pool fades out (tuned on fields 25, 9, 400)

// Orange to red, not yellow: green well under red.
float lampFireColour(vec3 c) {
    vec3 s = sqrt(max(c, 0.0));
    if (s.r <= 1.0e-3 || s.r < s.g || s.r < s.b) return 0.0;
    return smoothstep(0.18, 0.38, (s.r - s.b) / s.r) * smoothstep(0.22, 0.32, 1.0 - s.g / s.r);
}

// Flicker for a fire's lamp: the same rhythm and room-space phase as
// light.comp's flicker, taking its depth from LAMP_SLOT.w so Lighting and Glow
// can stay off.
float lampFlickerAt(vec3 p, float depth) {
    int b = int(pc.lens.w);
    vec4 s = block[b + FLICKER_SLOT];
    vec3 up = pc.view.xyz, sun = block[b].xyz;
    vec3 along = sun - up * dot(sun, up);
    if (dot(along, along) < 1.0e-6) along = cross(up, abs(up.z) < 0.9 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0));
    along = normalize(along);
    vec3 across = cross(up, along);
    vec3 rel = p - block[b + CLOUD_SLOT + 1].xyz;
    vec2 g = vec2(dot(rel, along), dot(rel, across)) / FLICKER_CELL + 0.37 * dot(rel, up) / FLICKER_CELL;
    float phase = 40.0 * cloudNoise(g, 21u);
    float t = s.y * s.z * 6.2831853;
    float wave = 0.5 * sin(t + phase) + 0.3 * sin(2.31 * t + 1.7 * phase) + 0.2 * sin(5.37 * t + 2.9 * phase);
    float noise = 2.0 * cloudNoise(vec2(s.y * s.z * 2.7, phase), 22u) - 1.0;
    return max(1.0 + depth * mix(wave, noise, 0.5 * s.w), 0.0);
}

// Pass 40, on the quarter grid: dim surroundings (brightness and share), most
// fire colour, lit share, and lit colour and lit-weighted depth.
void lampLight(ivec2 q) {
    int b = int(pc.lens.w);
    bool checkSky = b >= 0 && block[b + KEEP_SLOT].z > 0.0;
    float dimLum = 0.0, dimSum = 0.0, maxFire = 0.0, litSum = 0.0, depthSum = 0.0, count = 0.0;
    vec3 litColour = vec3(0.0);
    for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) {
        ivec2 t = q * 4 + ivec2(x, y);
        if (t.x >= pc.work.x || t.y >= pc.work.y) continue;
        count += 1.0;
        vec4 bs = imageLoad(base, t);
        float code = imageLoad(geo, t).a;
        ivec2 mid = middle(t);
        uint raw = imageLoad(depth, mid).r;
        float lit = 0.0;
        // Skip dynamically GTE-lit 3D meshes (DEPTH_LIT: Gears, turrets and the
        // battle target cursor): they reflect light rather than emit it.
        if (code > 0.0 && (raw & DEPTH_LIT) == 0u) {
            float peak = sqrt(max(bs.r, max(bs.g, bs.b)));
            float kBright = smoothstep(LAMP_BRIGHT_LO, LAMP_BRIGHT_HI, peak);
            if (kBright > 0.0) {
                float sur = textureLod(surround, quarterUv(vec2(t) + 0.5, surround), 0.0).r;
                lit = kBright * smoothstep(LAMP_STAND_LO, LAMP_STAND_HI, bs.a / max(sur, 1.0e-4));
                if (lit > 0.0 && checkSky)
                    lit *= 1.0 - skyKept(raw, imageLoad(color, pc.origin + mid).r, b);
            }
        }
        if (raw != DEPTH_SHARP) {
            float dim = 1.0 - smoothstep(0.0, 0.3, lit);
            dimLum += bs.a * dim;
            dimSum += dim;
        }
        if (lit > 0.0) {
            maxFire = max(maxFire, lampFireColour(bs.rgb) * smoothstep(0.0, 0.3, lit));
            litSum += lit;
            litColour += bs.rgb * lit;
            depthSum += code * lit;
        }
    }
    count = max(count, 1.0);
    imageStore(quarterB, q, vec4(dimLum / count, dimSum / count, maxFire, litSum / 16.0));
    imageStore(quarterE, q, vec4(litColour / 16.0, litSum > 0.0 ? depthSum / litSum : 0.0));
}

// Pass 41, on the quarter grid: for each lit quarter pixel, how much brighter
// the dim pixels within 4 PS1 px (exact 9x9 PS1-pixel box, as the prototype's
// near box, run only on lit quarter pixels) are than those 20 PS1 px out (four
// half-step rotated rings of a Gaussian of sigma 5 quarter px).
void lampSpill(ivec2 q) {
    vec4 own = imageLoad(quarterB, q);
    if (own.w <= LAMP_PART) {
        imageStore(quarterWide, q, vec4(0.0));
        return;
    }
    ivec2 c = quarterMiddle(q);
    float nearLum = 0.0, nearDim = 0.0;
    for (int dy = -4; dy <= 4; dy++) for (int dx = -4; dx <= 4; dx++) {
        ivec2 s = clamp(c + ivec2(dx, dy), ivec2(0), pc.work - 1);
        vec4 bs = imageLoad(base, s);
        float code = imageLoad(geo, s).a;
        uint raw = imageLoad(depth, middle(s)).r;
        float lit = 0.0;
        if (code > 0.0 && (raw & DEPTH_LIT) == 0u) {
            float kBright = smoothstep(LAMP_BRIGHT_LO, LAMP_BRIGHT_HI, sqrt(max(bs.r, max(bs.g, bs.b))));
            if (kBright > 0.0) {
                float sur = textureLod(surround, quarterUv(vec2(s) + 0.5, surround), 0.0).r;
                lit = kBright * smoothstep(LAMP_STAND_LO, LAMP_STAND_HI, bs.a / max(sur, 1.0e-4));
            }
        }
        if (code != 0.0 || raw != DEPTH_SHARP) {
            float dim = 1.0 - smoothstep(0.0, 0.3, lit);
            nearLum += bs.a * dim;
            nearDim += dim;
        }
    }
    ivec2 last = quarters() - 1;
    float ratio = 0.0;
    if (nearDim / 81.0 > LAMP_NEAR_MIN) {
        const vec3 rings[4] = vec3[4](vec3(2.0, 4.0, 7.7), vec3(4.5, 6.0, 8.9),
                                      vec3(7.5, 8.0, 6.3), vec3(11.0, 10.0, 2.3));
        float farLum = 0.0, farDim = 0.0;
        for (int r = 0; r < 4; r++) {
            float rad = rings[r].x, w = rings[r].z;
            int n = int(rings[r].y);
            float stepA = 6.2831853 / rings[r].y;
            for (int k = 0; k < n; k++) {
                float a = (float(k) + 0.5) * stepA; // half-step offset avoids hitting row-aligned strip lamps on ring 0
                ivec2 s = clamp(q + ivec2(round(rad * vec2(cos(a), sin(a)))), ivec2(0), last);
                vec2 nb = imageLoad(quarterB, s).rg;
                farLum += w * nb.x;
                farDim += w * nb.y;
            }
        }
        float near = nearLum / max(nearDim, 1.0e-4);
        float far = farLum / max(farDim, 1.0e-4);
        ratio = min(near / max(far, 1.0e-4), 100.0);
    }
    float depth = imageLoad(quarterE, q).a;
    imageStore(quarterWide, q, vec4(ratio, own.z, own.w, depth));
}

// Pass 42, on the quarter grid (one dispatch): 8x8 group with a 6-texel border
// (20x20 tile in shared memory twice, 12.8 KB) runs 3 steps of 3x3 max for the
// spill ratio (12 PS1 px) and 6 steps for the fire colour and nearest depth
// (24 PS1 px), across the connected bright part only.
shared vec4 lampJoinA[400], lampJoinB[400];
shared uint lampJoinAny;

void lampJoin(ivec2 q) {
    uint i = gl_LocalInvocationIndex;
    if (i == 0u) lampJoinAny = 0u;
    barrier();
    ivec2 qBase = ivec2(gl_WorkGroupID.xy) * 8;
    ivec2 origin = qBase - 6;
    ivec2 last = quarters() - 1;
    for (int k = int(i); k < 400; k += 64) {
        ivec2 s = origin + ivec2(k % 20, k / 20);
        vec4 v = vec4(0.0);
        if (s.x >= 0 && s.y >= 0 && s.x <= last.x && s.y <= last.y) {
            vec4 w = imageLoad(quarterWide, s);
            if (w.z > LAMP_PART && w.w > 0.0) {
                v = vec4(w.x, w.y, w.w, 1.0);
                atomicOr(lampJoinAny, 1u);
            }
        }
        lampJoinA[k] = v;
    }
    barrier();
    bool inGrid = q.x <= last.x && q.y <= last.y;
    if (lampJoinAny == 0u) {
        if (inGrid) imageStore(quarterGlow, q, vec4(0.0));
        return;
    }
    for (int step = 0; step < 6; step++) {
        int lo = step + 1, span = 18 - 2 * step, total = span * span;
        bool toB = (step & 1) == 0;
        for (int k = int(i); k < total; k += 64) {
            int tx = lo + k % span, ty = lo + k / span;
            int idx = ty * 20 + tx;
            vec4 cur = toB ? lampJoinA[idx] : lampJoinB[idx];
            if (cur.w > 0.0) {
                for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) {
                    vec4 nb = toB ? lampJoinA[idx + dy * 20 + dx] : lampJoinB[idx + dy * 20 + dx];
                    if (nb.w > 0.0) {
                        if (step < 3) cur.x = max(cur.x, nb.x);
                        cur.y = max(cur.y, nb.y);
                        cur.z = min(cur.z, nb.z);
                    }
                }
            }
            if (toB) lampJoinB[idx] = cur;
            else lampJoinA[idx] = cur;
        }
        barrier();
    }
    if (!inGrid) return;
    ivec2 loc = ivec2(gl_LocalInvocationID.xy);
    vec4 res = lampJoinA[(loc.y + 6) * 20 + (loc.x + 6)];
    if (res.w <= 0.0) {
        imageStore(quarterGlow, q, vec4(0.0));
        return;
    }
    float kSpill = smoothstep(LAMP_SPILL_LO, LAMP_SPILL_HI, res.x);
    float kFire = res.y;
    float lamp = max(kSpill, kFire);
    float lit = imageLoad(quarterWide, q).z;
    if (lamp * lit <= LAMP_KEEP) {
        imageStore(quarterGlow, q, vec4(0.0));
        return;
    }
    vec4 qe = imageLoad(quarterE, q);
    float outZ = kFire > LAMP_FIRE_MARK ? -res.z : qe.a;
    imageStore(quarterGlow, q, vec4(qe.rgb * lamp, outZ));
}

// Pass 43, on the quarter grid: gather the uncut single-scattered halo from
// every lamp within LAMP_SCAN quarter pixels into quarterWide (rgb: halo light
// with gain included; a: luma-weighted lamp depth / LAMP_DEPTH_SCALE).
shared uint lampBits[LAMP_SPAN][2];

void lampMark(ivec2 baseQ) {
    uint i = gl_LocalInvocationIndex;
    for (uint k = i; k < uint(LAMP_SPAN * 2); k += 64u) lampBits[k / 2u][k % 2u] = 0u;
    barrier();
    ivec2 last = quarters() - 1;
    for (uint k = i; k < uint(LAMP_SPAN * LAMP_SPAN); k += 64u) {
        ivec2 c = ivec2(int(k % uint(LAMP_SPAN)), int(k / uint(LAMP_SPAN)));
        ivec2 s = baseQ + c;
        if (s.x < 0 || s.y < 0 || s.x > last.x || s.y > last.y) continue;
        if (imageLoad(quarterGlow, s).a != 0.0) atomicOr(lampBits[c.y][c.x >> 5], 1u << uint(c.x & 31));
    }
    barrier();
}

void lampHalo(ivec2 q, ivec2 baseQ) {
    int b = int(pc.lens.w);
    float gain = b >= 0 ? block[b + LAMP_SLOT].x : 0.0;
    if (gain <= 0.0) {
        imageStore(quarterWide, q, vec4(0.0));
        return;
    }
    float flickDepth = block[b + LAMP_SLOT].w;
    vec3 v = normalize(place(middleAt(quarterMiddle(q)), 1.0));
    float unit = pc.lens.z / pc.view.w;
    float reach = LAMP_REACH * unit;
    float sizeF = 4.0 * unit;
    float invReach2 = 1.0 / max(reach * reach, 1.0e-6);
    vec3 sum = vec3(0.0);
    float depthSum = 0.0;
    ivec2 at = q - baseQ;
    for (int y = -LAMP_SCAN; y <= LAMP_SCAN; y++) {
        int row = at.y + y;
        for (int word = 0; word < 2; word++) {
            int lo = clamp(at.x - LAMP_SCAN - word * 32, 0, 32);
            int hi = clamp(at.x + LAMP_SCAN + 1 - word * 32, 0, 32);
            if (lo >= hi) continue;
            uint bits = lampBits[row][word] & (hi - lo == 32 ? 0xFFFFFFFFu : ((1u << uint(hi - lo)) - 1u) << uint(lo));
            while (bits != 0u) {
                int x = word * 32 + findLSB(bits) - at.x;
                bits &= bits - 1u;
                ivec2 s = q + ivec2(x, y);
                vec4 e = imageLoad(quarterGlow, s);
                float z = abs(e.a);
                vec3 L = place(middleAt(quarterMiddle(s)), z);
                float t0 = dot(v, L);
                float size = 4.0 * z / pc.view.w;
                float h = max(sqrt(max(dot(L, L) - t0 * t0, 0.0)), size);
                float win = exp(-0.5 * h * h * invReach2);
                if (win <= 0.003) continue;
                float S = (1.57079633 + atan(t0, h)) / h;
                vec3 E = e.rgb;
                if (e.a < 0.0 && flickDepth > 0.0) E *= lampFlickerAt(L, flickDepth);
                vec3 add = (gain * size * size / sizeF / 3.14159265 * S * win) * E;
                sum += add;
                depthSum += dot(add, vec3(0.2126, 0.7152, 0.0722)) * (z / LAMP_DEPTH_SCALE);
            }
        }
    }
    imageStore(quarterWide, q, vec4(sum, depthSum));
}

// Pass 44, on the 16x16 PS1-pixel cell grid (4x4 quarter pixels): summarise each
// cell's lamps into two texels of quarterE at (2*cx, cy) and (2*cx + 1, cy):
//   texel 0: (weighted mean view-space place, A = sum(luma * size^2 / size_f^2))
//   texel 1: (sum(E * size^2 / size_f^2), B = sum(luma^2 * size^2 / size_f^2),
//             negative when more than half of A is fire).
void lampCells(ivec2 c) {
    ivec2 qSize = quarters();
    ivec2 cSize = (qSize + 3) / 4;
    if (c.x >= cSize.x || c.y >= cSize.y) return;
    float invFocus = 1.0 / max(pc.lens.z, 1.0);
    vec3 posSum = vec3(0.0), eSum = vec3(0.0);
    float sumA = 0.0, sumB = 0.0, fireA = 0.0;
    for (int dy = 0; dy < 4; dy++) for (int dx = 0; dx < 4; dx++) {
        ivec2 q = c * 4 + ivec2(dx, dy);
        if (q.x >= qSize.x || q.y >= qSize.y) continue;
        vec4 src = imageLoad(quarterGlow, q);
        if (src.a == 0.0) continue;
        float z = abs(src.a);
        float lum = dot(src.rgb, vec3(0.2126, 0.7152, 0.0722));
        if (lum <= 1.0e-6) continue;
        float r = min(z * invFocus, 16.0);
        float r2 = r * r; // size^2 / size_f^2
        float a = lum * r2;
        posSum += place(middleAt(quarterMiddle(q)), z) * a;
        sumA += a;
        if (src.a < 0.0) fireA += a;
        eSum += src.rgb * r2;
        sumB += lum * a;
    }
    ivec2 t0 = ivec2(2 * c.x, c.y);
    ivec2 t1 = ivec2(2 * c.x + 1, c.y);
    if (sumA > 0.0) {
        vec3 avgPos = clamp(posSum / sumA, vec3(-60000.0), vec3(60000.0));
        float outB = clamp(sumB, 1.0e-6, 60000.0);
        if (fireA > 0.5 * sumA) outB = -outB;
        imageStore(quarterE, t0, vec4(avgPos, min(sumA, 60000.0)));
        if (t1.x < qSize.x) imageStore(quarterE, t1, vec4(min(eSum, vec3(60000.0)), outB));
    } else {
        imageStore(quarterE, t0, vec4(0.0));
        if (t1.x < qSize.x) imageStore(quarterE, t1, vec4(0.0));
    }
}

// Pass 45, one 8x8 workgroup per character ground point: measure the sprite's
// height H from its figure pixels above the foot, find the top two lamp
// clusters within LAMP_PICK_REACH, pick the strongest above LAMP_LOW * H, fade
// smoothly where two competing lamps tie so walking between them never jumps,
// and write the lamp and rule into block[b + LAMP_SLOT + 2 + 2*k .. +3 + 2*k].
shared float pickScore[64];
shared int pickCell[64];
shared vec3 pickExcl;
shared float pickH;
shared int pickHave;

// Both the room and the shadows break ties by the lower cell index.
void pickBest(uint i, float score, int cell) {
    pickScore[i] = score;
    pickCell[i] = cell;
    barrier();
    for (uint s = 32u; s > 0u; s >>= 1) {
        if (i < s) {
            float sa = pickScore[i], sb = pickScore[i + s];
            int ca = pickCell[i], cb = pickCell[i + s];
            if (sb > sa || (sb == sa && sb > 0.0 && cb < ca)) {
                pickScore[i] = sb;
                pickCell[i] = cb;
            }
        }
        barrier();
    }
}

// Pass 45's extra group in fields without placed lights. Find separated
// peaks, then take the position and colour of the whole luminous patch
// around each peak. No CPU readback, history or dependency on character
// ground points. The same drawing scale sets the reach as for lamp pools.
shared vec3 roomPeak[MAX_FIXTURES];

void roomPick(int b) {
    uint i = gl_LocalInvocationIndex;
    float h = block[b + LAMP_SLOT + 1].x;
    float merge2 = h * h;
    ivec2 size = quarters();
    ivec2 cells = (size + 3) / 4;
    int count = cells.x * cells.y;
    int used = 0;
    for (int k = 0; k < MAX_FIXTURES; ++k) {
        float best = 0.0;
        int cell = count;
        for (int j = int(i); j < count; j += 64) {
            ivec2 t = ivec2(2 * (j % cells.x), j / cells.x);
            vec4 a = imageLoad(quarterE, t);
            if (a.w <= 0.0 || t.x + 1 >= size.x) continue;
            float score = a.w * backdropFade(a.z);
            for (int l = 0; l < k; ++l) {
                vec3 d = a.xyz - roomPeak[l];
                if (dot(d, d) < merge2) score = 0.0;
            }
            if (score > best) { best = score; cell = j; }
        }
        pickBest(i, best, cell);
        if (pickScore[0] <= 0.0) break;
        if (i == 0u) {
            ivec2 c = ivec2(pickCell[0] % cells.x, pickCell[0] / cells.x);
            vec3 peak = imageLoad(quarterE, ivec2(2 * c.x, c.y)).xyz;
            roomPeak[k] = peak;
            vec4 centre = vec4(0.0);
            vec3 energy = vec3(0.0);
            float fire = 0.0;
            for (int y = -2; y <= 2; ++y) for (int x = -2; x <= 2; ++x) {
                ivec2 n = c + ivec2(x, y);
                if (any(lessThan(n, ivec2(0))) || any(greaterThanEqual(n, cells))) continue;
                ivec2 t = ivec2(2 * n.x, n.y);
                vec4 a = imageLoad(quarterE, t);
                if (a.w <= 0.0 || t.x + 1 >= size.x) continue;
                vec3 d = a.xyz - peak;
                float weight = (1.0 - smoothstep(0.25, 1.0, dot(d, d) / merge2)) * backdropFade(a.z);
                vec4 e = imageLoad(quarterE, t + ivec2(1, 0));
                centre += vec4(a.xyz, 1.0) * (a.w * weight);
                energy += e.rgb * weight;
                if (e.w < 0.0) fire += a.w * weight;
            }
            vec3 p = centre.xyz / max(centre.w, 1.0e-8);
            vec2 pixel = pc.lens.xy + pc.view.w * p.xy / max(p.z, 1.0);
            vec2 edge = min(pixel, vec2(pc.work) - pixel);
            float power = max(energy.r, max(energy.g, energy.b));
            // A lone bright texel is too little evidence. Fade away gently
            // near the edge of the picture and bound the reach of large fires.
            float strength = smoothstep(0.055, 0.85, power) * smoothstep(0.0, 16.0, min(edge.x, edge.y));
            if (strength > 0.0) {
                vec3 tint = energy / power;
                float flicker = block[b + LAMP_SLOT].w;
                if (fire > centre.w * 0.5 && flicker > 0.0) strength *= lampFlickerAt(p, flicker);
                float extent = smoothstep(0.0, 5.0, power);
                int slot = b + FIXTURE_SLOT + 2 * used++;
                block[slot] = vec4(p, h * mix(2.15, 3.5, extent));
                block[slot + 1] = vec4(tint, strength * mix(1.30, 1.85, extent));
            }
        }
        barrier();
    }
    // Negative counts select local spill only. Zero leaves the frame alone.
    if (i == 0u) block[b + LAMP_SLOT + 1].w = -float(used);
}

void lampPick() {
    uint i = gl_LocalInvocationIndex;
    int figIdx = int(gl_WorkGroupID.x);
    int b = int(pc.lens.w);
    if (b < 0) return;
    if (figIdx == int(block[b + 1].x)) {
        roomPick(b);
        return;
    }
    vec3 F = block[b + 2 + figIdx].xyz;
    vec3 feet = shadowFeet(b, figIdx);
    int slot = b + LAMP_SLOT + 2 + 2 * figIdx;
    if (F.z <= 1.0) {
        if (i == 0u) {
            block[slot] = vec4(0.0);
            block[slot + 1] = vec4(0.0);
        }
        return;
    }
    vec3 up = pc.view.xyz;
    vec3 cardX = normalize(vec3(1.0, 0.0, 0.0) - up.x * up);
    float scale = feet.z / pc.view.w;

    // 1. Measure sprite height H (8 columns x 32 rows = 256 samples across 64 threads).
    float maxH = 0.0;
    for (int s = int(i); s < 256; s += 64) {
        int col = s & 7, row = s >> 3;
        float colOff = (float(col) - 3.5) * 3.5; // -12.25 .. +12.25 PS1 px at the foot
        float upPx = 1.5 + float(row) * 3.0;     // 1.5 .. 94.5 PS1 px above the foot
        vec3 samplePt = feet + (colOff * scale) * cardX + (upPx * scale) * up;
        if (samplePt.z <= 1.0) continue;
        ivec2 px = ivec2(floor(samplePt.xy * pc.view.w / samplePt.z + pc.lens.xy));
        if (px.x < 0 || px.y < 0 || px.x >= pc.work.x || px.y >= pc.work.y) continue;
        float code = imageLoad(geo, px).a;
        if (code < 0.0 && abs(-code - feet.z) <= FIGURE_DEPTH * feet.z) {
            vec3 p = place(middleAt(px), -code);
            float h = dot(p - feet, up);
            float w = abs(dot(p - feet, cardX));
            if (h > 0.0 && h <= FIGURE_HEIGHT * scale && w <= FIGURE_WIDTH * scale) maxH = max(maxH, h);
        }
    }
    pickScore[i] = maxH;
    barrier();
    for (uint s = 32u; s > 0u; s >>= 1) {
        if (i < s) pickScore[i] = max(pickScore[i], pickScore[i + s]);
        barrier();
    }
    if (i == 0u) pickH = pickScore[0];
    barrier();
    if (pickH <= 0.0) {
        if (i == 0u) {
            block[slot] = vec4(0.0);
            block[slot + 1] = vec4(0.0);
        }
        return;
    }
    float H = max(pickH, 8.0 * scale);
    vec3 chest = F + up * (0.5 * H);
    float unit = pc.lens.z / pc.view.w;
    float sizeF = 4.0 * unit;
    float sizeF2 = sizeF * sizeF;
    float reach = LAMP_PICK_REACH * unit;
    float invReach2 = 1.0 / max(reach * reach, 1.0e-6);
    float near2 = sizeF2;
    float cluster = LAMP_CLUSTER * unit;
    float cluster2 = cluster * cluster;
    float bound2 = (reach + cluster) * (reach + cluster);
    ivec2 qSize = quarters();
    ivec2 cSize = (qSize + 3) / 4;
    int cellCount = cSize.x * cSize.y;

    // 2. Find the top two non-overlapping lamp clusters (deterministic tie-break: lower cell index).
    vec3 candL[2];
    float candScore[2] = float[2](0.0, 0.0);
    float candStrength[2] = float[2](0.0, 0.0);
    float candOwn[2] = float[2](0.0, 0.0);
    bool candFire[2] = bool[2](false, false);
    if (i == 0u) {
        pickExcl = vec3(0.0);
        pickHave = 0;
    }
    barrier();

    for (int round = 0; round < 2; round++) {
        float bestScore = 0.0;
        int bestIdx = cellCount;
        vec3 excl = pickExcl;
        for (int idx = int(i); idx < cellCount; idx += 64) {
            int cx = idx % cSize.x, cy = idx / cSize.x;
            vec4 t0 = imageLoad(quarterE, ivec2(2 * cx, cy));
            if (t0.w <= 0.0) continue;
            if (round == 1) {
                vec3 de = t0.xyz - excl;
                if (dot(de, de) < cluster2) continue;
            }
            vec3 dc = t0.xyz - chest;
            if (dot(dc, dc) > bound2) continue;
            float score = 0.0;
            for (int dy = -3; dy <= 3; dy++) for (int dx = -3; dx <= 3; dx++) {
                ivec2 nc = ivec2(cx + dx, cy + dy);
                if (nc.x < 0 || nc.y < 0 || nc.x >= cSize.x || nc.y >= cSize.y) continue;
                vec4 nt0 = imageLoad(quarterE, ivec2(2 * nc.x, nc.y));
                if (nt0.w <= 0.0) continue;
                if (round == 1) {
                    vec3 de = nt0.xyz - excl;
                    if (dot(de, de) < cluster2) continue;
                }
                vec3 dp = nt0.xyz - t0.xyz;
                if (dot(dp, dp) >= cluster2) continue;
                vec4 nt1 = 2 * nc.x + 1 < qSize.x ? imageLoad(quarterE, ivec2(2 * nc.x + 1, nc.y)) : vec4(0.0);
                vec3 v = nt0.xyz - chest;
                float d2 = dot(v, v);
                float w = max(1.0 - d2 * invReach2, 0.0);
                if (w <= 0.0) continue;
                score += (abs(nt1.w) * sizeF2) * (w * w / max(d2, near2));
            }
            if (score > bestScore || (score == bestScore && score > 0.0 && idx < bestIdx)) {
                bestScore = score;
                bestIdx = idx;
            }
        }
        pickBest(i, bestScore, bestIdx);
        if (i == 0u) {
            float winScore = pickScore[0];
            int winIdx = pickCell[0];
            pickHave = winScore > 0.0 && winIdx < cellCount ? 1 : 0;
            if (pickHave != 0) {
                ivec2 wc = ivec2(winIdx % cSize.x, winIdx / cSize.x);
                vec3 centerPos = imageLoad(quarterE, ivec2(2 * wc.x, wc.y)).xyz;
                vec3 posSum = vec3(0.0);
                float ownSum = 0.0, fireOwn = 0.0, lightSum = 0.0;
                for (int dy = -3; dy <= 3; dy++) for (int dx = -3; dx <= 3; dx++) {
                    ivec2 nc = wc + ivec2(dx, dy);
                    if (nc.x < 0 || nc.y < 0 || nc.x >= cSize.x || nc.y >= cSize.y) continue;
                    vec4 nt0 = imageLoad(quarterE, ivec2(2 * nc.x, nc.y));
                    if (nt0.w <= 0.0) continue;
                    if (round == 1) {
                        vec3 de = nt0.xyz - excl;
                        if (dot(de, de) < cluster2) continue;
                    }
                    vec3 dp = nt0.xyz - centerPos;
                    if (dot(dp, dp) >= cluster2) continue;
                    vec4 nt1 = 2 * nc.x + 1 < qSize.x ? imageLoad(quarterE, ivec2(2 * nc.x + 1, nc.y)) : vec4(0.0);
                    float own = nt0.w * sizeF2;
                    posSum += nt0.xyz * own;
                    ownSum += own;
                    if (nt1.w < 0.0) fireOwn += own;
                    vec3 v = nt0.xyz - chest;
                    float d2 = dot(v, v);
                    float w = max(1.0 - d2 * invReach2, 0.0);
                    lightSum += own * (w * w / max(d2, near2));
                }
                candL[round] = posSum / max(ownSum, 1.0e-12);
                candScore[round] = winScore;
                candStrength[round] = lightSum * (0.5 / 3.14159265); // ALBEDO / pi
                candOwn[round] = ownSum;
                candFire[round] = fireOwn > 0.5 * ownSum;
                if (round == 0) pickExcl = centerPos;
            }
        }
        barrier();
        if (pickHave == 0) break;
    }

    if (i != 0u) return;
    bool ok0 = candScore[0] > 0.0 && dot(candL[0] - F, up) > LAMP_LOW * H;
    bool ok1 = candScore[1] > 0.0 && dot(candL[1] - F, up) > LAMP_LOW * H;
    if (!ok0 && !ok1) {
        block[slot] = vec4(0.0);
        block[slot + 1] = vec4(0.0, H, 0.0, 0.0);
        return;
    }
    int chosen = ok0 ? 0 : 1;
    vec3 L = candL[chosen];
    float strength = candStrength[chosen];
    float ownSum = candOwn[chosen];
    bool isFire = candFire[chosen];
    float walkBlend = 1.0;
    if (ok0 && ok1) walkBlend = smoothstep(0.0, 0.15, (candScore[0] - candScore[1]) / max(candScore[0], 1.0e-20));
    float logS = log(max(strength, 1.0e-6)) / 2.30258509;
    float lead = smoothstep(LAMP_OUTSHINE_LO, LAMP_OUTSHINE_HI, logS);
    float fl = 1.0;
    float flickDepth = block[b + LAMP_SLOT].w;
    if (isFire && flickDepth > 0.0) {
        fl = lampFlickerAt(L, flickDepth);
        float qSizeU = 4.0 * L.z / pc.view.w;
        float approxCount = max(ownSum / max(qSizeU * qSizeU, 1.0e-4), 1.0);
        float lampSize = sqrt(approxCount) * qSizeU;
        vec3 moved = L + up * ((fl - 1.0) * 0.6 * lampSize);
        if (dot(moved - F, up) >= 0.10 * H) L = moved;
    }
    float shadowStrength = lead * walkBlend * min(fl, 1.6);
    block[slot] = vec4(L, shadowStrength);
    block[slot + 1] = vec4(lead, H, 0.0, 0.0);
}

// Pass 46, on the quarter grid: mark every non-empty lamp cell into lampBits
// (reusing pass 43's shared array), then gather the pool light onto scenery
// where the surrounding dim ground is dark-painted, into quarterGlow.
void lampPoolMark() {
    uint i = gl_LocalInvocationIndex;
    ivec2 qSize = quarters();
    int cw = min((qSize.x + 3) / 4, 64);
    int ch = min((qSize.y + 3) / 4, LAMP_SPAN);
    for (uint k = i; k < uint(ch * 2); k += 64u) lampBits[k / 2u][k % 2u] = 0u;
    barrier();
    int total = cw * ch;
    for (int k = int(i); k < total; k += 64) {
        int cx = k % cw, cy = k / cw;
        if (imageLoad(quarterE, ivec2(2 * cx, cy)).a > 0.0)
            atomicOr(lampBits[cy][cx >> 5], 1u << uint(cx & 31));
    }
    barrier();
}

void lampPool(ivec2 q) {
    int b = int(pc.lens.w);
    float poolGain = b >= 0 ? block[b + LAMP_SLOT].z : 0.0;
    if (poolGain <= 0.0) {
        imageStore(quarterGlow, q, vec4(0.0));
        return;
    }
    // Find a scenery pixel in this 4x4 quarter block (starting at quarterMiddle)
    // so a character standing over dark ground leaves no hole under its feet.
    ivec2 t = quarterMiddle(q);
    vec4 g = imageLoad(geo, t);
    if (g.a <= 0.0) {
        for (int dy = 0; dy < 4 && g.a <= 0.0; dy++) for (int dx = 0; dx < 4 && g.a <= 0.0; dx++) {
            ivec2 s = q * 4 + ivec2(dx, dy);
            if (s.x >= pc.work.x || s.y >= pc.work.y) continue;
            vec4 sg = imageLoad(geo, s);
            if (sg.a > 0.0) { t = s; g = sg; }
        }
    }
    if (g.a <= 0.0) {
        imageStore(quarterGlow, q, vec4(0.0));
        return;
    }
    float z = g.a;
    float fade = backdropFade(z);
    if (fade <= 0.0) {
        imageStore(quarterGlow, q, vec4(0.0, 0.0, 0.0, z));
        return;
    }
    ivec2 qSize = quarters();
    const ivec2 ring[13] = ivec2[13](
        ivec2(0, 0),
        ivec2(3, 0), ivec2(-3, 0), ivec2(0, 3), ivec2(0, -3),
        ivec2(6, 0), ivec2(-6, 0), ivec2(0, 6), ivec2(0, -6),
        ivec2(4, 4), ivec2(-4, 4), ivec2(4, -4), ivec2(-4, -4)
    );
    float dimLum = 0.0, dimW = 0.0;
    for (int k = 0; k < 13; k++) {
        ivec2 s = clamp(q + ring[k], ivec2(0), qSize - 1);
        vec2 nb = imageLoad(quarterB, s).rg;
        dimLum += nb.x;
        dimW += nb.y;
    }
    float groundShown = dimW > 1.0e-4 ? sqrt(max(dimLum / dimW, 0.0)) : 1.0;
    float darkMask = 1.0 - smoothstep(LAMP_POOL_DARK_LO, LAMP_POOL_DARK_HI, groundShown);
    if (darkMask <= 0.0) {
        imageStore(quarterGlow, q, vec4(0.0, 0.0, 0.0, z));
        return;
    }
    float poolH = block[b + LAMP_SLOT + 1].x;
    if (poolH <= 0.0) {
        int count = min(int(block[b + 1].x), MAX_FIGURES);
        float hSum = 0.0, hCnt = 0.0;
        for (int k = 0; k < count; k++) {
            float fh = block[b + LAMP_SLOT + 3 + 2 * k].y;
            if (fh > 0.0) { hSum += fh; hCnt += 1.0; }
        }
        poolH = hCnt > 0.0 ? hSum / hCnt : 30.0 * pc.lens.z / pc.view.w;
    }
    float reach = LAMP_POOL_REACH * poolH;
    float reach2 = reach * reach;
    float invReach2 = 1.0 / max(reach2, 1.0e-6);
    float minD2 = (0.5 * poolH) * (0.5 * poolH);
    float sizeF = 4.0 * pc.lens.z / pc.view.w;
    float sizeF2 = sizeF * sizeF;
    float flickDepth = block[b + LAMP_SLOT].w;
    vec3 P = place(middleAt(t), z);
    vec3 N = g.xyz;
    vec3 acc = vec3(0.0);
    int ch = min((qSize.y + 3) / 4, LAMP_SPAN);
    for (int cy = 0; cy < ch; cy++) {
        for (int word = 0; word < 2; word++) {
            uint bits = lampBits[cy][word];
            while (bits != 0u) {
                int cx = word * 32 + findLSB(bits);
                bits &= bits - 1u;
                vec4 t0 = imageLoad(quarterE, ivec2(2 * cx, cy));
                vec3 v = t0.xyz - P;
                float d2 = dot(v, v);
                if (d2 >= reach2) continue;
                vec4 t1 = 2 * cx + 1 < qSize.x ? imageLoad(quarterE, ivec2(2 * cx + 1, cy)) : vec4(0.0);
                float win = 1.0 - d2 * invReach2;
                win *= win;
                float dist = sqrt(max(d2, 1.0e-6));
                float face = clamp((dot(N, v) / dist + 0.3) / 1.3, 0.0, 1.0);
                vec3 E = t1.xyz * sizeF2;
                if (t1.w < 0.0 && flickDepth > 0.0) E *= lampFlickerAt(t0.xyz, flickDepth);
                acc += E * (win * face / max(d2, minD2));
            }
        }
    }
    vec3 outPool = min((poolGain * darkMask * fade) * acc, vec3(60000.0));
    imageStore(quarterGlow, q, vec4(outPool, z));
}

// Fixed lights use the room's view-space coordinates, even in a shot with
// no registered feet. Evaluate once per grid pixel. The glow and bounce
// passes have finished with tempA. Its alpha marks scenery (-1) or the
// total light reaching a sprite before accounting for its facing (>= 0).
vec4 fixtureTerms(ivec2 t, int b, vec4 g, vec4 settings) {
    bool figure = g.a < 0.0;
    if (g.a == 0.0 || (figure ? settings.y : settings.z) <= 0.0) return vec4(0.0);
    vec3 normal = g.xyz;
    if (figure) {
        float x = clamp(imageLoad(terms, t).a, -0.96, 0.96);
        normal = normalize(vec3(x, -0.08, -0.63 * sqrt(1.0 - x * x)));
    }
    vec3 p = place(middleAt(t), abs(g.a));
    vec3 sum = vec3(0.0);
    float incident = 0.0;
    bool detected = settings.w < 0.0;
    for (int i = 0; i < min(int(abs(settings.w)), MAX_FIXTURES); ++i) {
        vec4 source = block[b + FIXTURE_SLOT + 2 * i];
        vec3 d = source.xyz - p;
        float dist = length(d);
        if (dist >= source.w) continue;
        vec4 colour = block[b + FIXTURE_SLOT + 2 * i + 1];
        float amount = colour.w * (1.0 - smoothstep(0.06, 1.0, dist / source.w));
        float facing = dot(normal, d / max(dist, 1.0));
        float diffuse = figure ? smoothstep(-0.32, 0.82, facing) : 0.22 + 0.78 * min(abs(facing), 1.0);
        if (detected && !figure) diffuse = 0.18 + 0.82 * max(facing, 0.0);
        sum += colour.rgb * (amount * diffuse);
        incident += amount;
    }
    return vec4(sum, figure ? incident : -1.0);
}

// Pass 47, on the PS1 grid: gather each character's point-light shadow from its
// chosen lamp with a 3x3 tap whose spacing grows with distance from the foot
// (shadowImg.g, preserving .r and .b), and write the ground pool cut by it into
// tempC (depth in .a).
void lampShadow(ivec2 t) {
    int b = int(pc.lens.w);
    vec4 g = imageLoad(geo, t);
    float code = g.a;
    vec4 was = imageLoad(shadowImg, t);
    if (b >= 0 && block[b + LAMP_SLOT + 1].w != 0.0)
        imageStore(tempA, t, fixtureTerms(t, b, g, block[b + LAMP_SLOT + 1]));
    if (b < 0 || code <= 0.0) {
        imageStore(shadowImg, t, vec4(was.r, 0.0, was.b, was.a));
        imageStore(tempC, t, vec4(0.0, 0.0, 0.0, code));
        return;
    }
    vec3 P = place(middleAt(t), code);
    vec3 up = pc.view.xyz;
    vec3 cardX = normalize(vec3(1.0, 0.0, 0.0) - up.x * up);
    int count = min(int(block[b + 1].x), MAX_FIGURES);
    float lampS = 0.0;
    float fadeBg = backdropFade(code);
    if (fadeBg > 0.0) {
        for (int k = 0; k < count; k++) {
            vec4 lampData = block[b + LAMP_SLOT + 2 + 2 * k];
            float str = lampData.w;
            if (str <= 0.0) continue;
            vec3 F = block[b + 2 + k].xyz;
            if (F.z <= 1.0) continue;
            vec3 feet = shadowFeet(b, k);
            float H = block[b + LAMP_SLOT + 3 + 2 * k].y;
            if (H <= 0.0) continue;
            vec3 relL = lampData.xyz - F;
            float Hl = dot(relL, up);
            vec3 level = relL - Hl * up;
            float D = max(length(level), 1.0e-3);
            vec3 along = -level / D;
            vec3 across = cross(up, along);
            vec3 relP = P - F;
            float x = dot(relP, along);
            float lat = dot(relP, across);
            float hq = dot(relP, up);
            float scale = F.z / pc.view.w;
            float reach = LAMP_MAX_LEN * H;
            float stepU = mix(0.25, 2.6, clamp(max(x, 0.0) / (1.5 * H), 0.0, 1.0)) * (code / pc.view.w);
            if (x < -2.0 * scale - stepU || x > reach + stepU) continue;
            if (abs(lat) > 0.6 * H + 0.6 * max(x, 0.0) + stepU) continue;
            if (abs(hq) > 0.12 * H + 0.05 * max(x, 0.0)) continue;
            float tapSum = 0.0, wTotal = 0.0;
            for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) {
                float wTap = (dx == 0 ? 1.0 : 0.7) * (dy == 0 ? 1.0 : 0.7);
                wTotal += wTap;
                float xs = x + float(dx) * stepU;
                float ls = lat + float(dy) * stepU;
                if (xs <= -2.0 * scale || xs >= reach) continue;
                float X = max(xs, 0.0);
                if (abs(ls) >= 0.6 * H + 0.6 * X) continue;
                float bH = Hl * X / (D + X);
                float bw = ls * (D / (D + X));
                if (bH < 0.0 || bH > FIGURE_HEIGHT * scale || abs(bw) > FIGURE_WIDTH * scale) continue;
                vec3 Sp = feet + bw * cardX + bH * up;
                if (Sp.z <= 1.0) continue;
                ivec2 sp = ivec2(floor(Sp.xy * pc.view.w / Sp.z + pc.lens.xy));
                if (sp.x < 0 || sp.y < 0 || sp.x >= pc.work.x || sp.y >= pc.work.y) continue;
                float sc = imageLoad(geo, sp).a;
                if (sc < 0.0 && abs(-sc - feet.z) <= FIGURE_DEPTH * feet.z) {
                    float f = mix(1.0, FIGURE_FADE_TO, clamp(max(bH / (LAMP_FADE_H * H), X / (LAMP_FADE_LEN * H)), 0.0, 1.0));
                    f *= 1.0 - smoothstep(0.7, 1.0, X / reach);
                    tapSum += f * wTap;
                }
            }
            lampS = max(lampS, (tapSum / wTotal) * fadeBg * str);
        }
    }
    lampS = clamp(lampS, 0.0, 1.0);
    imageStore(shadowImg, t, vec4(was.r, lampS, was.b, was.a));

    vec3 poolVal = vec3(0.0);
    if (block[b + LAMP_SLOT].z > 0.0 && (pc.flags & DEBUG) == 0) {
        vec2 f = vec2(t) / 4.0 - 0.5;
        ivec2 q0 = ivec2(floor(f));
        vec2 w = f - vec2(q0);
        ivec2 qLast = quarters() - 1;
        float total = 0.0;
        for (int m = 0; m < 4; m++) {
            ivec2 o = ivec2(m & 1, m >> 1);
            vec4 v = imageLoad(quarterGlow, clamp(q0 + o, ivec2(0), qLast));
            if (v.a <= 0.0) continue;
            float wt = (o.x == 1 ? w.x : 1.0 - w.x) * (o.y == 1 ? w.y : 1.0 - w.y);
            wt = (wt + 0.02) * exp(-abs(v.a - code) / (0.05 * code));
            poolVal += v.rgb * wt;
            total += wt;
        }
        if (total > 1.0e-5) poolVal /= total;
        poolVal *= (1.0 - lampS);
    }
    imageStore(tempC, t, vec4(poolVal, code));
}

void main() {
    ivec2 t = ivec2(gl_GlobalInvocationID.xy);
    int pass = ONLY_PASS >= 0 ? ONLY_PASS : pc.pass;
    if (pass == 42) {
        lampJoin(t);
        return;
    }
    if (pass == 43) {
        ivec2 baseQ = ivec2(gl_WorkGroupID.xy) * 8 - LAMP_SCAN;
        lampMark(baseQ);
        ivec2 q = quarters();
        if (t.x < q.x && t.y < q.y) lampHalo(t, baseQ);
        return;
    }
    if (pass == 44) {
        lampCells(t);
        return;
    }
    if (pass == 45) {
        lampPick();
        return;
    }
    if (pass == 46) {
        lampPoolMark();
        ivec2 q = quarters();
        if (t.x < q.x && t.y < q.y) lampPool(t);
        return;
    }
    if (pass == 47) {
        if (t.x < pc.work.x && t.y < pc.work.y) lampShadow(t);
        return;
    }
    ivec2 q = quarters();
    if (t.x >= q.x || t.y >= q.y) return;
    if (pass == 40) lampLight(t);
    else if (pass == 41) lampSpill(t);
}
