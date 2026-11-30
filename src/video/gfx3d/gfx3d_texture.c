/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: texel fetch and texture filtering.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <math.h>
#include <stdint.h>
#include <string.h>
#include "gfx3d_internal.h"

/* The least 23-bit mantissa m with 1 + m / 2^23 at or above 2^(k / 128); none lies near a whole mantissa. */
const uint32_t gfx3d_lod_thresholds[128] = {
    0x000000,
    0x00b1ee,
    0x0164d2,
    0x0218b0,
    0x02cd87,
    0x03835a,
    0x043a29,
    0x04f1f7,
    0x05aac4,
    0x066492,
    0x071f62,
    0x07db36,
    0x08980f,
    0x0955ef,
    0x0a14d6,
    0x0ad4c7,
    0x0b95c2,
    0x0c57ca,
    0x0d1ae0,
    0x0ddf05,
    0x0ea43a,
    0x0f6a82,
    0x1031dd,
    0x10fa4d,
    0x11c3d4,
    0x128e73,
    0x135a2c,
    0x142700,
    0x14f4f0,
    0x15c3ff,
    0x16942e,
    0x17657e,
    0x1837f1,
    0x190b88,
    0x19e046,
    0x1ab62b,
    0x1b8d3a,
    0x1c6574,
    0x1d3eda,
    0x1e196f,
    0x1ef533,
    0x1fd229,
    0x20b052,
    0x218faf,
    0x227044,
    0x235210,
    0x243516,
    0x251958,
    0x25fed7,
    0x26e595,
    0x27cd94,
    0x28b6d6,
    0x29a15b,
    0x2a8d27,
    0x2b7a3a,
    0x2c6897,
    0x2d583f,
    0x2e4935,
    0x2f3b79,
    0x302f0e,
    0x3123f6,
    0x321a32,
    0x3311c5,
    0x340aaf,
    0x3504f4,
    0x360094,
    0x36fd92,
    0x37fbf0,
    0x38fbb0,
    0x39fcd3,
    0x3aff5b,
    0x3c034b,
    0x3d08a4,
    0x3e0f69,
    0x3f179a,
    0x40213b,
    0x412c4d,
    0x4238d3,
    0x4346cd,
    0x44563f,
    0x45672b,
    0x467991,
    0x478d75,
    0x48a2d9,
    0x49b9be,
    0x4ad227,
    0x4bec15,
    0x4d078c,
    0x4e248d,
    0x4f4319,
    0x506334,
    0x5184e0,
    0x52a81e,
    0x53ccf1,
    0x54f35b,
    0x561b5e,
    0x5744fd,
    0x58703a,
    0x599d16,
    0x5acb95,
    0x5bfbb8,
    0x5d2d82,
    0x5e60f5,
    0x5f9613,
    0x60ccdf,
    0x62055b,
    0x633f8a,
    0x647b6d,
    0x65b907,
    0x66f85b,
    0x68396b,
    0x697c39,
    0x6ac0c7,
    0x6c0719,
    0x6d4f31,
    0x6e9910,
    0x6fe4ba,
    0x713231,
    0x728178,
    0x73d290,
    0x75257e,
    0x767a42,
    0x77d0e0,
    0x79295a,
    0x7a83b3,
    0x7bdfee,
    0x7d3e0d,
    0x7e9e12,
};

float
gfx3d_footprint_lod(float rho)
{
    uint32_t     bits;
    int32_t      exponent;
    uint32_t     mantissa;
    unsigned int k = 0;

    if (!(rho > 0.0f))
        return -16.0f;
    memcpy(&bits, &rho, 4);
    exponent = (int32_t) (bits >> 23);
    mantissa = bits & 0x7fffff;
    if (exponent == 0) { /* below the smallest normal float: as that */
        exponent = 1;
        mantissa = 0;
    }
    for (unsigned int step = 64; step; step >>= 1)
        if (mantissa >= gfx3d_lod_thresholds[k + step])
            k += step;
    return (float) (128 * (exponent - 127) + (int32_t) k) / 256.0f;
}

typedef struct tap_t {
    uint32_t argb;
    int      keyed;
} tap_t;

static int
wrap_coord(int c, unsigned int size, gfx3d_wrap_t mode)
{
    const int n = (int) size;
    int       m;

    switch (mode) {
        case GFX3D_WRAP_CLAMP:
            return (c < 0) ? 0 : ((c >= n) ? (n - 1) : c);
        case GFX3D_WRAP_MIRROR:
            m = c & (2 * n - 1);
            return (m >= n) ? (2 * n - 1 - m) : m;
        default:
            return c & (n - 1);
    }
}

static uint32_t
texel_index(const gfx3d_texture_t *tex, unsigned int level, int u, int v)
{
    return (uint32_t) v * gfx3d_level_pitch(tex, level) + (uint32_t) u;
}

/* Address of a whole-byte texel of bpp bytes. */
static uint32_t
texel_address(const gfx3d_texture_t *tex, unsigned int level, int u, int v, unsigned int bpp)
{
    if (!tex->layout)
        return tex->level_offset[level] + texel_index(tex, level, u, v) * bpp;
    return tex->level_offset[level]
        + tex->layout((uint32_t) u, (uint32_t) v, gfx3d_level_log2(tex->log2_width, level), gfx3d_level_log2(tex->log2_height, level), bpp);
}

/* Raw texel in the texture's own format; coordinates already wrapped. */
static uint32_t
fetch_raw(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, unsigned int level, int u, int v)
{
    unsigned int bpp;
    uint32_t     index;
    uint32_t     raw;

    if (tex->format == GFX3D_FMT_CI4) {
        index = texel_index(tex, level, u, v);
        raw   = gfx3d_read_mem(mem, tex->level_offset[level] + (index >> 1), 1);
        return (index & 1) ? (raw >> 4) : (raw & 0xf);
    }
    bpp = gfx3d_bytes_per_pixel(tex->format);
    raw = gfx3d_read_mem(mem, texel_address(tex, level, u, v, bpp), bpp);
    if (tex->format == GFX3D_FMT_CI8)
        return tex->index_base | ((raw >> tex->index_shift) & tex->index_mask);
    return raw;
}

static inline int
clamp8(int v)
{
    return (v < 0) ? 0 : ((v > 255) ? 255 : v);
}

/* ITU-R BT.601: Y 16-235, U and V 16-240 about 128. */
static uint32_t
yuv_to_argb(uint32_t a, int y, int u, int v)
{
    const int c = 298 * (y - 16) + 128;
    const int d = u - 128;
    const int e = v - 128;

    return (a << 24) | ((uint32_t) clamp8((c + 409 * e) >> 8) << 16) | ((uint32_t) clamp8((c - 100 * d - 208 * e) >> 8) << 8)
        | (uint32_t) clamp8((c + 516 * d) >> 8);
}

/* The 4:2:2 pair of texels holding texel u, the even one in 15:0. */
static uint32_t
pair_422(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, unsigned int level, int u, int v)
{
    return gfx3d_read_mem(mem, texel_address(tex, level, u & ~1, v, 2), 2)
        | (gfx3d_read_mem(mem, texel_address(tex, level, u | 1, v, 2), 2) << 16);
}

/* U in 7:0 and V in 15:8, unsigned. */
static uint32_t
chroma_422(const gfx3d_texture_t *tex, uint32_t pair)
{
    const unsigned int at = (tex->format == GFX3D_FMT_YUYV) ? 8 : 0;

    return (((pair >> at) & 0xff) | (((pair >> (at + 16)) & 0xff) << 8)) ^ (tex->signed_chroma ? 0x8080 : 0);
}

/* A 4:2:2 texel: an odd one takes the mean of its pair's chroma and that of the pair holding u_next. */
static uint32_t
texel_422(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, unsigned int level, int u, int u_next, int v)
{
    const uint32_t pair = pair_422(mem, tex, level, u, v);
    const int      luma = (int) ((pair >> (((tex->format == GFX3D_FMT_YUYV) ? 0 : 8) + 16 * (u & 1))) & 0xff);
    uint32_t       uv   = chroma_422(tex, pair);
    uint32_t       next;

    if (u & 1) {
        next = chroma_422(tex, pair_422(mem, tex, level, u_next, v));
        uv   = (((uv & 0xff) + (next & 0xff)) >> 1) | ((((uv >> 8) + (next >> 8)) >> 1) << 8);
    }
    return yuv_to_argb(0xff, luma, (int) (uv & 0xff), (int) (uv >> 8));
}

/* The bits of an unpacked texel that come from the stored channels; the rest repeat their high bits. A one-bit
   alpha stays 0 or FFh. */
static uint32_t
expanded_bits(gfx3d_format_t format)
{
    switch (format) {
        case GFX3D_FMT_RGB332:
            return 0xffe0e0c0;
        case GFX3D_FMT_ARGB1555:
        case GFX3D_FMT_XRGB1555:
            return 0xfff8f8f8;
        case GFX3D_FMT_RGB565:
            return 0xfff8fcf8;
        case GFX3D_FMT_ARGB4444:
            return 0xf0f0f0f0;
        default:
            return 0xffffffff;
    }
}

uint32_t
gfx3d_texel_mask(const gfx3d_texture_t *tex)
{
    return tex->zero_extend ? expanded_bits(tex->format) : 0xffffffff;
}

uint32_t
gfx3d_decode_texel(const gfx3d_texture_t *tex, uint32_t raw)
{
    uint32_t uv;

    if (tex->format != GFX3D_FMT_AYUV8888)
        return gfx3d_unpack_color(tex->format, raw, tex->palette) & gfx3d_texel_mask(tex);
    uv = (raw & 0xffff) ^ (tex->signed_chroma ? 0x8080 : 0);
    return yuv_to_argb(raw >> 24, (int) ((raw >> 16) & 0xff), (int) (uv >> 8), (int) (uv & 0xff));
}

static uint32_t
texel_argb(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, unsigned int level, int u, int u_next, int v,
           uint32_t raw)
{
    if ((tex->format == GFX3D_FMT_YUYV) || (tex->format == GFX3D_FMT_UYVY))
        return texel_422(mem, tex, level, u, u_next, v);
    return gfx3d_decode_texel(tex, raw);
}

static inline uint32_t
lerp8(uint32_t a, uint32_t b, uint32_t f /* 0-256 */)
{
    return (a * (256 - f) + b * f) >> 8;
}

static uint32_t
lerp_argb(uint32_t a, uint32_t b, uint32_t f)
{
    uint32_t out = 0;

    for (unsigned int sh = 0; sh < 32; sh += 8)
        out |= lerp8((a >> sh) & 0xff, (b >> sh) & 0xff, f) << sh;
    return out;
}

/* The four texels weighed in one sum by fractions of bits bits. */
static uint32_t
weigh_argb(const uint32_t texel[4], uint32_t fx, uint32_t fy, unsigned int bits)
{
    const uint32_t one  = 1u << bits;
    const uint32_t w[4] = { (one - fx) * (one - fy), fx * (one - fy), (one - fx) * fy, fx * fy };
    uint32_t       out  = 0;

    for (unsigned int sh = 0; sh < 32; sh += 8) {
        uint32_t sum = 0;

        for (int i = 0; i < 4; i++)
            sum += ((texel[i] >> sh) & 0xff) * w[i];
        out |= (sum >> (2 * bits)) << sh;
    }
    return out;
}

static tap_t
fetch_wrapped(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, unsigned int level, int u, int v)
{
    const unsigned int w     = gfx3d_wrap_size(tex->log2_width, tex->clamp_width, level, tex->wrap_s);
    const unsigned int h     = gfx3d_wrap_size(tex->log2_height, tex->clamp_height, level, tex->wrap_t);
    const int          x     = wrap_coord(u, w, tex->wrap_s);
    const int          y     = wrap_coord(v, h, tex->wrap_t);
    const uint32_t     raw   = fetch_raw(mem, tex, level, x, y);
    const uint32_t     color = texel_argb(mem, tex, level, x, wrap_coord(x + 1, w, tex->wrap_s), y, raw);
    const int          index = (tex->format == GFX3D_FMT_CI4) || (tex->format == GFX3D_FMT_CI8);
    tap_t              tap;

    tap.keyed = gfx3d_compare(tex->key_func, (index ? raw : (color & 0xffffff)) & tex->key_mask, tex->key & tex->key_mask);
    tap.argb  = tap.keyed ? 0 : color;
    return tap;
}

/* floor(c) as a texel coordinate: NaN is texel 0, and a far one is held at GFX3D_TEXEL_LIMIT. */
static int
texel_floor(float c)
{
    if (c >= (float) GFX3D_TEXEL_LIMIT)
        return GFX3D_TEXEL_LIMIT;
    if (c > -(float) GFX3D_TEXEL_LIMIT)
        return (int) floorf(c);
    return (c < 0.0f) ? -GFX3D_TEXEL_LIMIT : 0;
}

/* The fraction of a texel c lies beyond texel u, in units of 1 / one; 0 where texel_floor held it. */
static uint32_t
texel_fraction(float c, int u, float one)
{
    const float d = c - (float) u;

    return ((d > 0.0f) && (d < 1.0f)) ? (uint32_t) (d * one) : 0;
}

static uint32_t
sample_level(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, unsigned int level, float s, float t,
             gfx3d_filter_t filter, int *keyed)
{
    const float fu = s * (float) (1u << gfx3d_level_log2(tex->log2_width, level));
    const float fv = t * (float) (1u << gfx3d_level_log2(tex->log2_height, level));
    float       uu;
    float       vv;
    int         u0;
    int         v0;
    uint32_t    fx;
    uint32_t    fy;
    tap_t       t00;
    tap_t       t10;
    tap_t       t01;
    tap_t       t11;

    if (filter == GFX3D_FILTER_DISCARD) {
        *keyed = 1;
        return 0;
    }
    if (filter == GFX3D_FILTER_NEAREST) {
        t00    = fetch_wrapped(mem, tex, level, texel_floor(fu), texel_floor(fv));
        *keyed = t00.keyed;
        return t00.argb;
    }

    uu     = fu - 0.5f;
    vv     = fv - 0.5f;
    u0     = texel_floor(uu);
    v0     = texel_floor(vv);
    t00    = fetch_wrapped(mem, tex, level, u0, v0);
    t10    = fetch_wrapped(mem, tex, level, u0 + 1, v0);
    t01    = fetch_wrapped(mem, tex, level, u0, v0 + 1);
    t11    = fetch_wrapped(mem, tex, level, u0 + 1, v0 + 1);
    *keyed = t00.keyed && t10.keyed && t01.keyed && t11.keyed;
    if (tex->weight_bits) {
        const uint32_t texel[4] = { t00.argb, t10.argb, t01.argb, t11.argb };
        const float    one      = (float) (1u << tex->weight_bits);

        return weigh_argb(texel, texel_fraction(uu, u0, one), texel_fraction(vv, v0, one), tex->weight_bits);
    }
    fx = texel_fraction(uu, u0, 256.0f);
    fy = texel_fraction(vv, v0, 256.0f);
    return lerp_argb(lerp_argb(t00.argb, t10.argb, fx), lerp_argb(t01.argb, t11.argb, fx), fy);
}

static inline unsigned int
last_level(const gfx3d_texture_t *tex)
{
    return tex->levels ? (tex->levels - 1) : 0;
}

/* The level that holds texels for a level of detail that selects level: it, or the next one when its parity holds
   none. */
static unsigned int
held_level(const gfx3d_texture_t *tex, unsigned int level)
{
    if (((tex->level_parity == GFX3D_PARITY_ODD) && !(level & 1)) || ((tex->level_parity == GFX3D_PARITY_EVEN) && (level & 1)))
        level++;
    return (level > last_level(tex)) ? last_level(tex) : level;
}

/* The level of detail the texture samples at for one derived from its coordinates: its own, with its bias. */
static float
biased_lod(const gfx3d_texture_t *tex, float lod)
{
    return (tex->fixed_lod ? tex->lod : lod) + tex->lod_bias;
}

/* A biased level of detail within the levels: 0 without mipmaps, at or below the base, or NaN; the last level
   beyond it. */
static float
bounded_lod(const gfx3d_texture_t *tex, float lod)
{
    const float last = (float) last_level(tex);

    if ((tex->mip_filter == GFX3D_MIP_NONE) || !(lod > 0.0f))
        return 0.0f;
    return (lod > last) ? last : lod;
}

/* The map nearest a biased level of detail, or below it for GFX3D_MIP_FLOOR. */
static unsigned int
nearest_level(const gfx3d_texture_t *tex, float lod)
{
    return held_level(tex, (unsigned int) floorf(bounded_lod(tex, lod) + ((tex->mip_filter == GFX3D_MIP_FLOOR) ? 0.0f : 0.5f)));
}

uint32_t
gfx3d_fetch_texel(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, unsigned int level, int u, int v, int *keyed)
{
    tap_t tap;

    if (level >= tex->levels)
        level = last_level(tex);
    tap = fetch_wrapped(mem, tex, level, u, v);
    if (keyed)
        *keyed = tap.keyed;
    return tap.argb;
}

void
gfx3d_texture_plan(const gfx3d_texture_t *tex, float lod, gfx3d_texture_plan_t *plan)
{
    unsigned int level;

    lod            = biased_lod(tex, lod);
    plan->filter   = (lod > 0.0f) ? tex->min_filter : tex->mag_filter;
    lod            = bounded_lod(tex, lod);
    plan->levels   = 1;
    plan->fraction = 0;
    if (lod == 0.0f)
        plan->level[0] = held_level(tex, 0);
    else if ((tex->mip_filter == GFX3D_MIP_NEAREST) || (tex->mip_filter == GFX3D_MIP_FLOOR))
        plan->level[0] = nearest_level(tex, lod);
    else {
        level          = (unsigned int) floorf(lod);
        plan->level[0] = held_level(tex, level);
        if (level < last_level(tex)) {
            plan->level[1] = held_level(tex, level + 1);
            plan->levels   = 2;
            plan->fraction = (uint32_t) ((lod - (float) level) * 256.0f);
        }
    }
    if (plan->levels == 1)
        plan->level[1] = plan->level[0];
}

uint32_t
gfx3d_sample_texture(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, float s, float t, float lod, int *keyed)
{
    gfx3d_texture_plan_t plan;
    uint32_t             c0;
    uint32_t             c1;
    int                  k0 = 0;
    int                  k1 = 0;
    int                  unused;

    if (!keyed)
        keyed = &unused;
    gfx3d_texture_plan(tex, lod, &plan);
    if (plan.levels == 1)
        return sample_level(mem, tex, plan.level[0], s, t, plan.filter, keyed);
    c0     = sample_level(mem, tex, plan.level[0], s, t, plan.filter, &k0);
    c1     = sample_level(mem, tex, plan.level[1], s, t, plan.filter, &k1);
    *keyed = k0 && k1;
    return lerp_argb(c0, c1, plan.fraction);
}

void
gfx3d_texture_detail(const gfx3d_texture_t *tex, float lod, unsigned int *level, unsigned int *fraction)
{
    float whole;

    lod       = bounded_lod(tex, biased_lod(tex, lod));
    whole     = floorf(lod);
    *level    = (unsigned int) whole;
    *fraction = (unsigned int) ((lod - whole) * 256.0f);
}

uint32_t
gfx3d_nearest_texel(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, float s, float t, float lod)
{
    int keyed = 0;

    return sample_level(mem, tex, nearest_level(tex, biased_lod(tex, lod)), s, t, GFX3D_FILTER_NEAREST, &keyed);
}
