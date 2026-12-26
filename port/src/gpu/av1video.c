/*
 * AV1 replacement videos (av1video.h): the frames of a WebM file's video
 * track (webm.c) through dav1d's documented API (dav1d.h: dav1d_send_data,
 * dav1d_get_picture, dav1d_flush), and its pictures into RGBA with the
 * sequence header's matrix coefficients and range (ITU-T H.273: the Kr and Kb
 * of BT.601, BT.709, BT.2020, SMPTE 240 and FCC, and identity, whose planes
 * are G, B and R; what the other matrices get: coefficients()).
 */

#include "av1video.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "moviepack.h"
#include "webm.h"

#ifdef XG_HAVE_DAV1D
#include <dav1d/dav1d.h>
#include <SDL3/SDL_cpuinfo.h>

#if defined(__x86_64__) && defined(__GNUC__)
#include <immintrin.h>
#define MOVIE_AVX2 1
#endif

struct MovieVideo {
    Webm webm;
    Dav1dContext* dec;
    int next;       /* the next frame to send */
    int queued;     /* frames already sent beyond the last picture returned */
    Dav1dData data; /* its data not taken yet */
    /* The last picture the decoder gave, this struct's own reference: frame
     * pic.m.timestamp's, shown again without the decoder when that frame is
     * asked for again. None while pic.data[0] is NULL. */
    Dav1dPicture pic;
    uint8_t* buf;
    size_t cap;
};

int movieVideoAvailable(void) {
    return 1;
}

MovieVideo* movieVideoOpen(const char* path, char* err, size_t errCap) {
    MovieVideo* v = calloc(1, sizeof(*v));
    if (v == NULL) {
        snprintf(err, errCap, "out of memory");
        return NULL;
    }
    if (!webmOpen(&v->webm, path, err, errCap)) {
        free(v);
        return NULL;
    }
    if (strcmp(v->webm.codec, "V_AV1") != 0) {
        snprintf(err, errCap, "%s: the video is %s, not AV1 (V_AV1)", path, v->webm.codec);
        webmClose(&v->webm);
        free(v);
        return NULL;
    }
    Dav1dSettings s;
    dav1d_default_settings(&s);
    /* At high rates overlap decoding the next picture with converting this
     * one. Keep the single-frame path on smaller machines and movies. */
    int64_t interval = v->webm.frames > 1 ? movieVideoTime(v, 1) : 0;
    int parallel = v->webm.width >= 1920 && v->webm.height >= 1080 && interval > 0 && interval <= 25000000 &&
                   SDL_GetNumLogicalCPUCores() >= 8;
    s.n_threads = parallel ? 4 : 2;
    s.max_frame_delay = parallel ? 2 : 1;
    /* No picture larger than a movie pack may hold: dav1d refuses a frame
     * header past it before it allocates the frame (the sides: toRgba). */
    s.frame_size_limit = MOVIE_PACK_MAX_PIXELS;
    if (dav1d_open(&v->dec, &s) < 0) {
        snprintf(err, errCap, "%s: the AV1 decoder would not start", path);
        webmClose(&v->webm);
        free(v);
        return NULL;
    }
    return v;
}

void movieVideoClose(MovieVideo* v) {
    if (v == NULL) {
        return;
    }
    dav1d_data_unref(&v->data);
    dav1d_picture_unref(&v->pic);
    dav1d_close(&v->dec);
    webmClose(&v->webm);
    free(v->buf);
    free(v);
}

int movieVideoFrames(const MovieVideo* v) {
    return v->webm.frames;
}

int64_t movieVideoTime(const MovieVideo* v, int i) {
    return v->webm.frame[i].timeNs - v->webm.frame[0].timeNs;
}

int movieVideoFrameAt(const MovieVideo* v, int64_t t) {
    int lo = 0, hi = v->webm.frames - 1, at = -1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (movieVideoTime(v, mid) <= t) {
            at = mid;
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    return at;
}

/* The luma coefficients (Kr, Kb) of a matrix; unknown: BT.601, what
 * ffmpeg's RGB to YUV conversion uses when nothing is set (a video tagged
 * BT.709, e.g. ffmpeg -colorspace bt709, gets BT.709). The matrices left in the
 * default (YCgCo, the chromaticity-derived ones, ICtCp...) need other arithmetic
 * than toRgba's and are shown as BT.709; identity needs none (toRgba). */
static void coefficients(const Dav1dPicture* p, float* kr, float* kb) {
    int m = p->seq_hdr != NULL ? (int)p->seq_hdr->mtrx : DAV1D_MC_UNKNOWN;
    if (m == DAV1D_MC_UNKNOWN) {
        m = DAV1D_MC_BT601;
    }
    switch (m) {
    case DAV1D_MC_BT470BG:
    case DAV1D_MC_BT601:
        *kr = 0.299f, *kb = 0.114f;
        break;
    case DAV1D_MC_BT2020_NCL:
    case DAV1D_MC_BT2020_CL:
        *kr = 0.2627f, *kb = 0.0593f;
        break;
    case DAV1D_MC_SMPTE240:
        *kr = 0.212f, *kb = 0.087f;
        break;
    case DAV1D_MC_FCC:
        *kr = 0.30f, *kb = 0.11f;
        break;
    default:
        *kr = 0.2126f, *kb = 0.0722f;
        break;
    }
}

static uint8_t clamp8(int v) {
    return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
}

#ifdef MOVIE_AVX2
/* Most HD videos use 8-bit 4:2:0. Share each chroma calculation between
 * four pixels, keeping toRgba's exact 16.16 arithmetic and rounding.
 * Only whole 16 x 2 blocks, so no row padding or alignment is required. */
__attribute__((target("avx2")))
static void convert420(const Dav1dPicture* p, uint8_t* out, int y0, int kY, int kRv, int kBu, int kGu, int kGv) {
    const int w = p->p.w, h = p->p.h;
    const __m256i middle = _mm256_set1_epi32(128);
    const __m256i offset = _mm256_set1_epi32(32768 - y0 * kY);
    const __m256i alpha = _mm256_set1_epi32(255 << 16);
    for (int y = 0; y < h; y += 2) {
        const uint8_t* yr = (const uint8_t*)p->data[0] + (ptrdiff_t)y * p->stride[0];
        const uint8_t* ur = (const uint8_t*)p->data[1] + (ptrdiff_t)(y >> 1) * p->stride[1];
        const uint8_t* vr = (const uint8_t*)p->data[2] + (ptrdiff_t)(y >> 1) * p->stride[1];
        for (int x = 0; x < w; x += 16) {
            __m256i u = _mm256_cvtepu8_epi32(_mm_loadl_epi64((const __m128i*)(ur + x / 2)));
            __m256i v = _mm256_cvtepu8_epi32(_mm_loadl_epi64((const __m128i*)(vr + x / 2)));
            u = _mm256_sub_epi32(u, middle);
            v = _mm256_sub_epi32(v, middle);
            __m256i r = _mm256_add_epi32(offset, _mm256_mullo_epi32(v, _mm256_set1_epi32(kRv)));
            __m256i g = _mm256_add_epi32(offset, _mm256_add_epi32(_mm256_mullo_epi32(u, _mm256_set1_epi32(-kGu)),
                                                                  _mm256_mullo_epi32(v, _mm256_set1_epi32(-kGv))));
            __m256i b = _mm256_add_epi32(offset, _mm256_mullo_epi32(u, _mm256_set1_epi32(kBu)));
            for (int i = 0; i < 2; i++) {
                const uint8_t* yp = yr + i * p->stride[0] + x;
                uint8_t* o = out + ((size_t)(y + i) * w + x) * 4;
                /* Each dword holds one pair of neighbouring luma samples. */
                __m256i pair = _mm256_cvtepu16_epi32(_mm_loadu_si128((const __m128i*)yp));
                __m256i ye = _mm256_mullo_epi32(_mm256_and_si256(pair, _mm256_set1_epi32(255)), _mm256_set1_epi32(kY));
                __m256i yo = _mm256_mullo_epi32(_mm256_srli_epi32(pair, 8), _mm256_set1_epi32(kY));
                /* High words are signed channel values, ready for saturating pack. */
                __m256i re = _mm256_srli_epi32(_mm256_add_epi32(ye, r), 16);
                __m256i ro = _mm256_srli_epi32(_mm256_add_epi32(yo, r), 16);
                __m256i be = _mm256_srli_epi32(_mm256_add_epi32(ye, b), 16);
                __m256i bo = _mm256_srli_epi32(_mm256_add_epi32(yo, b), 16);
                __m256i rg = _mm256_packus_epi16(_mm256_blend_epi16(re, _mm256_add_epi32(ye, g), 0xaa),
                                                 _mm256_blend_epi16(ro, _mm256_add_epi32(yo, g), 0xaa));
                __m256i ba = _mm256_packus_epi16(_mm256_or_si256(be, alpha), _mm256_or_si256(bo, alpha));
                __m256i even = _mm256_unpacklo_epi16(rg, ba), odd = _mm256_unpackhi_epi16(rg, ba);
                __m256i lo = _mm256_unpacklo_epi32(even, odd), hi = _mm256_unpackhi_epi32(even, odd);
                _mm256_storeu_si256((__m256i*)o, _mm256_permute2x128_si256(lo, hi, 0x20));
                _mm256_storeu_si256((__m256i*)(o + 32), _mm256_permute2x128_si256(lo, hi, 0x31));
            }
        }
    }
}
#endif

/* The picture as RGBA bytes; NULL when it is larger than a movie pack's
 * (MOVIE_PACK_MAX_SIDE, MOVIE_PACK_MAX_PIXELS) or there is no memory. */
static uint8_t* toRgba(const Dav1dPicture* p) {
    int w = p->p.w, h = p->p.h, hbd = p->p.bpc > 8;
    if (w <= 0 || h <= 0 || w > MOVIE_PACK_MAX_SIDE || h > MOVIE_PACK_MAX_SIDE ||
        (uint64_t)w * (uint64_t)h > MOVIE_PACK_MAX_PIXELS) {
        return NULL;
    }
    int mono = p->p.layout == DAV1D_PIXEL_LAYOUT_I400;
    int ssx = p->p.layout == DAV1D_PIXEL_LAYOUT_I420 || p->p.layout == DAV1D_PIXEL_LAYOUT_I422;
    int ssy = p->p.layout == DAV1D_PIXEL_LAYOUT_I420;
    int full = p->seq_hdr != NULL && p->seq_hdr->color_range;
    /* identity: the planes are G, B and R, all three with the luma's offset and scale (4:0:0 has only the one: grey) */
    int rgb = !mono && p->seq_hdr != NULL && p->seq_hdr->mtrx == DAV1D_MC_IDENTITY;
    float kr, kb;
    coefficients(p, &kr, &kb);
    /* to 8-bit: Y' = (Y - y0) * ys, Cb, Cr = (C - 128) * cs (16.16 fixed point) */
    float sh = hbd ? 1.0f / (float)(1 << (p->p.bpc - 8)) : 1.0f;
    float ys = (full ? 1.0f : 255.0f / 219.0f) * sh, cs = (full ? 1.0f : 255.0f / 224.0f) * sh;
    int y0 = full ? 0 : 16 << (p->p.bpc - 8), c0 = 128 << (p->p.bpc - 8);
    int kY = (int)(ys * 65536.0f);
    int kRv = (int)(2.0f * (1.0f - kr) * cs * 65536.0f);
    int kBu = (int)(2.0f * (1.0f - kb) * cs * 65536.0f);
    int kGu = (int)(2.0f * kb * (1.0f - kb) / (1.0f - kr - kb) * cs * 65536.0f);
    int kGv = (int)(2.0f * kr * (1.0f - kr) / (1.0f - kr - kb) * cs * 65536.0f);
    uint8_t* out = malloc((size_t)w * h * 4);
    if (out == NULL) {
        return NULL;
    }
#ifdef MOVIE_AVX2
    if (ssy && !rgb && !hbd && w % 16 == 0 && h % 2 == 0 && SDL_HasAVX2()) {
        convert420(p, out, y0, kY, kRv, kBu, kGu, kGv);
        return out;
    }
#endif
    for (int y = 0; y < h; y++) {
        const uint8_t* yr = (const uint8_t*)p->data[0] + (ptrdiff_t)y * p->stride[0];
        const uint8_t* ur = mono ? NULL : (const uint8_t*)p->data[1] + (ptrdiff_t)(y >> ssy) * p->stride[1];
        const uint8_t* vr = mono ? NULL : (const uint8_t*)p->data[2] + (ptrdiff_t)(y >> ssy) * p->stride[1];
        uint8_t* o = out + (size_t)y * w * 4;
        for (int x = 0; x < w; x++) {
            int Y, U = c0, V = c0;
            if (hbd) {
                Y = ((const uint16_t*)yr)[x];
                if (!mono) {
                    U = ((const uint16_t*)ur)[x >> ssx];
                    V = ((const uint16_t*)vr)[x >> ssx];
                }
            } else {
                Y = yr[x];
                if (!mono) {
                    U = ur[x >> ssx];
                    V = vr[x >> ssx];
                }
            }
            int yy = (Y - y0) * kY, u = U - c0, v = V - c0;
            if (rgb) {
                o[0] = clamp8(((V - y0) * kY + 32768) >> 16);
                o[1] = clamp8((yy + 32768) >> 16);
                o[2] = clamp8(((U - y0) * kY + 32768) >> 16);
            } else {
                o[0] = clamp8((yy + kRv * v + 32768) >> 16);
                o[1] = clamp8((yy - kGu * u - kGv * v + 32768) >> 16);
                o[2] = clamp8((yy + kBu * u + 32768) >> 16);
            }
            o[3] = 255;
            o += 4;
        }
    }
    return out;
}

/* The kept picture, frame i's, as RGBA bytes; NULL and err when toRgba refuses it. */
static uint8_t* keptRgba(const MovieVideo* v, int i, int* w, int* h, char* err, size_t errCap) {
    uint8_t* rgba = toRgba(&v->pic);
    *w = v->pic.p.w;
    *h = v->pic.p.h;
    if (rgba == NULL) {
        snprintf(err, errCap, "frame %d: a picture of %d x %d (at most %d a side, %u pixels), or no memory", i, *w, *h,
                 MOVIE_PACK_MAX_SIDE, MOVIE_PACK_MAX_PIXELS);
    }
    return rgba;
}

uint8_t* movieVideoDecode(MovieVideo* v, int i, int* w, int* h, char* err, size_t errCap) {
    if (i < 0 || i >= v->webm.frames) {
        snprintf(err, errCap, "frame %d is not in the video", i);
        return NULL;
    }
    /* the last picture again (a video slower than the movie, or past its end),
     * or one passed on the way to a frame without a picture: the decoder stays
     * where it is */
    if (v->pic.data[0] != NULL && v->pic.m.timestamp == i) {
        return keptRgba(v, i, w, h, err, errCap);
    }
    /* out of order, or a keyframe between: start again from the keyframe before i */
    int key = i;
    while (key > 0 && !v->webm.frame[key].key) {
        key--;
    }
    if (i < v->next - v->queued || key > v->next) {
        dav1d_data_unref(&v->data);
        dav1d_flush(v->dec);
        v->next = key;
    }
    /* With a frame delay the next picture may already be in the decoder.
     * Only count that lookahead after a successful receive. On error a
     * retry of a consumed packet must start again at its keyframe. */
    v->queued = 0;
    for (int guard = 0; guard < 100000; guard++) {
        if (v->data.sz == 0 && v->next < v->webm.frames) {
            size_t n = webmRead(&v->webm, v->next, &v->buf, &v->cap);
            uint8_t* d = n > 0 ? dav1d_data_create(&v->data, n) : NULL;
            if (d == NULL) {
                snprintf(err, errCap, "frame %d cannot be read", v->next);
                return NULL;
            }
            memcpy(d, v->buf, n);
            v->data.m.timestamp = v->next;
            v->next++;
        }
        if (v->data.sz > 0) {
            int r = dav1d_send_data(v->dec, &v->data);
            if (r < 0 && r != DAV1D_ERR(EAGAIN)) {
                dav1d_data_unref(&v->data);
                snprintf(err, errCap, "frame %d: the AV1 data is damaged (%d)", v->next - 1, r);
                return NULL;
            }
        }
        Dav1dPicture pic;
        memset(&pic, 0, sizeof(pic));
        int r = dav1d_get_picture(v->dec, &pic);
        if (r == 0) {
            /* kept in the last one's place, its reference with it */
            dav1d_picture_unref(&v->pic);
            v->pic = pic;
            if (pic.m.timestamp >= i) {
                v->queued = v->next - (int)pic.m.timestamp - 1;
            }
            if (pic.m.timestamp == i) {
                return keptRgba(v, i, w, h, err, errCap);
            }
            if (pic.m.timestamp > i) {
                break; /* passed it (a frame without a picture) */
            }
        } else if (r != DAV1D_ERR(EAGAIN)) {
            snprintf(err, errCap, "frame %d: the AV1 decoder failed (%d)", i, r);
            return NULL;
        } else if (v->data.sz == 0 && v->next >= v->webm.frames) {
            break; /* the end, drained */
        }
    }
    snprintf(err, errCap, "frame %d gave no picture", i);
    return NULL;
}

#else /* no dav1d in this build */

int movieVideoAvailable(void) {
    return 0;
}

MovieVideo* movieVideoOpen(const char* path, char* err, size_t errCap) {
    snprintf(err, errCap, "%s: this build has no AV1 decoder (dav1d)", path);
    return NULL;
}

void movieVideoClose(MovieVideo* v) {
    (void)v;
}

int movieVideoFrames(const MovieVideo* v) {
    (void)v;
    return 0;
}

int64_t movieVideoTime(const MovieVideo* v, int i) {
    (void)v;
    (void)i;
    return 0;
}

int movieVideoFrameAt(const MovieVideo* v, int64_t t) {
    (void)v;
    (void)t;
    return -1;
}

uint8_t* movieVideoDecode(MovieVideo* v, int i, int* w, int* h, char* err, size_t errCap) {
    (void)v;
    (void)i;
    (void)w;
    (void)h;
    snprintf(err, errCap, "this build has no AV1 decoder (dav1d)");
    return NULL;
}

#endif
