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
#include "gfx3d_lod.h"

const uint32_t gfx3d_lod_thresholds[128] = { GFX3D_LOD_THRESHOLDS };
const uint32_t gfx3d_lod_buckets[1024]   = { GFX3D_LOD_BUCKETS };

float
gfx3d_footprint_lod(float rho)
{
    uint32_t bits;
    int32_t  exponent;
    uint32_t mantissa;
    uint32_t entry;

    if (!(rho > 0.0f))
        return -16.0f;
    memcpy(&bits, &rho, 4);
    exponent = (int32_t) (bits >> 23);
    mantissa = bits & 0x7fffff;
    if (exponent == 0) { /* below the smallest normal float: as that */
        exponent = 1;
        mantissa = 0;
    }
    entry = gfx3d_lod_buckets[mantissa >> 13];
    return (float) (128 * (exponent - 127) + (int32_t) (entry & 0xff) + ((mantissa << 8) >= (entry & ~0xffu))) / 256.0f;
}

typedef struct tap_t {
    uint32_t argb;
    int      keyed;
} tap_t;

/* The texel c wraps to, or -1 for the border. The GL wraps' coordinate is held to the map already (level_texels), so
   a tap outside it is a bilinear filter's, which reads the border. */
static int
wrap_coord(int c, unsigned int size, gfx3d_wrap_t mode)
{
    const int n = (int) size;
    int       m;

    switch (mode) {
        case GFX3D_WRAP_CLAMP:
            return (c < 0) ? 0 : ((c >= n) ? (n - 1) : c);
        case GFX3D_WRAP_BORDER:
        case GFX3D_WRAP_CLAMP_GL:
        case GFX3D_WRAP_MIRROR_ONCE_GL:
            return ((c >= 0) && (c < n)) ? c : -1;
        case GFX3D_WRAP_MIRROR:
            m = c & (2 * n - 1);
            return (m >= n) ? (2 * n - 1 - m) : m;
        case GFX3D_WRAP_MIRROR_ONCE:
            m = (c < 0) ? (-1 - c) : c;
            return (m >= n) ? (n - 1) : m;
        case GFX3D_WRAP_MIRROR_ONCE_BORDER:
            m = (c < 0) ? (-1 - c) : c;
            return (m < n) ? m : -1;
        default:
            return c & (n - 1);
    }
}

/* Whether a wrap reads border_color past the map. */
static int
wraps_to_border(gfx3d_wrap_t mode)
{
    return (mode == GFX3D_WRAP_BORDER) || (mode == GFX3D_WRAP_MIRROR_ONCE_BORDER) || gfx3d_wrap_held(mode);
}

/* The place of a level's texel (u, v) in its order. */
static uint32_t
ordered_index(const gfx3d_texture_t *tex, unsigned int level, int u, int v)
{
    return tex->order[level].u[u] ^ tex->order[level].v[v];
}

/* The places a level's order spans, of count texels or blocks. */
static uint64_t
ordered_places(const gfx3d_texture_t *tex, unsigned int level, uint64_t count)
{
    return tex->order[level].places ? tex->order[level].places : count;
}

static uint32_t
texel_index(const gfx3d_texture_t *tex, unsigned int level, int u, int v)
{
    if (tex->order)
        return ordered_index(tex, level, u, v);
    if (gfx3d_layout_morton(tex->layout))
        return gfx3d_morton_index(tex->layout, (uint32_t) u, (uint32_t) v, gfx3d_level_log2(tex->log2_width, level),
                                  gfx3d_level_log2(tex->log2_height, level));
    return (uint32_t) v * gfx3d_level_pitch(tex, level) + (uint32_t) u;
}

/* gfx3d_read_mem of a texture's bytes, which lie at their addresses xor its byte_xor. */
static inline uint32_t
texture_bytes(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, uint32_t addr, unsigned int bytes)
{
    return gfx3d_read_swapped(mem, addr, bytes, tex->byte_xor);
}

/* A level stored in tiles, as the buffer of rows of row_bytes it is. */
static gfx3d_buffer_t
tiled_level(const gfx3d_texture_t *tex, unsigned int level, uint32_t row_bytes)
{
    gfx3d_buffer_t b;

    memset(&b, 0, sizeof(b));
    b.offset           = tex->level_offset[level];
    b.pitch            = row_bytes << tex->log2_tile_height;
    b.layout           = GFX3D_LAYOUT_TILES;
    b.log2_tile_width  = tex->log2_tile_width;
    b.log2_tile_height = tex->log2_tile_height;
    return b;
}

/* Bytes a level's rows of 4-bit texels take. */
static uint32_t
ci4_row_bytes(const gfx3d_texture_t *tex, unsigned int level)
{
    return (gfx3d_level_pitch(tex, level) + 1) >> 1;
}

/* Address of a whole-byte texel of bpp bytes. */
static uint32_t
texel_address(const gfx3d_texture_t *tex, unsigned int level, int u, int v, unsigned int bpp)
{
    if (gfx3d_level_tiled(tex, level)) {
        const gfx3d_buffer_t b = tiled_level(tex, level, gfx3d_level_pitch(tex, level) * bpp);

        return gfx3d_address(&b, u, v, bpp);
    }
    return tex->level_offset[level] + texel_index(tex, level, u, v) * bpp;
}

/* A channel of 5 or 6 bits widened as S3TC widens it, by 255/31 or 255/63, rounding down. */
static uint32_t
widen_block(uint32_t c, uint32_t max)
{
    return c * 255 / max;
}

/* Texel (u, v) of a level of S3TC blocks, as ARGB8888. */
static uint32_t
block_texel(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, unsigned int level, int u, int v)
{
    const unsigned int size   = gfx3d_block_bytes(tex->format);
    const uint32_t     pitch  = (gfx3d_level_pitch(tex, level) + 3) >> 2; /* blocks a row of them */
    const uint32_t     index  = tex->order ? ordered_index(tex, level, u >> 2, v >> 2) : ((uint32_t) (v >> 2) * pitch + (uint32_t) (u >> 2));
    const uint32_t     block  = tex->level_offset[level] + index * size;
    const uint32_t     colors = block + size - 8;
    const unsigned int i      = ((unsigned int) (v & 3) << 2) | (unsigned int) (u & 3);
    const uint32_t     c0     = texture_bytes(mem, tex, colors, 2);
    const uint32_t     c1     = texture_bytes(mem, tex, colors + 2, 2);
    const uint32_t     sel    = (texture_bytes(mem, tex, colors + 4, 4) >> (2 * i)) & 3;
    const int          four   = (c0 > c1) || (tex->format != GFX3D_FMT_DXT1);
    const uint32_t     e0[3]  = { widen_block(c0 >> 11, 31), widen_block((c0 >> 5) & 63, 63), widen_block(c0 & 31, 31) };
    const uint32_t     e1[3]  = { widen_block(c1 >> 11, 31), widen_block((c1 >> 5) & 63, 63), widen_block(c1 & 31, 31) };
    uint32_t           a      = 0xff;
    uint32_t           rgb    = 0;

    if (tex->format == GFX3D_FMT_DXT3)
        a = ((texture_bytes(mem, tex, block + (i >> 1), 1) >> (4 * (i & 1))) & 15) * 0x11;
    else if (tex->format == GFX3D_FMT_DXT5) {
        const uint32_t a0   = texture_bytes(mem, tex, block, 1);
        const uint32_t a1   = texture_bytes(mem, tex, block + 1, 1);
        const uint32_t code = (texture_bytes(mem, tex, block + 2 + (3 * i) / 8, 2) >> ((3 * i) & 7)) & 7;

        if (code < 2)
            a = code ? a1 : a0;
        else if (a0 > a1)
            a = ((8 - code) * a0 + (code - 1) * a1) / 7;
        else if (code >= 6)
            a = (code == 6) ? 0 : 255;
        else
            a = ((6 - code) * a0 + (code - 1) * a1) / 5;
    }
    if ((sel == 3) && !four)
        return 0; /* transparent black */
    for (unsigned int k = 0; k < 3; k++) {
        uint32_t c;

        if (sel < 2)
            c = sel ? e1[k] : e0[k];
        else if (!four)
            c = (e0[k] + e1[k]) >> 1;
        else
            c = (sel == 2) ? ((2 * e0[k] + e1[k]) / 3) : ((e0[k] + 2 * e1[k]) / 3);
        rgb |= c << (16 - 8 * k);
    }
    return (a << 24) | rgb;
}

/* Indices a row of a VQ8 level's 2x2 texels takes. */
static uint32_t
vq_row(const gfx3d_texture_t *tex, unsigned int level)
{
    return (gfx3d_level_pitch(tex, level) + 1) >> 1;
}

/* Texel (u, v) of a VQ8 level, the one its block of the codebook has for it, as ARGB8888. */
static uint32_t
vq_texel(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, unsigned int level, int u, int v)
{
    uint32_t index;

    if (!tex->codebook)
        return 0;
    index = tex->order ? ordered_index(tex, level, u >> 1, v >> 1) : ((uint32_t) (v >> 1) * vq_row(tex, level) + (uint32_t) (u >> 1));
    index = texture_bytes(mem, tex, tex->level_offset[level] + index, 1);
    return tex->codebook[index * 4 + (uint32_t) (v & 1) * 2 + (uint32_t) (u & 1)];
}

/* Raw texel in the texture's own format, or a compressed one's ARGB8888; coordinates already wrapped. */
static uint32_t
fetch_raw(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, unsigned int level, int u, int v)
{
    unsigned int bpp;
    uint32_t     index;
    uint32_t     raw;

    if (gfx3d_block_bytes(tex->format))
        return block_texel(mem, tex, level, u, v);
    if (tex->format == GFX3D_FMT_VQ8)
        return vq_texel(mem, tex, level, u, v);

    if ((tex->format == GFX3D_FMT_CI4) && gfx3d_level_tiled(tex, level)) {
        const gfx3d_buffer_t b = tiled_level(tex, level, ci4_row_bytes(tex, level));

        raw = texture_bytes(mem, tex, gfx3d_address(&b, u >> 1, v, 1), 1);
        return (u & 1) ? (raw >> 4) : (raw & 0xf);
    }
    if (tex->format == GFX3D_FMT_CI4) {
        index = texel_index(tex, level, u, v);
        raw   = texture_bytes(mem, tex, tex->level_offset[level] + (index >> 1), 1);
        return (index & 1) ? (raw >> 4) : (raw & 0xf);
    }
    bpp = gfx3d_bytes_per_pixel(tex->format);
    raw = texture_bytes(mem, tex, texel_address(tex, level, u, v, bpp), bpp);
    if (tex->format == GFX3D_FMT_CI8)
        return tex->index_base | ((raw >> tex->index_shift) & tex->index_mask);
    return raw;
}

/* The 4:2:2 pair of texels holding texel u, the even one in 15:0. */
static uint32_t
pair_422(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, unsigned int level, int u, int v)
{
    return texture_bytes(mem, tex, texel_address(tex, level, u & ~1, v, 2), 2)
        | (texture_bytes(mem, tex, texel_address(tex, level, u | 1, v, 2), 2) << 16);
}

/* U in 7:0 and V in 15:8, unsigned. */
static uint32_t
chroma_422(const gfx3d_texture_t *tex, uint32_t pair)
{
    return gfx3d_pair_chroma(tex->format, pair) ^ (tex->signed_chroma ? 0x8080 : 0);
}

/* A 4:2:2 texel: an odd one takes the mean of its pair's chroma and that of the pair holding u_next, or with
   pair_chroma its own pair's. */
static uint32_t
texel_422(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, unsigned int level, int u, int u_next, int v)
{
    const uint32_t pair = pair_422(mem, tex, level, u, v);
    const uint32_t luma = gfx3d_pair_luma(tex->format, pair, (unsigned int) u & 1);
    uint32_t       uv   = chroma_422(tex, pair);
    uint32_t       next;

    if ((u & 1) && !tex->pair_chroma) {
        next = chroma_422(tex, pair_422(mem, tex, level, u_next, v));
        uv   = (((uv & 0xff) + (next & 0xff)) >> 1) | ((((uv >> 8) + (next >> 8)) >> 1) << 8);
    }
    return gfx3d_yuv_argb(gfx3d_yuv_matrix_of(&tex->yuv), 0xff, luma, uv & 0xff, uv >> 8);
}

/* Bytes the rows of a planar YUV texture's plane k of U or V lie apart. */
static uint32_t
chroma_pitch(const gfx3d_texture_t *tex, unsigned int k)
{
    if (tex->chroma_pitch[k])
        return tex->chroma_pitch[k];
    return gfx3d_level_size(tex->log2_width, gfx3d_texture_chroma_log2(tex, 0));
}

/* A planar YUV texel, luma its Y: U and V of the texels it lies in, from their planes. */
static uint32_t
texel_planar(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, int u, int v, uint32_t luma)
{
    const uint32_t row = (uint32_t) v >> gfx3d_texture_chroma_log2(tex, 1);
    const uint32_t col = (uint32_t) u >> gfx3d_texture_chroma_log2(tex, 0);
    uint32_t       uv[2];

    for (unsigned int k = 0; k < 2; k++) /* U and V, unsigned */
        uv[k] = texture_bytes(mem, tex, tex->chroma_offset[k] + row * chroma_pitch(tex, k) + col, 1)
            ^ (tex->signed_chroma ? 0x80 : 0);
    return gfx3d_yuv_argb(gfx3d_yuv_matrix_of(&tex->yuv), 0xff, luma & 0xff, uv[0], uv[1]);
}

/* gfx3d_level_bytes of the texels as the format stores them, a planar YUV texture's Y alone. */
static void
stored_bytes(const gfx3d_texture_t *tex, unsigned int level, uint64_t *begin, uint64_t *end)
{
    const int      ci4   = tex->format == GFX3D_FMT_CI4;
    const uint64_t w     = gfx3d_level_size(tex->log2_width, level);
    const uint64_t h     = gfx3d_level_size(tex->log2_height, level);
    const uint64_t bpp   = ci4 ? 1 : gfx3d_bytes_per_pixel(tex->format);
    const uint64_t pitch = gfx3d_level_pitch(tex, level);
    uint64_t       last;

    *begin = tex->level_offset[level];
    if (tex->format == GFX3D_FMT_VQ8) {
        const uint64_t cols = (w + 1) >> 1;
        const uint64_t rows = (h + 1) >> 1;

        *end = *begin + (tex->order ? ordered_places(tex, level, cols * rows) : ((rows - 1) * vq_row(tex, level) + cols));
        return;
    }
    if (gfx3d_block_bytes(tex->format)) { /* whole rows of whole blocks */
        const uint64_t rows = (h + 3) >> 2;

        *end = *begin
            + (tex->order ? ordered_places(tex, level, rows * ((w + 3) >> 2)) : (rows * ((pitch + 3) >> 2)))
                * gfx3d_block_bytes(tex->format);
        return;
    }
    if (gfx3d_level_tiled(tex, level)) {
        const uint64_t row   = ci4 ? ci4_row_bytes(tex, level) : (pitch * bpp);
        const uint64_t bands = (h + (1u << tex->log2_tile_height) - 1) >> tex->log2_tile_height;

        *end = *begin + bands * (row << tex->log2_tile_height);
        return;
    }
    if (tex->order)
        last = ordered_places(tex, level, w * h) - 1;
    else if (gfx3d_layout_morton(tex->layout)) /* the last texel's index is the largest */
        last = gfx3d_morton_index(tex->layout, (uint32_t) w - 1, (uint32_t) h - 1, gfx3d_level_log2(tex->log2_width, level),
                                  gfx3d_level_log2(tex->log2_height, level));
    else
        last = (h - 1) * pitch + (w - 1);
    *end = *begin + (ci4 ? ((last >> 1) + 1) : ((last + 1) * bpp));
}

void
gfx3d_cube_face(const gfx3d_texture_t *tex, unsigned int f, gfx3d_texture_t *face)
{
    *face      = *tex;
    face->cube = 0;
    for (unsigned int l = 0; l < GFX3D_MAX_LEVELS; l++)
        face->level_offset[l] += tex->face_offset[f];
    if (!tex->face_sizes)
        return;
    face->log2_width     = tex->face_log2_width[f];
    face->log2_height    = tex->face_log2_height[f];
    face->levels         = 1;
    face->level_pitch[0] = 0;
    face->clamp_width    = 0;
    face->clamp_height   = 0;
    if (tex->face_order[f]) {
        face->order        = tex->face_order[f];
        face->tiled_levels = 0;
    }
}

/* A cube map level's bytes over its faces, each as gfx3d_cube_face places it. */
static void
cube_bytes(const gfx3d_texture_t *tex, unsigned int level, uint64_t *begin, uint64_t *end)
{
    gfx3d_texture_t face;
    uint64_t        lo = UINT64_MAX;
    uint64_t        hi = 0;

    for (unsigned int f = 0; f < GFX3D_CUBE_FACES; f++) {
        uint64_t at;
        uint64_t past;

        gfx3d_cube_face(tex, f, &face);
        stored_bytes(&face, level, &at, &past);
        lo = (at < lo) ? at : lo;
        hi = (past > hi) ? past : hi;
    }
    *begin = lo;
    *end   = hi;
}

void
gfx3d_level_bytes(const gfx3d_texture_t *tex, unsigned int level, uint64_t *begin, uint64_t *end)
{
    if (tex->cube)
        cube_bytes(tex, level, begin, end);
    else
        stored_bytes(tex, level, begin, end);
    for (unsigned int k = 0; gfx3d_format_planar(tex->format) && (k < 2); k++) { /* and from the first plane's first byte to the last's last */
        const uint64_t cols = ((gfx3d_level_size(tex->log2_width, level) - 1) >> gfx3d_texture_chroma_log2(tex, 0)) + 1;
        const uint64_t rows = ((gfx3d_level_size(tex->log2_height, level) - 1) >> gfx3d_texture_chroma_log2(tex, 1)) + 1;
        const uint64_t at   = tex->chroma_offset[k];
        const uint64_t past = at + (rows - 1) * chroma_pitch(tex, k) + cols;

        *begin = (at < *begin) ? at : *begin;
        *end   = (past > *end) ? past : *end;
    }
    if (tex->byte_xor) { /* whole 32-bit words, its bytes swapping within them */
        *begin &= ~(uint64_t) 3;
        *end = (*end + 3) & ~(uint64_t) 3;
    }
}

uint32_t
gfx3d_texel_mask(const gfx3d_texture_t *tex)
{
    if (!tex->zero_extend)
        return 0xffffffff;
    return gfx3d_zero_extend_mask(tex->format) | ((tex->zero_extend == GFX3D_ZERO_EXTEND_COLOR) ? 0xff000000 : 0);
}

/* The alpha a texture's texels read with over the one they store. */
static uint32_t
opaque_alpha(const gfx3d_texture_t *tex)
{
    return tex->opaque ? 0xff000000 : 0;
}

/* What a texel as stored is flipped by as it is read: the top bits of its signed channels (signed_channels). */
static uint32_t
signed_flip(const gfx3d_texture_t *tex)
{
    return tex->signed_channels ? gfx3d_signed_bits(tex->format, tex->signed_channels) : 0;
}

/* A texel as ARGB8888 as it is stored, its signed channels flipped, before opaque. */
static uint32_t
decode_stored(const gfx3d_texture_t *tex, uint32_t raw)
{
    uint32_t uv;

    if (tex->format != GFX3D_FMT_AYUV8888)
        return gfx3d_unpack_color(tex->format, raw ^ signed_flip(tex), tex->palette) & gfx3d_texel_mask(tex);
    uv = (raw & 0xffff) ^ (tex->signed_chroma ? 0x8080 : 0);
    return gfx3d_yuv_argb(gfx3d_yuv_matrix_of(&tex->yuv), raw >> 24, (raw >> 16) & 0xff, uv >> 8, uv & 0xff);
}

uint32_t
gfx3d_decode_texel(const gfx3d_texture_t *tex, uint32_t raw)
{
    return decode_stored(tex, raw) | opaque_alpha(tex);
}

/* Texel (u, v) of a level, raw its bits, as ARGB8888 as it is stored. */
static uint32_t
texel_stored(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, unsigned int level, int u, int u_next, int v,
             uint32_t raw)
{
    if ((tex->format == GFX3D_FMT_YUYV) || (tex->format == GFX3D_FMT_UYVY))
        return texel_422(mem, tex, level, u, u_next, v);
    if (gfx3d_format_planar(tex->format))
        return texel_planar(mem, tex, u, v, raw);
    return decode_stored(tex, raw);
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

/* Whether a texel's value, its palette index or its ARGB8888 as stored, matches a key of its texture. */
static int
texel_keyed(const gfx3d_texture_t *tex, uint32_t value)
{
    for (int k = 0; k < GFX3D_TEXEL_KEYS; k++)
        if (gfx3d_key_matches(&tex->key[k], value))
            return 1;
    return 0;
}

/* Texel (u, v) of a level, wrapped, as ARGB8888, and in *value what the keys compare: its palette index
   (gfx3d_texture_keys_index), or its ARGB8888 as stored. Outside the map under the border wrap both are the border
   colour, and *border is set. */
static uint32_t
read_wrapped(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, unsigned int level, int u, int v, uint32_t *value,
             int *border)
{
    const unsigned int w     = gfx3d_wrap_size(tex->log2_width, tex->clamp_width, level, tex->wrap_s);
    const unsigned int h     = gfx3d_wrap_size(tex->log2_height, tex->clamp_height, level, tex->wrap_t);
    const int          x     = wrap_coord(u, w, tex->wrap_s);
    const int          y     = wrap_coord(v, h, tex->wrap_t);
    const int          index = gfx3d_texture_keys_index(tex);
    int                x_next;
    uint32_t           raw;
    uint32_t           color;

    mem     = gfx3d_level_memory(mem, tex, level);
    *border = (x < 0) || (y < 0);
    if (*border) {
        *value = tex->border_color;
        return tex->border_color;
    }
    x_next = wrap_coord(x + 1, w, tex->wrap_s);
    raw    = fetch_raw(mem, tex, level, x, y);
    color  = texel_stored(mem, tex, level, x, (x_next < 0) ? x : x_next, y, raw); /* a 4:2:2 pair's chroma */
    *value = index ? raw : color;
    return color | opaque_alpha(tex);
}

int gfx3d_texel_fast = 1;

/* A level read by its texels' places alone: whole-byte texels, each decoded by itself, in rows or an order, not in
   tiles, unkeyed, and wrapped within the map (not to the border). */
static int
reads_alone(const gfx3d_texture_t *tex, unsigned int level)
{
    switch (tex->format) {
        case GFX3D_FMT_CI4:
        case GFX3D_FMT_VQ8:
        case GFX3D_FMT_YUYV:
        case GFX3D_FMT_UYVY:
        case GFX3D_FMT_YUV420:
        case GFX3D_FMT_YUV410:
        case GFX3D_FMT_YUV_PLANAR:
            return 0;
        default:
            break;
    }
    return gfx3d_texel_fast && !gfx3d_block_bytes(tex->format) && !gfx3d_level_tiled(tex, level) && !gfx3d_texture_keyed(tex)
        && (tex->order || !gfx3d_layout_morton(tex->layout)) && !wraps_to_border(tex->wrap_s) && !wraps_to_border(tex->wrap_t);
}

/* Such a level's place, taken once for the taps sample_level reads of it. */
typedef struct reader_t {
    const gfx3d_memory_t  *mem;
    const gfx3d_texture_t *tex;
    unsigned int           level;
    unsigned int           bpp;
    uint32_t               offset;
    uint32_t               pitch;
    unsigned int           w; /* texels wrap within, across and down */
    unsigned int           h;
    uint32_t               mask;   /* gfx3d_texel_mask's */
    uint32_t               opaque; /* opaque_alpha's */
    uint32_t               flip;   /* signed_flip's */
} reader_t;

static void
reader_of(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, unsigned int level, reader_t *r)
{
    r->mem    = gfx3d_level_memory(mem, tex, level);
    r->tex    = tex;
    r->level  = level;
    r->bpp    = gfx3d_bytes_per_pixel(tex->format);
    r->offset = tex->level_offset[level];
    r->pitch  = gfx3d_level_pitch(tex, level);
    r->w      = gfx3d_wrap_size(tex->log2_width, tex->clamp_width, level, tex->wrap_s);
    r->h      = gfx3d_wrap_size(tex->log2_height, tex->clamp_height, level, tex->wrap_t);
    r->mask   = gfx3d_texel_mask(tex);
    r->opaque = opaque_alpha(tex);
    r->flip   = signed_flip(tex);
}

/* Texel (x, y) of the level, wrapped already, as fetch_wrapped reads it. */
static tap_t
read_alone(const reader_t *r, int x, int y)
{
    const gfx3d_texture_t *tex   = r->tex;
    const uint32_t         index = tex->order ? ordered_index(tex, r->level, x, y) : ((uint32_t) y * r->pitch + (uint32_t) x);
    uint32_t               raw   = texture_bytes(r->mem, tex, r->offset + index * r->bpp, r->bpp);
    tap_t                  tap;

    if (tex->format == GFX3D_FMT_CI8)
        raw = tex->index_base | ((raw >> tex->index_shift) & tex->index_mask);
    /* decode_stored, its flip and mask taken once */
    tap.argb = ((tex->format == GFX3D_FMT_AYUV8888) ? decode_stored(tex, raw) : (gfx3d_unpack_color(tex->format, raw ^ r->flip, tex->palette) & r->mask))
        | r->opaque;
    tap.keyed = 0;
    return tap;
}

static tap_t
fetch_wrapped(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, unsigned int level, int u, int v)
{
    uint32_t value;
    int      border;
    tap_t    tap;

    tap.argb  = read_wrapped(mem, tex, level, u, v, &value, &border);
    tap.keyed = !border && !tex->key_nearest && (tex->key_rule != GFX3D_KEY_RULE_NEARER_LEVEL) && texel_keyed(tex, value);
    if (tap.keyed && (tex->key_rule == GFX3D_KEY_RULE_ZERO))
        tap.argb = 0;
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

/* A lerp of each channel by fraction 256ths, rounded. */
static uint32_t
lerp_rounded(uint32_t a, uint32_t b, uint32_t fraction)
{
    const uint32_t rb = ((a & 0x00ff00ff) * (256 - fraction) + (b & 0x00ff00ff) * fraction + 0x00800080) >> 8;
    const uint32_t ag = (((a >> 8) & 0x00ff00ff) * (256 - fraction) + ((b >> 8) & 0x00ff00ff) * fraction + 0x00800080) >> 8;

    return (rb & 0x00ff00ff) | ((ag & 0x00ff00ff) << 8);
}

/* The texel of a nearest coordinate of GFX3D_FILTER_RULE_CELLS, in texels. */
static int
nearest_cell(float c)
{
    const double limit = (double) GFX3D_TEXEL_LIMIT;
    int64_t      fixed;

    if (!(c >= -limit) || !(c <= limit))
        return (c > 0.0f) ? GFX3D_TEXEL_LIMIT : ((c < 0.0f) ? -GFX3D_TEXEL_LIMIT : 0);
    fixed = (int64_t) floor((double) c * 65536.0 + 0.5);
    return (int) ((fixed - ((fixed + (1 << 20) - 1) >> 20)) >> 16);
}

/* The texel to the left of a bilinear coordinate of GFX3D_FILTER_RULE_CELLS, in texels less half a texel, and in *weight
   how many 256ths the texel to the right weighs. */
static int
linear_cell(const gfx3d_texture_t *tex, float c, uint32_t *weight)
{
    const unsigned int bits  = tex->weight_bits;
    const double       limit = (double) GFX3D_TEXEL_LIMIT;
    int64_t            m;

    *weight = 0;
    if (!(c >= -limit) || !(c <= limit))
        return (c > 0.0f) ? GFX3D_TEXEL_LIMIT : ((c < 0.0f) ? -GFX3D_TEXEL_LIMIT : 0);
    if (!bits || (bits >= 8)) {
        const int u = texel_floor(c);

        *weight = texel_fraction(c, u, 256.0f);
        return u;
    }
    m       = (((int64_t) floor((double) c * (double) (4096 << bits) + 0.5) + 4095) >> 12) - 1; /* the cell below an edge */
    *weight = (uint32_t) (m & ((1 << bits) - 1)) << (8 - bits);
    return (int) (m >> bits);
}

/* s in texels of a level, on an axis of log2_size and clamp_size that wraps by wrap, moved on by the texture's texel
   offset: in GFX3D_WRAP_MIRROR_COMPLEMENT's odd repeats, -(floor(4096 s) + 1) / 4096 first; under the GL wraps held
   to 0 to the map's texels before the offset, NaN to 0, GFX3D_WRAP_MIRROR_ONCE_GL's |s| first. */
static float
level_texels(const gfx3d_texture_t *tex, float s, gfx3d_wrap_t wrap, unsigned int log2_size, uint32_t clamp_size, unsigned int level)
{
    const float r = floorf(s);
    float       c;

    if ((wrap == GFX3D_WRAP_MIRROR_COMPLEMENT) && (fabsf(r) < (float) GFX3D_TEXEL_LIMIT) && ((int32_t) r & 1))
        s = -(floorf(s * 4096.0f) + 1.0f) / 4096.0f;
    c = s * (float) gfx3d_level_size(log2_size, level);
    if (gfx3d_wrap_held(wrap)) {
        const float n = (float) gfx3d_wrap_size(log2_size, clamp_size, level, wrap);

        c = (wrap == GFX3D_WRAP_MIRROR_ONCE_GL) ? fabsf(c) : c;
        c = (c > n) ? n : ((c > 0.0f) ? c : 0.0f);
    }
    return c + tex->texel_offset;
}

/* The texel nearest a coordinate in texels, as the filter reads it: GFX3D_FILTER_RULE_CELLS takes the one of the two
   that weighs more, the lower where they weigh as much as each other. */
static int
nearest_coord(const gfx3d_texture_t *tex, float c, gfx3d_filter_t filter)
{
    uint32_t weight;
    int      u;

    if (tex->filter_rule != GFX3D_FILTER_RULE_CELLS)
        return texel_floor(c);
    if (filter != GFX3D_FILTER_LINEAR)
        return nearest_cell(c);
    u = linear_cell(tex, c - 0.5f, &weight);
    return u + (weight >= 128);
}

/* The texel nearest a coordinate c in texels on an axis of a map n texels across, as the filter reads it
   (nearest_coord); under the GL wraps GFX3D_WRAP_CLAMP's, within the map. */
static int
held_nearest(const gfx3d_texture_t *tex, float c, gfx3d_filter_t filter, gfx3d_wrap_t wrap, int n)
{
    const int u = nearest_coord(tex, c, filter);

    if (!gfx3d_wrap_held(wrap))
        return u;
    return (u < 0) ? 0 : ((u >= n) ? (n - 1) : u);
}

/* held_nearest on an axis of log2_size and clamp_size of a level. */
static int
nearest_tap(const gfx3d_texture_t *tex, float c, gfx3d_filter_t filter, gfx3d_wrap_t wrap, unsigned int log2_size,
            uint32_t clamp_size, unsigned int level)
{
    return held_nearest(tex, c, filter, wrap, (int) gfx3d_wrap_size(log2_size, clamp_size, level, wrap));
}

/* The texel a filter reads first on an axis of a map n texels across at c texels, and in *weight how much the next
   weighs, as filter_cell takes them: the nearest texel (held_nearest), or a bilinear filter's left texel from half a
   texel before c, the next weighing in 256ths, or in weight_bits' fractions unless the filter rule is
   GFX3D_FILTER_RULE_CELLS. */
static int
first_tap(const gfx3d_texture_t *tex, float c, gfx3d_filter_t filter, gfx3d_wrap_t wrap, int n, uint32_t *weight)
{
    int u;

    *weight = 0;
    if (filter == GFX3D_FILTER_NEAREST)
        return held_nearest(tex, c, filter, wrap, n);
    c -= 0.5f;
    if (tex->filter_rule == GFX3D_FILTER_RULE_CELLS)
        return linear_cell(tex, c, weight);
    u       = texel_floor(c);
    *weight = texel_fraction(c, u, tex->weight_bits ? (float) (1u << tex->weight_bits) : 256.0f);
    return u;
}

/* Whether the keys match texel (u, v) of a level, wrapped, the border colour included. */
static int
cell_keyed(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, unsigned int level, int u, int v)
{
    uint32_t value;
    int      border;

    read_wrapped(mem, tex, level, u, v, &value, &border);
    return texel_keyed(tex, value);
}

/* Whether the keys match the texel the filter reads nearest (s, t) in a level, the border colour included. */
static int
nearest_keyed(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, unsigned int level, float s, float t,
              gfx3d_filter_t filter)
{
    const float fu = level_texels(tex, s, tex->wrap_s, tex->log2_width, tex->clamp_width, level);
    const float fv = level_texels(tex, t, tex->wrap_t, tex->log2_height, tex->clamp_height, level);

    return cell_keyed(mem, tex, level, nearest_tap(tex, fu, filter, tex->wrap_s, tex->log2_width, tex->clamp_width, level),
                      nearest_tap(tex, fv, filter, tex->wrap_t, tex->log2_height, tex->clamp_height, level));
}

/* Four texels, the first, the next across, and the two below them, weighed by fx and fy as filter_cell weighs them:
   lerped in 256ths, rounded, under GFX3D_FILTER_RULE_CELLS, else in one sum by weight_bits' fractions, else lerped
   twice. */
static uint32_t
weigh_taps(const gfx3d_texture_t *tex, uint32_t t00, uint32_t t10, uint32_t t01, uint32_t t11, uint32_t fx, uint32_t fy)
{
    if (tex->filter_rule == GFX3D_FILTER_RULE_CELLS)
        return lerp_rounded(lerp_rounded(t00, t10, fx), lerp_rounded(t01, t11, fx), fy);
    if (tex->weight_bits) {
        const uint32_t texel[4] = { t00, t10, t01, t11 };

        return weigh_argb(texel, fx, fy, tex->weight_bits);
    }
    return gfx3d_lerp_argb(gfx3d_lerp_argb(t00, t10, fx), gfx3d_lerp_argb(t01, t11, fx), fy);
}

/* The texel a filter makes of a level's texels from (u0, v0): that texel for the nearest filter, else it and the three
   after it across and down, the next ones weighing fx and fy, in 256ths, or in weight_bits' fractions of their own
   unless the filter rule is GFX3D_FILTER_RULE_CELLS. */
static uint32_t
filter_cell(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, unsigned int level, gfx3d_filter_t filter, int u0, int v0,
            uint32_t fx, uint32_t fy, int *keyed)
{
    tap_t    t00;
    tap_t    t10;
    tap_t    t01;
    tap_t    t11;
    reader_t r;

    if (reads_alone(tex, level))
        reader_of(mem, tex, level, &r);
    else
        r.mem = NULL;
    if (filter == GFX3D_FILTER_NEAREST) {
        t00    = r.mem ? read_alone(&r, wrap_coord(u0, r.w, tex->wrap_s), wrap_coord(v0, r.h, tex->wrap_t))
                       : fetch_wrapped(mem, tex, level, u0, v0);
        *keyed = t00.keyed;
        return t00.argb;
    }
    if (r.mem) {
        const int x0 = wrap_coord(u0, r.w, tex->wrap_s);
        const int x1 = wrap_coord(u0 + 1, r.w, tex->wrap_s);
        const int y0 = wrap_coord(v0, r.h, tex->wrap_t);
        const int y1 = wrap_coord(v0 + 1, r.h, tex->wrap_t);

        t00 = read_alone(&r, x0, y0);
        t10 = read_alone(&r, x1, y0);
        t01 = read_alone(&r, x0, y1);
        t11 = read_alone(&r, x1, y1);
    } else {
        t00 = fetch_wrapped(mem, tex, level, u0, v0);
        t10 = fetch_wrapped(mem, tex, level, u0 + 1, v0);
        t01 = fetch_wrapped(mem, tex, level, u0, v0 + 1);
        t11 = fetch_wrapped(mem, tex, level, u0 + 1, v0 + 1);
    }
    *keyed = (tex->key_rule == GFX3D_KEY_RULE_ANY) ? (t00.keyed || t10.keyed || t01.keyed || t11.keyed)
                                                   : (t00.keyed && t10.keyed && t01.keyed && t11.keyed);
    return weigh_taps(tex, t00.argb, t10.argb, t01.argb, t11.argb, fx, fy);
}

/* Byte k of a planar YUV texture's texel (u, v) in its plane of w x h texels, wrapped: Y (0) of the level, U (1) or V
   (2) of their planes, those two unsigned; past the plane under a wrap to the border, border_color's as AYUV8888
   stores it. */
static uint32_t
plane_byte(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, unsigned int level, unsigned int k, int u, int v,
           unsigned int w, unsigned int h)
{
    const int      x    = wrap_coord(u, w, tex->wrap_s);
    const int      y    = wrap_coord(v, h, tex->wrap_t);
    const uint32_t flip = (k && tex->signed_chroma) ? 0x80 : 0;

    if ((x < 0) || (y < 0))
        return ((tex->border_color >> (16 - 8 * k)) & 0xff) ^ flip;
    if (!k)
        return fetch_raw(mem, tex, level, x, y) & 0xff;
    return texture_bytes(mem, tex, tex->chroma_offset[k - 1] + (uint32_t) y * chroma_pitch(tex, k - 1) + (uint32_t) x, 1) ^ flip;
}

/* A planar YUV texel under chroma_filtered, at (fu, fv) in texels of a level whose wraps keep to w x h: Y, U and V
   each filtered in its own plane, U and V's at (fu, fv) over the texels a byte of theirs covers on each axis in a plane
   of w and h over those, rounded up; then converted, alpha FFh. */
static uint32_t
sample_planes(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, unsigned int level, float fu, float fv,
              gfx3d_filter_t filter, unsigned int w, unsigned int h)
{
    uint32_t yuv[3];

    mem = gfx3d_level_memory(mem, tex, level);
    for (unsigned int k = 0; k < 3; k++) {
        const unsigned int sx = k ? gfx3d_texture_chroma_log2(tex, 0) : 0;
        const unsigned int sy = k ? gfx3d_texture_chroma_log2(tex, 1) : 0;
        const unsigned int pw = ((w - 1) >> sx) + 1;
        const unsigned int ph = ((h - 1) >> sy) + 1;
        uint32_t           fx;
        uint32_t           fy;
        const int          u0 = first_tap(tex, fu / (float) (1u << sx), filter, tex->wrap_s, (int) pw, &fx);
        const int          v0 = first_tap(tex, fv / (float) (1u << sy), filter, tex->wrap_t, (int) ph, &fy);

        yuv[k] = plane_byte(mem, tex, level, k, u0, v0, pw, ph);
        if (filter != GFX3D_FILTER_NEAREST)
            yuv[k] = weigh_taps(tex, yuv[k], plane_byte(mem, tex, level, k, u0 + 1, v0, pw, ph),
                                plane_byte(mem, tex, level, k, u0, v0 + 1, pw, ph),
                                plane_byte(mem, tex, level, k, u0 + 1, v0 + 1, pw, ph), fx, fy)
                & 0xff;
    }
    return gfx3d_yuv_argb(gfx3d_yuv_matrix_of(&tex->yuv), 0xff, yuv[0], yuv[1], yuv[2]);
}

static uint32_t
sample_level(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, unsigned int level, float s, float t,
             gfx3d_filter_t filter, int *keyed)
{
    const float        fu = level_texels(tex, s, tex->wrap_s, tex->log2_width, tex->clamp_width, level);
    const float        fv = level_texels(tex, t, tex->wrap_t, tex->log2_height, tex->clamp_height, level);
    const unsigned int w  = gfx3d_wrap_size(tex->log2_width, tex->clamp_width, level, tex->wrap_s);
    const unsigned int h  = gfx3d_wrap_size(tex->log2_height, tex->clamp_height, level, tex->wrap_t);
    uint32_t           fx;
    uint32_t           fy;
    int                u0;
    int                v0;

    if (filter == GFX3D_FILTER_DISCARD) {
        *keyed = 1;
        return 0;
    }
    if (tex->chroma_filtered && gfx3d_format_planar(tex->format)) {
        *keyed = 0; /* no tap is keyed */
        return sample_planes(mem, tex, level, fu, fv, filter, w, h);
    }
    u0 = first_tap(tex, fu, filter, tex->wrap_s, (int) w, &fx);
    v0 = first_tap(tex, fv, filter, tex->wrap_t, (int) h, &fy);
    return filter_cell(mem, tex, level, filter, u0, v0, fx, fy, keyed);
}

/* The level of detail the texture samples at for one derived from its coordinates: its own, with its bias, held to
   at least min_lod, a NaN to it. */
static float
biased_lod(const gfx3d_texture_t *tex, float lod)
{
    lod = (tex->fixed_lod ? tex->lod : lod) + tex->lod_bias;
    return (lod >= tex->min_lod) ? lod : tex->min_lod;
}

/* A biased level of detail within the levels: 0 without mipmaps, at or below the base, or NaN; the last level
   beyond it. */
static float
bounded_lod(const gfx3d_texture_t *tex, float lod)
{
    const float last = (float) gfx3d_last_level(tex);

    if ((tex->mip_filter == GFX3D_MIP_NONE) || !(lod > 0.0f))
        return 0.0f;
    return (lod > last) ? last : lod;
}

/* The map nearest a biased level of detail, or below it for GFX3D_MIP_FLOOR. */
static unsigned int
nearest_level(const gfx3d_texture_t *tex, float lod)
{
    return gfx3d_held_level(tex, (unsigned int) floorf(bounded_lod(tex, lod) + ((tex->mip_filter == GFX3D_MIP_FLOOR) ? 0.0f : 0.5f)));
}

uint32_t
gfx3d_fetch_texel(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, unsigned int level, int u, int v, int *keyed)
{
    tap_t tap;

    if (level >= tex->levels)
        level = gfx3d_last_level(tex);
    tap = fetch_wrapped(mem, tex, level, u, v);
    if (keyed)
        *keyed = tap.keyed;
    return tap.argb;
}

/* The weight of the second of two levels a fraction of a level apart, 0 to 255. */
static uint32_t
level_weight(const gfx3d_texture_t *tex, float fraction)
{
    uint32_t w;

    if (tex->lod_rule != GFX3D_LOD_FOOTPRINT_LINEAR)
        return (uint32_t) (fraction * 256.0f);
    w = (uint32_t) ((exp2((double) fraction) - 1.0) * 256.0);
    return (w > 255) ? 255 : w;
}

/* The plan of GFX3D_LOD_TRIANGLE_W at a biased level of detail. */
static void
triangle_w_plan(const gfx3d_texture_t *tex, float lod, gfx3d_texture_plan_t *plan)
{
    const unsigned int top  = gfx3d_last_level(tex);
    const unsigned int last = ((tex->min_filter == GFX3D_FILTER_LINEAR) && (top >= 2)) ? (top - 2) : top;
    unsigned int       level;

    plan->filter   = (lod > 0.0f) ? tex->min_filter : tex->mag_filter;
    plan->levels   = 1;
    plan->fraction = 0;
    if (!(lod > 0.0f) || (tex->mip_filter == GFX3D_MIP_NONE)) {
        plan->level[0] = plan->level[1] = gfx3d_held_level(tex, 0);
        return;
    }
    if (lod > (float) top)
        lod = (float) top;
    level = (unsigned int) ((tex->mip_filter == GFX3D_MIP_LINEAR) ? floorf(lod) : ceilf(lod));
    if (level >= last)
        level = last;
    plan->level[0] = plan->level[1] = gfx3d_held_level(tex, level);
    if ((tex->mip_filter == GFX3D_MIP_LINEAR) && (level < last)) {
        plan->level[1] = gfx3d_held_level(tex, level + 1);
        plan->levels   = 2;
        plan->fraction = (uint32_t) ((lod - (float) level) * 16.0f) * 16;
    }
}

void
gfx3d_texture_plan(const gfx3d_texture_t *tex, float lod, gfx3d_texture_plan_t *plan)
{
    unsigned int level;

    lod = biased_lod(tex, lod);
    if (tex->lod_rule == GFX3D_LOD_TRIANGLE_W) {
        triangle_w_plan(tex, lod, plan);
        return;
    }
    plan->filter   = (lod > 0.0f) ? tex->min_filter : tex->mag_filter;
    lod            = bounded_lod(tex, lod);
    plan->levels   = 1;
    plan->fraction = 0;
    if (lod == 0.0f)
        plan->level[0] = gfx3d_held_level(tex, 0);
    else if ((tex->mip_filter == GFX3D_MIP_NEAREST) || (tex->mip_filter == GFX3D_MIP_FLOOR))
        plan->level[0] = nearest_level(tex, lod);
    else {
        level          = (unsigned int) floorf(lod);
        plan->level[0] = gfx3d_held_level(tex, level);
        if (level < gfx3d_last_level(tex)) {
            plan->level[1] = gfx3d_held_level(tex, level + 1);
            plan->levels   = 2;
            plan->fraction = level_weight(tex, lod - (float) level);
        }
    }
    if (plan->levels == 1)
        plan->level[1] = plan->level[0];
}

/* The level whose nearest texel keys the pixel under key_nearest or GFX3D_KEY_RULE_NEARER_LEVEL: the first sampled, or
   the level the fraction between two lies nearer to. */
static unsigned int
keyed_level(const gfx3d_texture_t *tex, const gfx3d_texture_plan_t *plan)
{
    if (tex->key_nearest || (plan->levels < 2))
        return plan->level[0];
    return plan->level[plan->fraction >= 128];
}

/* The texel at (s, t) by a plan, keyed as the filter's taps are. */
static uint32_t
sample_planned(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, const gfx3d_texture_plan_t *plan, float s, float t,
               int *keyed)
{
    uint32_t c0;
    uint32_t c1;
    int      k0 = 0;
    int      k1 = 0;

    if (plan->levels == 1)
        return sample_level(mem, tex, plan->level[0], s, t, plan->filter, keyed);
    c0     = sample_level(mem, tex, plan->level[0], s, t, plan->filter, &k0);
    c1     = sample_level(mem, tex, plan->level[1], s, t, plan->filter, &k1);
    *keyed = (tex->key_rule == GFX3D_KEY_RULE_ANY) ? (k0 || k1) : (k0 && k1);
    return (tex->filter_rule == GFX3D_FILTER_RULE_CELLS) ? lerp_rounded(c0, c1, plan->fraction) : gfx3d_lerp_argb(c0, c1, plan->fraction);
}

uint32_t
gfx3d_sample_texture(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, float s, float t, float lod, int *keyed)
{
    gfx3d_texture_plan_t plan;
    int                  unused;

    if (!keyed)
        keyed = &unused;
    gfx3d_texture_plan(tex, lod, &plan);
    if ((tex->key_nearest || (tex->key_rule == GFX3D_KEY_RULE_NEARER_LEVEL)) && gfx3d_texture_keyed(tex)
        && nearest_keyed(mem, tex, keyed_level(tex, &plan), s, t, plan.filter)) {
        *keyed = 1;
        return 0;
    }
    return sample_planned(mem, tex, &plan, s, t, keyed);
}

/* EXT_texture_filter_anisotropic's footprint rule: N = min(ceil(Pmax / Pmin), max_aniso) along the longer, the one
   down when they are as long, at the level of detail log2(Pmax / N); a footprint of no length, or of one not a
   number or infinite, samples once. */
void
gfx3d_aniso_of(const gfx3d_texture_t *tex, const float d[2][2], const float rho[2], gfx3d_aniso_t *a)
{
    const unsigned int major = !(rho[0] > rho[1]);
    const float        hi    = rho[major];
    const float        lo    = rho[!major];
    const unsigned int most  = (tex->max_aniso > 16) ? 16 : tex->max_aniso;
    float              ratio;

    a->n = 1;
    if (!(hi > 0.0f) || !isfinite(hi) || !(lo >= 0.0f))
        return;
    ratio  = (lo > 0.0f) ? ceilf(sqrtf(hi / lo)) : (float) most;
    a->n   = (ratio < (float) most) ? (unsigned int) ratio : most;
    a->ds  = d[major][0];
    a->dt  = d[major][1];
    a->lod = gfx3d_footprint_lod(hi / (float) (a->n * a->n));
}

uint32_t
gfx3d_sample_aniso(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, float s, float t, float lod,
                   const gfx3d_aniso_t *a, float *sampled, int *keyed)
{
    gfx3d_texture_plan_t plan;
    uint32_t             sum[4] = { 0, 0, 0, 0 };
    uint32_t             out    = 0;
    int                  all    = 1;

    *sampled = lod;
    if ((a->n < 2) || !(biased_lod(tex, lod) > 0.0f)) /* one sample, or a pixel that magnifies */
        return gfx3d_sample_texture(mem, tex, s, t, lod, keyed);
    *sampled = a->lod;
    gfx3d_texture_plan(tex, a->lod, &plan);
    plan.filter = tex->min_filter;
    for (unsigned int i = 0; i < a->n; i++) {
        const float    k = ((float) i + 0.5f) / (float) a->n - 0.5f;
        int            one;
        const uint32_t c = sample_planned(mem, tex, &plan, s + k * a->ds, t + k * a->dt, &one);

        all &= one;
        for (unsigned int j = 0; j < 4; j++)
            sum[j] += (c >> (8 * j)) & 0xff;
    }
    for (unsigned int j = 0; j < 4; j++)
        out |= (sum[j] / a->n) << (8 * j);
    *keyed = all;
    return all ? 0 : out;
}

/* A lerp of each channel by fraction 255ths, rounded, as GFX3D_LOD_MAX_DERIVATIVE blends two levels. */
static uint32_t
lerp_255(uint32_t a, uint32_t b, uint32_t fraction)
{
    uint32_t out = 0;

    for (unsigned int sh = 0; sh < 32; sh += 8)
        out |= ((((a >> sh) & 0xff) * (255 - fraction) + ((b >> sh) & 0xff) * fraction + 127) / 255) << sh;
    return out;
}

static uint64_t
abs64(int64_t v)
{
    return (v < 0) ? (uint64_t) 0 - (uint64_t) v : (uint64_t) v;
}

/* A fixed-point coordinate as a texel of a level 2^shift units across: a wrapping one by its low bits, a clamped
   one held at GFX3D_TEXEL_LIMIT. */
static int
fixed_texel(int64_t c, unsigned int shift, gfx3d_wrap_t wrap)
{
    const int64_t v = c >> shift;

    if ((wrap == GFX3D_WRAP_CLAMP) || (wrap == GFX3D_WRAP_BORDER))
        return (v >= GFX3D_TEXEL_LIMIT) ? GFX3D_TEXEL_LIMIT : ((v <= -GFX3D_TEXEL_LIMIT) ? -GFX3D_TEXEL_LIMIT : (int) v);
    return (int) (v & (GFX3D_TEXEL_LIMIT - 1));
}

/* A level's texel at a span's coordinates, as sample_level samples float ones: a bilinear filter from half a texel
   before them, weighing by the 8 bits of their fraction under that. */
static uint32_t
sample_fixed_level(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, unsigned int level, const gfx3d_fixed_coord_t *c,
                   gfx3d_filter_t filter, int *keyed)
{
    const unsigned int shift = tex->span_coord_shift + level;
    const int64_t      half  = (int64_t) 1 << (shift - 1);

    if (filter == GFX3D_FILTER_DISCARD) {
        *keyed = 1;
        return 0;
    }
    if (filter == GFX3D_FILTER_NEAREST)
        return filter_cell(mem, tex, level, filter, fixed_texel(c->s, shift, tex->wrap_s), fixed_texel(c->t, shift, tex->wrap_t), 0, 0, keyed);
    return filter_cell(mem, tex, level, filter, fixed_texel(c->s - half, shift, tex->wrap_s), fixed_texel(c->t - half, shift, tex->wrap_t),
                       (uint32_t) ((c->s - half) >> (shift - 8)) & 255, (uint32_t) ((c->t - half) >> (shift - 8)) & 255, keyed);
}

/* The texel of a level nearest a span's coordinates as the filter reads them: of a bilinear filter's four, the one
   weighing most on each axis, the upper from half on. */
static int
fixed_nearest(int64_t c, unsigned int shift, gfx3d_wrap_t wrap, gfx3d_filter_t filter)
{
    const int64_t half = (int64_t) 1 << (shift - 1);

    if (filter != GFX3D_FILTER_LINEAR)
        return fixed_texel(c, shift, wrap);
    return fixed_texel(c - half, shift, wrap) + (int) (((c - half) >> (shift - 1)) & 1);
}

/* How a texture samples at a span's pixel under GFX3D_LOD_MAX_DERIVATIVE. */
typedef struct fixed_plan_t {
    gfx3d_texture_plan_t plan;     /* its fraction in 255ths */
    unsigned int         whole;    /* the level of detail's whole level, */
    uint32_t             fraction; /* its fraction, 0 to 255, */
    unsigned int         nearest;  /* and the level nearest it */
    int                  alpha;    /* GFX3D_MIP_OTHER_ALPHA's alpha; -1: the texel's own */
} fixed_plan_t;

static void
fixed_plan(const gfx3d_texture_t *tex, const gfx3d_fixed_coord_t *c, fixed_plan_t *fp)
{
    const unsigned int last  = gfx3d_last_level(tex);
    uint64_t           rho   = abs64(c->dsdx);
    uint64_t           scale = UINT64_C(1) << tex->span_coord_shift;
    unsigned int       other;

    rho = (abs64(c->dtdx) > rho) ? abs64(c->dtdx) : rho;
    rho = (abs64(c->dsdy) > rho) ? abs64(c->dsdy) : rho;
    rho = (abs64(c->dtdy) > rho) ? abs64(c->dtdy) : rho;
    memset(fp, 0, sizeof(*fp));
    fp->alpha       = -1;
    fp->plan.levels = 1;
    fp->plan.filter = (rho > scale) ? tex->min_filter : tex->mag_filter;
    if (!(rho > scale) || (tex->mip_filter == GFX3D_MIP_NONE)) {
        fp->plan.level[0] = fp->plan.level[1] = gfx3d_held_level(tex, 0);
        return;
    }
    while ((fp->whole < last) && (rho >= (scale * 2))) {
        scale *= 2;
        fp->whole++;
    }
    if ((fp->whole < last) && (rho > scale)) {
        fp->fraction = (uint32_t) (((rho - scale) * 255 + scale / 2) / scale);
        fp->fraction = (fp->fraction > 255) ? 255 : fp->fraction;
    }
    fp->nearest = fp->whole + ((fp->fraction >= 106) && (fp->whole < last));
    switch (tex->mip_filter) {
        case GFX3D_MIP_LINEAR:
            fp->plan.level[0] = fp->whole;
            if (fp->whole < last) {
                fp->plan.level[1] = fp->whole + 1;
                fp->plan.levels   = 2;
                fp->plan.fraction = fp->fraction;
            }
            break;
        case GFX3D_MIP_OTHER_ALPHA:
            other             = (fp->nearest == fp->whole) ? (fp->whole + 1) : fp->whole;
            fp->plan.level[0] = (other > last) ? last : other;
            fp->alpha         = (int) ((fp->nearest == fp->whole) ? fp->fraction : (255 - fp->fraction));
            break;
        case GFX3D_MIP_FLOOR:
            fp->plan.level[0] = fp->whole;
            break;
        default:
            fp->plan.level[0] = fp->nearest;
            break;
    }
    fp->plan.level[0] = gfx3d_held_level(tex, fp->plan.level[0]);
    fp->plan.level[1] = (fp->plan.levels == 2) ? gfx3d_held_level(tex, fp->plan.level[1]) : fp->plan.level[0];
}

uint32_t
gfx3d_sample_fixed(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, const gfx3d_fixed_coord_t *c, int *keyed,
                   uint32_t *nearest, unsigned int *level, unsigned int *fraction)
{
    fixed_plan_t fp;
    uint32_t     c0;
    uint32_t     c1;
    int          k0 = 0;
    int          k1 = 0;
    int          unused;

    fixed_plan(tex, c, &fp);
    *level    = fp.whole;
    *fraction = fp.fraction;
    if (nearest)
        *nearest = sample_fixed_level(mem, tex, fp.nearest, c, GFX3D_FILTER_NEAREST, &unused);
    if ((tex->key_nearest || (tex->key_rule == GFX3D_KEY_RULE_NEARER_LEVEL)) && gfx3d_texture_keyed(tex)) {
        const unsigned int keys  = (fp.plan.levels == 2) ? fp.nearest : fp.plan.level[0];
        const unsigned int shift = tex->span_coord_shift + keys;

        if (cell_keyed(mem, tex, keys, fixed_nearest(c->s, shift, tex->wrap_s, fp.plan.filter),
                       fixed_nearest(c->t, shift, tex->wrap_t, fp.plan.filter))) {
            *keyed = 1;
            return 0;
        }
    }
    c0 = sample_fixed_level(mem, tex, fp.plan.level[0], c, fp.plan.filter, &k0);
    if (fp.plan.levels == 2) {
        c1     = sample_fixed_level(mem, tex, fp.plan.level[1], c, fp.plan.filter, &k1);
        *keyed = (tex->key_rule == GFX3D_KEY_RULE_ANY) ? (k0 || k1) : (k0 && k1);
        return lerp_255(c0, c1, fp.plan.fraction);
    }
    *keyed = k0;
    return (fp.alpha < 0) ? c0 : ((c0 & 0x00ffffff) | ((uint32_t) fp.alpha << 24));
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

unsigned int
gfx3d_nearest_level(const gfx3d_texture_t *tex, float lod)
{
    return nearest_level(tex, biased_lod(tex, lod));
}

uint32_t
gfx3d_nearest_texel(const gfx3d_memory_t *mem, const gfx3d_texture_t *tex, float s, float t, float lod)
{
    int keyed = 0;

    return sample_level(mem, tex, gfx3d_nearest_level(tex, lod), s, t, GFX3D_FILTER_NEAREST, &keyed);
}
