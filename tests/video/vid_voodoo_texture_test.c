/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the Voodoo's texture cache and mip level layout,
 *          included as C: an entry decoded once is only taken again
 *          while everything its decode read is the same, as the SST-1
 *          decodes each texel as it samples it (spec 5.53 textureMode,
 *          5.56 nccTable); each level takes its size, a side at least
 *          a texel, as Glide lays the levels out; a download word
 *          writes only the texels of a narrow level's row.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../src/video/vid_voodoo_texture.c"

#define TEX_BYTES (4 << 20)

static int failures;

#define CHECK(cond)                                                    \
    do {                                                               \
        if (!(cond)) {                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                \
        }                                                              \
    } while (0)

/* the colour tables of formats the tests do not draw in */
rgba8_t rgb332[0x100];
rgba8_t rgb565[0x10000];
rgba8_t argb1555[0x10000];
rgba8_t argb4444[0x10000];

/* the render threads are always idle */
void
thread_set_event(UNUSED(event_t *arg))
{
}

void
thread_reset_event(UNUSED(event_t *arg))
{
}

int
thread_wait_event(UNUSED(event_t *arg), UNUSED(int timeout))
{
    return 0;
}

void
fatal(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    abort();
}

/* A Voodoo Graphics TMU with a 1x1 texture (level 8 only) at address 0 of its memory. */
static voodoo_t *
voodoo_create(void)
{
    voodoo_t *voodoo = calloc(1, sizeof(voodoo_t));

    voodoo->type           = VOODOO_1;
    voodoo->texture_size   = 2;
    voodoo->render_threads = 1;
    voodoo->tex_mem[0]     = calloc(1, TEX_BYTES);
    for (int c = 0; c < TEX_CACHE_MAX; c++) {
        voodoo->texture_cache[0][c].data = calloc(texture_offset[LOD_MAX + 2], sizeof(uint32_t));
        voodoo->texture_cache[0][c].base = -1;
    }
    voodoo->params.tLOD[0] = (8 << 2) | (8 << 8);
    return voodoo;
}

static void
set_format(voodoo_t *voodoo, int format)
{
    voodoo->params.tformat[0]     = format;
    voodoo->params.textureMode[0] = (voodoo->params.textureMode[0] & ~0xf00) | (format << 8);
    voodoo_recalc_tex12(voodoo, 0);
}

/* The one level the texture has: its lowest. */
static int
level(const voodoo_t *voodoo)
{
    return (voodoo->params.tLOD[0] >> 2) & 15;
}

/* Byte n of the level's first texel, where the layout puts it. */
static uint8_t *
texel_byte(voodoo_t *voodoo, int n)
{
    voodoo_recalc_tex12(voodoo, 0);
    return &voodoo->tex_mem[0][voodoo->params.tex_base[0][level(voodoo)] + n];
}

/* The level's first texel as the cache gives it, the render threads done with it after. */
static uint32_t
cached_texel(voodoo_t *voodoo)
{
    texture_t *tex;

    voodoo_recalc_tex12(voodoo, 0);
    voodoo_use_texture(voodoo, &voodoo->params, 0);
    tex                = &voodoo->texture_cache[0][voodoo->params.tex_entry[0]];
    tex->refcount_r[0] = tex->refcount;
    return tex->data[texture_offset[level(voodoo)]];
}

/* The level's first texel decoded with the cache emptied first. */
static uint32_t
fresh_texel(voodoo_t *voodoo)
{
    for (int c = 0; c < TEX_CACHE_MAX; c++)
        voodoo->texture_cache[0][c].base = -1;
    return cached_texel(voodoo);
}

/* After a change the cache gives the texel the change makes, not the one decoded before it. */
static void
check_follows(voodoo_t *voodoo, const char *change, uint32_t before)
{
    const uint32_t cached = cached_texel(voodoo);
    const uint32_t fresh  = fresh_texel(voodoo);

    CHECK(fresh != before); /* the change changes the texel */
    if (cached != fresh) {
        fprintf(stderr, "%s: cached %08x, decoded afresh %08x\n", change, cached, fresh);
        failures++;
    }
}

/* Y index 1 of an NCC table, its I and Q zero. */
static void
set_ncc_y1(voodoo_t *voodoo, int table, uint8_t y)
{
    voodoo->nccTable[0][table].y[0] = (uint32_t) y << 8;
    voodoo_update_ncc(voodoo, 0);
}

/* A texture in an NCC format decodes through the table as it is when drawn: rewriting it changes the texels. */
static void
test_ncc_table_rewritten(voodoo_t *voodoo)
{
    uint32_t before;

    set_format(voodoo, TEX_Y4I2Q2);
    *texel_byte(voodoo, 0) = 0x10;
    set_ncc_y1(voodoo, 0, 0x40);
    before = fresh_texel(voodoo);
    set_ncc_y1(voodoo, 0, 0x80);
    check_follows(voodoo, "NCC table rewritten", before);
}

/* textureMode's NCC select picks the other table: the texels decode through that. */
static void
test_ncc_table_selected(voodoo_t *voodoo)
{
    uint32_t before;

    set_format(voodoo, TEX_A8Y4I2Q2);
    *texel_byte(voodoo, 0) = 0x10;
    *texel_byte(voodoo, 1) = 0xff;
    set_ncc_y1(voodoo, 0, 0x40);
    set_ncc_y1(voodoo, 1, 0x80);
    voodoo->params.textureMode[0] &= ~TEXTUREMODE_NCC_SEL;
    before = fresh_texel(voodoo);
    voodoo->params.textureMode[0] |= TEXTUREMODE_NCC_SEL;
    check_follows(voodoo, "NCC table 1 selected", before);
    voodoo->params.textureMode[0] &= ~TEXTUREMODE_NCC_SEL;
}

/* A palette rotated, as palette cycling does, holds the same entries in other places: an XOR of them is the same. */
static void
test_palette_rotated(voodoo_t *voodoo)
{
    uint32_t before;
    rgba_u   first;

    set_format(voodoo, TEX_PAL8);
    *texel_byte(voodoo, 0) = 0;
    for (int c = 0; c < 256; c++)
        voodoo->palette[0][c].u = 0xff000000u | (uint32_t) c * 0x010203u;
    voodoo->palette_dirty[0] = 1;
    before                   = fresh_texel(voodoo);
    first                    = voodoo->palette[0][0];
    memmove(&voodoo->palette[0][0], &voodoo->palette[0][1], 255 * sizeof(rgba_u));
    voodoo->palette[0][255]  = first;
    voodoo->palette_dirty[0] = 1;
    check_follows(voodoo, "palette rotated", before);
}

/* The same memory read in another format decodes to other texels. */
static void
test_format_changed(voodoo_t *voodoo)
{
    uint32_t before;

    set_format(voodoo, TEX_I8);
    *texel_byte(voodoo, 0) = 0x10;
    before                 = fresh_texel(voodoo);
    set_format(voodoo, TEX_A8);
    check_follows(voodoo, "I8 read as A8", before);
}

/* With multiple base addresses (tLOD bit 24) level 1 lies at texBaseAddr1: another address there is another texture,
   texBaseAddr the same. */
static void
test_level_base_moved(voodoo_t *voodoo)
{
    uint32_t before;

    voodoo->params.tLOD[0] = LOD_TMULTIBASEADDR | (1 << 2) | (1 << 8);
    set_format(voodoo, TEX_I8);
    voodoo->params.texBaseAddr1[0] = 0x10000;
    *texel_byte(voodoo, 0)         = 0x10;
    before                         = fresh_texel(voodoo);
    voodoo->params.texBaseAddr1[0] = 0x20000;
    *texel_byte(voodoo, 0)         = 0x20;
    check_follows(voodoo, "texBaseAddr1 moved", before);
    voodoo->params.tLOD[0] = (8 << 2) | (8 << 8);
}

/* Each mip level takes its width times its height in texels, a side halved below one texel kept at one, and the next
   level starts there: an 8:1 texture ends in 4x1, 2x1 and 1x1 levels. Voodoo3's Glide 2 places its levels so (its
   level size table, decompiled), as Voodoo Graphics' and Voodoo2's do and MAME lays them out. */
static void
test_small_levels_laid_out(voodoo_t *voodoo)
{
    static const struct {
        int type;
        void (*recalc)(voodoo_t *voodoo, int tmu);
        const char *name;
    } chips[] = {
        { VOODOO_2, voodoo_recalc_tex12, "voodoo_recalc_tex12" },
        { VOODOO_3, voodoo_recalc_tex3,  "voodoo_recalc_tex3"  },
    };
    static const int formats[] = { TEX_I8, TEX_R5G6B5 };
    const int        type      = voodoo->type;

    for (int c = 0; c < (int) (sizeof(chips) / sizeof(chips[0])); c++)
        for (int aspect = 0; aspect < 4; aspect++)
            for (int wider = 0; wider < 2; wider++)
                for (int f = 0; f < 2; f++) {
                    const int bytes  = (formats[f] & 8) ? 2 : 1;
                    const int width  = wider ? 256 : 256 >> aspect;
                    const int height = wider ? 256 >> aspect : 256;

                    voodoo->type                  = chips[c].type;
                    voodoo->params.tLOD[0]        = (aspect << 21) | (wider ? LOD_S_IS_WIDER : 0) | (8 << 8);
                    voodoo->params.tformat[0]     = formats[f];
                    voodoo->params.textureMode[0] = formats[f] << 8;
                    chips[c].recalc(voodoo, 0);
                    for (int lod = 0; lod < 8; lod++) {
                        const int w    = (width >> lod) ? (width >> lod) : 1;
                        const int h    = (height >> lod) ? (height >> lod) : 1;
                        const int size = (int) (voodoo->params.tex_base[0][lod + 1] - voodoo->params.tex_base[0][lod]);

                        if (size != w * h * bytes) {
                            fprintf(stderr, "%s aspect %d%s format %x: level %d takes %d bytes, %dx%d\n",
                                    chips[c].name, aspect, wider ? " (s wider)" : "", formats[f], lod, size, w, h);
                            failures++;
                        }
                    }
                }
    voodoo->type           = type;
    voodoo->params.tLOD[0] = (8 << 2) | (8 << 8);
    set_format(voodoo, TEX_I8);
}

/* A Banshee or Voodoo3 split mip map (lod_tsplit) holds its own parity's levels of 16 bytes or more, each side kept
   at two texels, and every level under 16 bytes, of either parity, packed as unsplit after them: the one Glide 2 of
   both chips places a split level so (grTexDownloadMipMapLevelPartial and grTexTextureMemRequired, decompiled). The
   square 16-bit map's 1x1 level on the even unit lies 8 bytes, the 2x2 level's room, past the 4x4. */
static void
test_split_levels_laid_out(voodoo_t *voodoo)
{
    static const int types[]   = { VOODOO_BANSHEE, VOODOO_3 };
    static const int formats[] = { TEX_I8, TEX_R5G6B5 };
    const int        type      = voodoo->type;

    for (int c = 0; c < 2; c++)
        for (int aspect = 0; aspect < 4; aspect++)
            for (int wider = 0; wider < 2; wider++)
                for (int f = 0; f < 2; f++)
                    for (int odd = 0; odd < 2; odd++) {
                        const int bytes  = (formats[f] & 8) ? 2 : 1;
                        const int width  = wider ? 256 : 256 >> aspect;
                        const int height = wider ? 256 >> aspect : 256;
                        int       want   = 0;

                        voodoo->type           = types[c];
                        voodoo->params.tLOD[0] = (aspect << 21) | (wider ? LOD_S_IS_WIDER : 0) | (8 << 8) | LOD_SPLIT
                            | (odd ? LOD_ODD : 0);
                        voodoo->params.tformat[0]     = formats[f];
                        voodoo->params.textureMode[0] = (formats[f] << 8) | TEXTUREMODE_TRILINEAR;
                        voodoo_recalc_tex(voodoo, 0);
                        for (int level = 0; level <= 8; level++) {
                            const int w     = (width >> level) ? (width >> level) : 1;
                            const int h     = (height >> level) ? (height >> level) : 1;
                            const int small = w * h * bytes < 16;

                            if ((level & 1) == odd) {
                                for (int lod = 0; lod <= 8; lod++) {
                                    const int at = (int) (voodoo->params.tex_base[0][lod] - voodoo->params.texBaseAddr[0]);

                                    if ((voodoo->params.tex_lod[0][lod] == level) && (at != want)) {
                                        fprintf(stderr, "type %d split aspect %d%s format %x %s: level %d at %d, %d wanted\n",
                                                types[c], aspect, wider ? " (s wider)" : "", formats[f], odd ? "odd" : "even",
                                                level, at, want);
                                        failures++;
                                        break;
                                    }
                                }
                            }
                            if (small)
                                want += w * h * bytes;
                            else if ((level & 1) == odd)
                                want += (w < 2 ? 2 : w) * (h < 2 ? 2 : h) * bytes;
                        }
                    }
    voodoo->type                  = type;
    voodoo->params.tLOD[0]        = (8 << 2) | (8 << 8);
    voodoo->params.textureMode[0] = 0;
    set_format(voodoo, TEX_I8);
}

/* A split mip map's unit holds lod_odd's parity alone, and a LOD whose level it lacks reads the next level it holds
   (tLOD lod_tsplit; MAME takes the next LOD it owns), with the trilinear blend on or off: textureMode's trilinear
   bit only turns the blend (spec, textureMode). */
static void
test_split_levels_read(voodoo_t *voodoo)
{
    static const int types[] = { VOODOO_1, VOODOO_2, VOODOO_BANSHEE, VOODOO_3 };
    const int        type    = voodoo->type;

    for (int c = 0; c < (int) (sizeof(types) / sizeof(types[0])); c++)
        for (int odd = 0; odd < 2; odd++)
            for (int trilinear = 0; trilinear < 2; trilinear++) {
                voodoo->type                  = types[c];
                voodoo->params.tLOD[0]        = (8 << 8) | LOD_SPLIT | (odd ? LOD_ODD : 0);
                voodoo->params.tformat[0]     = TEX_I8;
                voodoo->params.textureMode[0] = (TEX_I8 << 8) | (trilinear ? TEXTUREMODE_TRILINEAR : 0);
                voodoo_recalc_tex(voodoo, 0);
                for (int lod = 0; lod <= 8; lod++) {
                    const int want = lod + ((lod & 1) != odd);

                    if (voodoo->params.tex_lod[0][lod] != want) {
                        fprintf(stderr, "type %d split %s%s: LOD %d reads level %d, %d wanted\n", types[c],
                                odd ? "odd" : "even", trilinear ? " trilinear" : "", lod,
                                voodoo->params.tex_lod[0][lod], want);
                        failures++;
                    }
                }
            }
    voodoo->type                  = type;
    voodoo->params.tLOD[0]        = (8 << 2) | (8 << 8);
    voodoo->params.textureMode[0] = 0;
    set_format(voodoo, TEX_I8);
}

/* A texture download word writes the texels of the row it addresses: to a level under four texels wide (8-bit) or
   two (16-bit) the upper texels' writes are inhibited (SST-1 and Voodoo2 specs, Texture Load), so the rows after it
   keep theirs. Voodoo Graphics' Glide 2 sends such a level a row a word, the texel zero-extended
   (grTexDownloadMipMapLevelPartial, decompiled). */
static void
test_narrow_rows_inhibited(voodoo_t *voodoo)
{
    static const int types[]   = { VOODOO_1, VOODOO_2 };
    static const int formats[] = { TEX_I8, TEX_R5G6B5 };
    const int        type      = voodoo->type;

    for (int c = 0; c < 2; c++)
        for (int f = 0; f < 2; f++)
            for (int lod = 6; lod <= 8; lod++) {
                const int texel = (formats[f] & 8) ? 2 : 1;
                const int row   = (256 >> lod) * texel;
                const int kept  = row < 4 ? row : 4;
                uint8_t  *at;

                voodoo->type                  = types[c];
                voodoo->params.tLOD[0]        = (6 << 2) | (8 << 8);
                voodoo->params.tformat[0]     = formats[f];
                voodoo->params.textureMode[0] = formats[f] << 8;
                voodoo_recalc_tex12(voodoo, 0);
                at = &voodoo->tex_mem[0][voodoo->params.tex_base[0][lod] + row];
                memset(at, 0x5a, 4);
                voodoo_tex_writel((uint32_t) (lod << 17) | (1 << 9), 0xa4a3a2a1, voodoo);
                for (int b = 0; b < 4; b++) {
                    const uint8_t want = (b < kept) ? (uint8_t) (0xa1 + b) : 0x5a;

                    if (at[b] != want) {
                        fprintf(stderr, "type %d format %x level %d (%d-byte rows): byte %d of row 1 is %02x, not %02x\n",
                                types[c], formats[f], lod, row, b, at[b], want);
                        failures++;
                    }
                }
            }
    voodoo->type                  = type;
    voodoo->params.tLOD[0]        = (8 << 2) | (8 << 8);
    voodoo->params.textureMode[0] = 0;
    set_format(voodoo, TEX_I8);
}

int
main(void)
{
    voodoo_t *voodoo = voodoo_create();

    test_ncc_table_rewritten(voodoo);
    test_ncc_table_selected(voodoo);
    test_palette_rotated(voodoo);
    test_format_changed(voodoo);
    test_level_base_moved(voodoo);
    test_small_levels_laid_out(voodoo);
    test_split_levels_laid_out(voodoo);
    test_split_levels_read(voodoo);
    test_narrow_rows_inhibited(voodoo);
    if (failures)
        fprintf(stderr, "%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
