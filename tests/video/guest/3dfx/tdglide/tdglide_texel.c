/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Texture formats for tdglide: the test textures, their mip levels as Glide downloads them, and the expansion of a
   stored texel to ARGB 8:8:8:8 (SST-1 spec 5.53 textureMode, the tformat table; 5.56 nccTable and the palette).
   The texels are hashes masked to the format's width, so every bit of every format is exercised. */
#include "tdglide.h"

u32
tdg_mix(u32 x)
{
    x ^= x >> 16;
    x *= 0x7feb352dUL;
    x ^= x >> 15;
    x *= 0x846ca68bUL;
    x ^= x >> 16;
    return x;
}

int
tdg_lod_size(int lod)
{
    return 256 >> lod;
}

void
tdg_level_dims(int lod, int aspect, int *w, int *h)
{
    /* GR_ASPECT_8x1 (0) is eight times wider than high, GR_ASPECT_1x1 (3) square, GR_ASPECT_1x8 (6) eight times
       higher than wide; the long side is the level's size and the short side never goes below one texel. */
    int size  = tdg_lod_size(lod);
    int shift = aspect < GR_ASPECT_1x1 ? GR_ASPECT_1x1 - aspect : aspect - GR_ASPECT_1x1;
    int small = (size >> shift) ? (size >> shift) : 1;

    *w = aspect <= GR_ASPECT_1x1 ? size : small;
    *h = aspect >= GR_ASPECT_1x1 ? size : small;
}

int
tdg_texel_bits(int format)
{
    return format >= GR_TEXFMT_16BIT ? 16 : 8;
}

u32
tdg_texel(const tdg_tmu *tmu, int lod, int u, int v)
{
    u32 mask = tdg_texel_bits(tmu->format) == 16 ? 0xffffUL : 0xffUL;
    u32 x;

    switch (tmu->pattern) {
        case TDG_TEX_SOLID:
            return tmu->solid & mask;
        case TDG_TEX_CHECKER:
            x = tdg_mix(0x100UL + (u32) ((u >> 1) + 7 * (v >> 1)) % 5);
            break;
        case TDG_TEX_LEVELS:
            x = tdg_mix(0x200UL + (u32) lod);
            break;
        case TDG_TEX_INDEX:
            x = (tdg_mix(0x600UL + (u32) u + ((u32) v << 9) + ((u32) lod << 18)) & ~0xffUL) | (u32) ((u + 16 * v) & 0xff);
            break;
        default:
            x = tdg_mix(0x300UL + (u32) u + ((u32) v << 9) + ((u32) lod << 18));
            break;
    }
    return x & mask;
}

void
tdg_ncc(int set, GuNccTable *t)
{
    /* Y a ramp; I and Q signed 9-bit offsets large enough that the sums clamp at both ends. */
    static const short iq[2][8][3] = {
        { { 40, -20, 0 }, { -60, 30, 90 }, { 120, -128, 16 }, { -200, 200, -100 },
          { -10, 70, -40 }, { 80, -80, 255 }, { -256, 0, 60 }, { 20, 110, -150 } },
        { { -30, 10, 50 }, { 90, -70, -20 }, { -128, 127, 0 }, { 255, -256, 100 },
          { 60, 60, -60 }, { -90, -10, 30 }, { 0, -200, 180 }, { 150, 40, -250 } }
    };
    int i, c;

    for (i = 0; i < 16; i++)
        t->yRGB[i] = (FxU8) (set ? 255 - i * 13 : i * 17);
    for (i = 0; i < 4; i++)
        for (c = 0; c < 3; c++) {
            t->iRGB[i][c] = iq[set][i][c];
            t->qRGB[i][c] = iq[set][4 + i][c];
        }
    /* The register words (nccTable0/1): Y 4 to a word, then I and Q as 9-bit red, green, blue. */
    for (i = 0; i < 4; i++)
        t->packed_data[i] = (FxU32) t->yRGB[i * 4] | ((FxU32) t->yRGB[i * 4 + 1] << 8)
                            | ((FxU32) t->yRGB[i * 4 + 2] << 16) | ((FxU32) t->yRGB[i * 4 + 3] << 24);
    for (i = 0; i < 4; i++) {
        t->packed_data[4 + i] = (((FxU32) t->iRGB[i][0] & 0x1ff) << 18) | (((FxU32) t->iRGB[i][1] & 0x1ff) << 9)
                                | ((FxU32) t->iRGB[i][2] & 0x1ff);
        t->packed_data[8 + i] = (((FxU32) t->qRGB[i][0] & 0x1ff) << 18) | (((FxU32) t->qRGB[i][1] & 0x1ff) << 9)
                                | ((FxU32) t->qRGB[i][2] & 0x1ff);
    }
}

void
tdg_palette(int set, GuTexPalette *p)
{
    int i;

    for (i = 0; i < 256; i++)
        p->data[i] = tdg_mix(0x400UL + 0x100UL * (u32) set + (u32) i) & 0xffffffUL;
}

static int
clamp255(int x)
{
    return x < 0 ? 0 : (x > 255 ? 255 : x);
}

/* {x[n-1:0], x[n-1:...]}: an n-bit field widened to 8 bits by repeating its top bits. */
static int
widen(u32 x, int n)
{
    int v = (int) (x & ((1UL << n) - 1));
    int out = 0, have = 0;

    while (have < 8) {
        out = (out << n) | v;
        have += n;
    }
    return out >> (have - 8);
}

static u32
yiq(const tdg_tmu *tmu, u32 t)
{
    GuNccTable n;
    int        y, i, q;

    tdg_ncc(tmu->ncc_set, &n);
    y = n.yRGB[(t >> 4) & 15];
    i = (int) ((t >> 2) & 3);
    q = (int) (t & 3);
    return TDG_ARGB(0, clamp255(y + n.iRGB[i][0] + n.qRGB[q][0]), clamp255(y + n.iRGB[i][1] + n.qRGB[q][1]),
                    clamp255(y + n.iRGB[i][2] + n.qRGB[q][2]));
}

/* The unit's palette entry: palette 0, its entries pal_from to pal_to from palette 1. */
static u32
pal(const tdg_tmu *tmu, u32 index)
{
    GuTexPalette p;
    const int    i = (int) (index & 0xff);

    tdg_palette(i >= tmu->pal_from && i <= tmu->pal_to, &p);
    return p.data[i] & 0xffffffUL;
}

u32
tdg_expand(const tdg_tmu *tmu, u32 t)
{
    switch (tmu->format) {
        case GR_TEXFMT_RGB_332:
            return TDG_ARGB(0xff, widen(t >> 5, 3), widen(t >> 2, 3), widen(t, 2));
        case GR_TEXFMT_YIQ_422:
            return 0xff000000UL | yiq(tmu, t);
        case GR_TEXFMT_ALPHA_8:
            return TDG_ARGB(t, t, t, t);
        case GR_TEXFMT_INTENSITY_8:
            return TDG_ARGB(0xff, t, t, t);
        case GR_TEXFMT_ALPHA_INTENSITY_44:
            return TDG_ARGB(widen(t >> 4, 4), widen(t, 4), widen(t, 4), widen(t, 4));
        case GR_TEXFMT_P_8:
            return 0xff000000UL | pal(tmu, t);
        case GR_TEXFMT_ARGB_8332:
            return TDG_ARGB(t >> 8, widen(t >> 5, 3), widen(t >> 2, 3), widen(t, 2));
        case GR_TEXFMT_AYIQ_8422:
            return ((t & 0xff00UL) << 16) | yiq(tmu, t & 0xff);
        case GR_TEXFMT_RGB_565:
            return TDG_ARGB(0xff, widen(t >> 11, 5), widen(t >> 5, 6), widen(t, 5));
        case GR_TEXFMT_ARGB_1555:
            return TDG_ARGB(widen(t >> 15, 1), widen(t >> 10, 5), widen(t >> 5, 5), widen(t, 5));
        case GR_TEXFMT_ARGB_4444:
            return TDG_ARGB(widen(t >> 12, 4), widen(t >> 8, 4), widen(t >> 4, 4), widen(t, 4));
        case GR_TEXFMT_ALPHA_INTENSITY_88:
            return TDG_ARGB(t >> 8, t & 0xff, t & 0xff, t & 0xff);
        case GR_TEXFMT_AP_88:
            return ((t & 0xff00UL) << 16) | pal(tmu, t);
        default:
            return 0;
    }
}

u32
tdg_level_bytes(const tdg_tmu *tmu, int lod)
{
    int w, h;

    tdg_level_dims(lod, tmu->aspect, &w, &h);
    return (u32) w * (u32) h * (u32) (tdg_texel_bits(tmu->format) / 8);
}

int
tdg_range_top(int lod)
{
    /* GR_TEXBASE_256, _128 and _64 hold a level each, GR_TEXBASE_32_TO_1 the rest */
    return lod < GR_LOD_32 ? lod : GR_LOD_32;
}

u32
tdg_tex_bytes(const tdg_tmu *tmu)
{
    u32 bytes = 0;
    int lod;

    for (lod = tmu->large_lod; lod <= tmu->small_lod; lod++)
        bytes += tdg_level_bytes(tmu, lod);
    return bytes;
}

void
tdg_tex_build(const tdg_tmu *tmu, u8 *data)
{
    int lod, u, v, w, h;
    int wide = tdg_texel_bits(tmu->format) == 16;

    for (lod = tmu->large_lod; lod <= tmu->small_lod; lod++) {
        tdg_level_dims(lod, tmu->aspect, &w, &h);
        for (v = 0; v < h; v++)
            for (u = 0; u < w; u++) {
                u32 t = tdg_texel(tmu, lod, u, v);

                *data++ = (u8) t;
                if (wide)
                    *data++ = (u8) (t >> 8);
            }
    }
}
