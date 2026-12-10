/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the NVIDIA NV10 and NV15 Celsius classes on gfx3d: the
 *          gfx3d state their methods translate to, the mipmap levels a
 *          texture samples, and translating again only when a method or
 *          a PGRAPH register changed the state.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <86box/86box.h>
#include "../../src/video/nvidia/vid_nv.h"

#define CHECK(cond, ...)                                    \
    do {                                                    \
        if (!(cond)) {                                      \
            fprintf(stderr, "%s:%d: ", __FILE__, __LINE__); \
            fprintf(stderr, __VA_ARGS__);                   \
            fputc('\n', stderr);                            \
            failures++;                                     \
        }                                                   \
    } while (0)

static int failures;

/* What the class reaches besides gfx3d and the vertex pipeline: a 64 x 64 R5G6B5 target, and the draws it makes. */
static uint32_t                 object[5];
static gfx3d_state_t            drawn;
static unsigned                 drawn_lines;       /* lines the draws carry */
static float                    drawn_ends[16][4]; /* x0, y0, x1, y1 of each */
static float                    drawn_fog;         /* the fog factor of the last draw's first vertex */
static gfx3d_vertex_t           drawn_triangle[3]; /* the last draw's first triangle */
static nv10_celsius_primitive_t drawn_primitive;   /* the last draw's primitive */
static unsigned                 draws;

void
pclog(const char *fmt, ...)
{
    (void) fmt;
}

#define STUB(type, name, args, value) \
    type name args                    \
    {                                 \
        return value;                 \
    }
void
nv_bind_dma(nv_t *d, unsigned s, unsigned slot, unsigned e, uint32_t i)
{
}
STUB(uint8_t, nv_dma_bus_readb, (const nv_t *d, uint32_t a), 0)
STUB(int, nv_dma_unaligned, (nv_t * d, uint32_t i), 0)
STUB(int, nv_pgraph_data_valid, (nv_t * d, int valid), valid)
void
nv_pgraph_error(nv_t *d, uint32_t source)
{
}
void
nv_pgraph_warning(nv_t *d, unsigned code)
{
}
void
nv_pgraph_warning_method(nv_t *d, unsigned subchannel, uint32_t data)
{
}
STUB(int, nv_dma_load, (nv_t * d, unsigned i, nv_dma_t *dma), 1)
STUB(int, nv_dma_read, (nv_t * d, const nv_dma_t *dma, uint64_t o, uint8_t *dest, unsigned size), 1)
STUB(unsigned, nv_dma_span, (nv_t * d, const nv_dma_t *dma, uint64_t o, int w, uint32_t *a), 0)
STUB(const uint8_t *, nv_dma_system_ptr, (const nv_t *d, uint32_t a, unsigned l), NULL)
STUB(int, nv_gfx3d_deferred, (const nv_t *d), 0)
STUB(uint64_t, nv_bus_master, (nv_t * d, unsigned t, uint32_t b), 0)
static uint8_t        fetched[65536];
static gfx3d_memory_t staged = { fetched, sizeof(fetched) };
STUB(uint8_t *, nv_gfx3d_texture_fetch, (nv_t * d, uint32_t size), fetched)

const gfx3d_memory_t *
nv_gfx3d_texture_staged(nv_t *d, unsigned unit, uint32_t size, uint64_t *id)
{
    (void) d;
    (void) unit;
    (void) size;
    *id = 7;
    return &staged;
}

/* The DMA texture fetch, uncached, through the stubs above. */
const gfx3d_memory_t *
nv_dma_texture(nv_t *d, unsigned unit, uint32_t instance, uint32_t offset, uint32_t bytes, uint64_t *id)
{
    nv_dma_t object;
    uint8_t *fetch = nv_gfx3d_texture_fetch(d, bytes);

    if (!fetch || !nv_dma_load(d, instance, &object) || !nv_dma_read(d, &object, offset, fetch, bytes))
        return NULL;
    return nv_gfx3d_texture_staged(d, unit, bytes, id);
}
STUB(unsigned, nv_pgraph_channel, (const nv_t *d), (d->graph.ctx_user >> 24) & 31)
STUB(int, nv_pgraph_loaded, (const nv_t *d), (d->graph.ctx_control >> 16) & 1)
STUB(uint32_t *, nv_pgraph_object, (nv_t * d, unsigned s), object)
STUB(uint32_t, nv_pgraph_valid, (const nv_t *d), 0xc)
STUB(uint32_t, nv_ramin_readl, (nv_t * d, uint32_t o), 0)
STUB(uint32_t, nv_surface_formats, (const nv_t *d), 5 << 8)
STUB(uint32_t, nv_surface_type, (const nv_t *d), 1)
/* Bound textures are at 4 KB in VRAM, or in DMA object texture_dma when it is set. */
static unsigned texture_dma;

int
nv_target_texture(nv_t *d, unsigned subchannel, unsigned unit, unsigned binding, uint32_t offset,
                  nv4_triangle_target_t *target)
{
    (void) d;
    (void) subchannel;
    (void) binding;
    (void) offset;
    target->texture_offset[unit] = 4096;
    target->texture_bytes[unit]  = 65536;
    target->texture_dma[unit]    = texture_dma;
    return 1;
}

/* A palette read: entry i is i x 01010101h, and where it was read from. */
static unsigned palette_binding;
static uint32_t palette_offset;

int
nv_target_read(nv_t *d, unsigned subchannel, unsigned binding, uint32_t offset, uint8_t *dest, unsigned bytes)
{
    (void) d;
    (void) subchannel;
    palette_binding = binding;
    palette_offset  = offset;
    for (unsigned i = 0; i < bytes; i++)
        dest[i] = (uint8_t) (i / 4);
    return 1;
}

void
nv_gfx3d_finish(const nv_t *d)
{
    (void) d;
}

void
nv_gfx3d_sync(const nv_t *d, uint32_t address, uint32_t size)
{
    (void) d;
    (void) address;
    (void) size;
}

void
nv_gfx3d_note_target(nv_t *d, const nv4_triangle_target_t *target)
{
    (void) d;
    (void) target;
}

void
nv_surface_linear(const nv_t *d, unsigned index, unsigned bytes, nv_2d_surface_t *surface)
{
    (void) d;
    (void) index;
    (void) bytes;
    memset(surface, 0, sizeof(*surface));
}

void
nv_surface_3d_format(nv_t *d, int celsius, uint32_t data)
{
    (void) d;
    (void) celsius;
    (void) data;
}

void
nv_surface_bind(nv_t *d, unsigned index, unsigned expected, unsigned alignment_mask, uint32_t instance)
{
    (void) d;
    (void) index;
    (void) expected;
    (void) alignment_mask;
    (void) instance;
}

void
nv_surface_pitch_pair(nv_t *d, unsigned low, unsigned high, int align64, uint32_t data)
{
    (void) d;
    (void) low;
    (void) high;
    (void) align64;
    (void) data;
}

void
nv_surface_offset(nv_t *d, unsigned index, uint32_t alignment_mask, uint32_t data)
{
    (void) d;
    (void) index;
    (void) alignment_mask;
    (void) data;
}

int
nv_target_surfaces(const nv_t *d, unsigned type, unsigned color_bytes, unsigned depth_bytes, const int32_t clip[4],
                   nv4_triangle_target_t *target)
{
    (void) d;
    (void) type;
    (void) depth_bytes;
    (void) clip;
    memset(target, 0, sizeof(*target));
    target->color_pitch = target->depth_pitch = 64 * color_bytes;
    target->depth_offset                      = 32768;
    target->color_format                      = 5;
    target->right = target->bottom = 64;
    return 1;
}

static unsigned begins;

int
nv_gfx3d_celsius_begin(nv_t *d, int dma)
{
    (void) d;
    (void) dma;
    begins++;
    return 0;
}

uint64_t
nv_gfx3d_celsius(nv_t *d, int batches, const gfx3d_state_t *state, const nv_gfx3d_texels_t *texels,
                 const nv10_celsius_primitive_t *primitive)
{
    (void) d;
    (void) batches;
    (void) texels;
    drawn           = *state;
    drawn_primitive = *primitive;
    drawn_fog       = primitive->count ? primitive->vertex[0][0].attr.fog : -1.0f;
    if (primitive->kind == NV10_CELSIUS_TRIANGLE && primitive->count)
        memcpy(drawn_triangle, primitive->vertex[0], sizeof(drawn_triangle));
    draws++;
    for (unsigned i = 0; primitive->kind == NV10_CELSIUS_LINE && i < primitive->count && drawn_lines < 16; i++) {
        const gfx3d_vertex_t *v       = primitive->vertex[i];
        const float           ends[4] = { v[0].x, v[0].y, v[1].x, v[1].y };
        memcpy(drawn_ends[drawn_lines++], ends, sizeof(ends));
    }
    return 0;
}

static uint32_t
float_word(float value)
{
    uint32_t word;
    memcpy(&word, &value, sizeof(word));
    return word;
}

/* The depth, stencil, alpha, blend, fog and write-mask registers, on a Z24S8 A8R8G8B8 target. */
static void
test_translate(void)
{
    nv10_celsius_raster_t raster;
    nv10_celsius_draw_t   draw;
    memset(&raster, 0, sizeof(raster));
    raster.depth_enable = raster.depth_write = 1;
    raster.depth_func                        = 0x203;
    raster.raster_enables                    = NV10_CELSIUS_STENCIL_ENABLE;
    raster.stencil[0]                        = 0x0f;
    raster.stencil[1]                        = 0x206;
    raster.stencil[2]                        = 0x80;
    raster.stencil[3]                        = 0xf0;
    raster.stencil[4]                        = 0x150a;
    raster.stencil[5]                        = 0x8507;
    raster.stencil[6]                        = 0x1e01;
    raster.alpha_enable                      = 1;
    raster.alpha_func                        = 0x204;
    raster.alpha_ref                         = 0x7f;
    raster.blend                             = NV10_CELSIUS_BLEND_ENABLE | NV10_CELSIUS_BLEND_ADD | (4u << 4) | (5u << 8);
    raster.fog_enable                        = 1;
    raster.fog_color                         = 0x00112233;
    raster.color_mask                        = 0x01000101;
    raster.specular                          = 1;
    CHECK(nv10_celsius_translate(&raster, 0xc, 24, 0, &draw), "the state draws");
    const gfx3d_state_t *st = &draw.state;
    CHECK(st->color_format == GFX3D_FMT_ARGB8888 && st->depth_bits == 24 && st->depth_shift == 8, "Z24S8");
    CHECK(st->depth_test && st->depth_write && st->depth_func == GFX3D_CMP_LESS_EQUAL, "depth");
    CHECK(st->stencil_test && st->stencil_shift == 0 && st->stencil_write_mask == 0x0f && st->stencil_func == GFX3D_CMP_GREATER_EQUAL && st->stencil_ref == 0x80 && st->stencil_mask == 0xf0, "stencil");
    CHECK(st->stencil_fail == GFX3D_STENCIL_INVERT && st->stencil_depth_fail == GFX3D_STENCIL_INCR_WRAP && st->stencil_pass == GFX3D_STENCIL_REPLACE, "stencil operations");
    CHECK(st->alpha_test && st->alpha_func == GFX3D_CMP_GREATER && st->alpha_ref == 0x7f, "alpha test");
    CHECK(st->blend && st->blend_src == GFX3D_BLEND_SRC_ALPHA && st->blend_dst == GFX3D_BLEND_INV_SRC_ALPHA, "blend");
    CHECK(st->fog && st->fog_color == 0x332211 && st->specular, "fog %06x", st->fog_color);
    CHECK(st->color_write_mask == 0xff00ffff, "A, G and B written: %08x", st->color_write_mask);
    CHECK(st->gouraud && st->perspective && !st->textures && !st->register_combine, "shading");

    raster.combiner.enabled = 1;
    CHECK(nv10_celsius_translate(&raster, 0xc, 24, 0, &draw), "with the combiners");
    CHECK(draw.state.register_combine && !draw.state.fog && !draw.state.specular,
          "the combiners make the color, fog and specular included");
    /* BLEND bits 2:0 as BLEND_EQUATION stores GL's: 0 subtract, 1 reverse subtract, 2 add, 3 min, 4 max; 5 and 6, which
       only a register write stores, Kelvin's FUNC_REVERSE_SUBTRACT_SIGNED and FUNC_ADD_SIGNED */
    static const gfx3d_blend_op_t ops[] = { GFX3D_BLEND_OP_SUBTRACT, GFX3D_BLEND_OP_REVERSE_SUBTRACT, GFX3D_BLEND_OP_ADD,
                                            GFX3D_BLEND_OP_MIN, GFX3D_BLEND_OP_MAX,
                                            GFX3D_BLEND_OP_REVERSE_SUBTRACT_SIGNED, GFX3D_BLEND_OP_ADD_SIGNED };
    for (unsigned code = 0; code < 7; code++) {
        raster.blend = (raster.blend & ~7u) | code;
        CHECK(nv10_celsius_translate(&raster, 0xc, 24, 0, &draw) && draw.state.blend_op == ops[code],
              "equation %u draws as gfx3d's %d", code, draw.state.blend_op);
    }
    raster.blend = (raster.blend & ~7u) | 7;
    CHECK(!nv10_celsius_translate(&raster, 0xc, 24, 0, &draw), "code 7, no equation, does not draw");
    raster.blend = 0;
    CHECK(nv10_celsius_translate(&raster, 5, 16, 0, &draw) && !draw.state.stencil_test && draw.state.depth_bits == 16,
          "no stencil with 16-bit depth");
}

/* OpenGL's logic op of source bit s and destination bit d, by its operation's low nibble (CLEAR 1500h to SET 150Fh). */
static unsigned
gl_logic_op(unsigned op, unsigned s, unsigned d)
{
    switch (op) {
        case 0:
            return 0; /* CLEAR */
        case 1:
            return s && d; /* AND */
        case 2:
            return s && !d; /* AND_REVERSE */
        case 3:
            return s; /* COPY */
        case 4:
            return !s && d; /* AND_INVERTED */
        case 5:
            return d; /* NOOP */
        case 6:
            return s != d; /* XOR */
        case 7:
            return s || d; /* OR */
        case 8:
            return !(s || d); /* NOR */
        case 9:
            return s == d; /* EQUIV */
        case 10:
            return !d; /* INVERT */
        case 11:
            return s || !d; /* OR_REVERSE */
        case 12:
            return !s; /* COPY_INVERTED */
        case 13:
            return !s || d; /* OR_INVERTED */
        case 14:
            return !(s && d); /* NAND */
        default:
            return 1; /* SET */
    }
}

/* NV15's BLEND bit 16 enables the logic op of [15:12], which replaces the blend as OpenGL orders them: each of the
   sixteen draws as gfx3d's raster operation of S and D alone, and COLOR_MASK still bounds the write. */
static void
test_logic_op(void)
{
    nv10_celsius_raster_t raster;
    nv10_celsius_draw_t   draw;
    memset(&raster, 0, sizeof(raster));
    raster.color_mask = 0x00010101;
    raster.dither     = 1;
    for (unsigned op = 0; op < 16; op++) {
        raster.blend = NV10_CELSIUS_BLEND_ENABLE | NV10_CELSIUS_BLEND_ADD | (4u << 4) | (5u << 8) | (1u << 16) | (op << 12);
        if (!nv10_celsius_translate(&raster, 0xc, 24, 0, &draw)) {
            CHECK(0, "logic op %X does not draw", op);
            continue;
        }
        const gfx3d_state_t *st    = &draw.state;
        unsigned             wrong = 0;
        for (unsigned s = 0; s < 2; s++)
            for (unsigned d = 0; d < 2; d++)
                for (unsigned p = 0; p < 2; p++)
                    wrong += (gfx3d_rop3(st->rop, p ? ~0u : 0, s ? ~0u : 0, d ? ~0u : 0) & 1) != gl_logic_op(op, s, d);
        CHECK(!wrong, "logic op %X draws as raster operation %02X", op, st->rop);
        CHECK(!st->blend && st->dither && st->color_write_mask == 0x00ffffff,
              "logic op %X: blend %d, dither %d, write mask %08x", op, st->blend, st->dither, st->color_write_mask);
    }
    raster.blend &= ~(1u << 16);
    CHECK(nv10_celsius_translate(&raster, 0xc, 24, 0, &draw) && draw.state.rop == GFX3D_ROP_SRCCOPY && draw.state.blend,
          "without bit 16 the blend draws and the raster operation copies: %02X", draw.state.rop);
    raster.blend = (1u << 16) | (6u << 12) | 7;
    CHECK(nv10_celsius_translate(&raster, 5, 16, 0, &draw) && draw.state.rop == 0x66 && !draw.state.blend,
          "XOR on R5G6B5 with the blend off and no equation: %02X", draw.state.rop);
}

/* The SURF_FORMATs RT_FORMAT's color codes 1-0Ah store, as the 53h/93h triangles draw them: both X1R5G5B5 layouts
   (nvSetCelsiusSurfaceFormat writes code 1 for D3DFMT_X1R5G5B5), R5G6B5, X8R8G8B8, A8R8G8B8, and X1A7R8G8B8 with its
   top byte kept; then Y8 as a byte of blue and Y16 as green and blue bytes, a pixel of one and two bytes, their zeta
   Z24S8 and Z16. COLOR_MASK enables the G and B bits. */
static void
test_target_formats(void)
{
    static const struct {
        uint32_t       format; /* SURF_FORMAT */
        gfx3d_format_t color;
        uint32_t       mask;
    } cases[] = {
        { 2,   GFX3D_FMT_XRGB1555, 0x03ff },
        { 3,   GFX3D_FMT_XRGB1555, 0x03ff },
        { 5,   GFX3D_FMT_RGB565,   0x07ff },
        { 7,   GFX3D_FMT_XRGB8888, 0xffff },
        { 9,   GFX3D_FMT_XRGB8888, 0xffff },
        { 0xa, GFX3D_FMT_XRGB8888, 0xffff },
        { 0xb, GFX3D_FMT_XRGB8888, 0xffff },
        { 0xc, GFX3D_FMT_ARGB8888, 0xffff },
        { 1,   GFX3D_FMT_B8,       0x00ff },
        { 6,   GFX3D_FMT_G8B8,     0xffff }
    };
    nv10_celsius_raster_t raster;
    nv10_celsius_draw_t   draw;
    memset(&raster, 0, sizeof(raster));
    raster.color_mask = 0x00000101;
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
        CHECK(nv10_celsius_translate(&raster, cases[i].format, 16, 0, &draw) && draw.state.color_format == cases[i].color && draw.state.color_write_mask == cases[i].mask, "SURF_FORMAT %x draws as %d, mask %08x", cases[i].format,
              draw.state.color_format, draw.state.color_write_mask);
    raster.color_mask = 0x01000000;
    CHECK(nv10_celsius_translate(&raster, 9, 24, 0, &draw) && !draw.state.color_write_mask,
          "X1A7R8G8B8 keeps its top byte: %08x", draw.state.color_write_mask);
    CHECK(!nv10_celsius_translate(&raster, 0xd, 24, 0, &draw), "Y32 does not draw");
    CHECK(nv_target_pixel_bytes(1) == 1 && nv_target_zeta_bytes(1) == 4, "Y8: %u, zeta %u", nv_target_pixel_bytes(1),
          nv_target_zeta_bytes(1));
    CHECK(nv_target_pixel_bytes(6) == 2 && nv_target_zeta_bytes(6) == 2, "Y16: %u, zeta %u", nv_target_pixel_bytes(6),
          nv_target_zeta_bytes(6));
    CHECK(nv_target_pixel_bytes(0xc) == 4 && nv_target_zeta_bytes(0xc) == 4 && nv_target_zeta_bytes(5) == 2,
          "A8R8G8B8 and R5G6B5");
}

/* A rectangular texture samples rows of its pitch, its coordinates divided by its power-of-two size. */
static void
test_rectangular(void)
{
    nv10_celsius_raster_t raster;
    nv10_celsius_draw_t   draw;
    memset(&raster, 0, sizeof(raster));
    raster.texture[0].format    = 0x11u << 7;
    raster.texture[0].size      = (100u << 16) | 30;
    raster.texture[0].control_b = 256u << 16;
    CHECK(nv10_celsius_translate(&raster, 5, 16, 1, &draw) && draw.texture_ok[0], "the texture draws");
    const gfx3d_texture_t *t = &draw.state.texture[0];
    CHECK(t->format == GFX3D_FMT_RGB565 && t->layout == GFX3D_LAYOUT_ROWS && t->level_pitch[0] == 128 && t->clamp_width == 100 && t->clamp_height == 30 && t->log2_width == 7 && t->log2_height == 5, "rows");
    CHECK(draw.texture_bytes[0] == 29 * 256 + 200 && draw.texture_size[0][0] == 128.0f && draw.texture_size[0][1] == 32.0f, "%llu bytes", (unsigned long long) draw.texture_bytes[0]);
    raster.texture[0].control_b = 100u << 16;
    nv10_celsius_translate(&raster, 5, 16, 1, &draw);
    CHECK(!draw.texture_ok[0], "a pitch short of the width does not draw");
}

/* TEX_FORMAT codes 0 L8 and 1 I8 (nouveau's nv10_3d.xml): L8 reads its byte as the colour, I8 as the alpha too,
   which the 5.32 GL ICD gives GL_ALPHA and GL_INTENSITY textures and Mesa A8 and I8 ones; 13h is I8 in rows. */
static void
test_eight_bit_formats(void)
{
    static const struct {
        unsigned       code;
        gfx3d_format_t format;
    } cases[] = {
        { 0,    GFX3D_FMT_Y8 },
        { 1,    GFX3D_FMT_I8 },
        { 0x13, GFX3D_FMT_I8 }
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        nv10_celsius_raster_t raster;
        nv10_celsius_draw_t   draw;
        memset(&raster, 0, sizeof(raster));
        raster.texture[0].format    = (cases[i].code << 7) | (2u << 16) | (2u << 20);
        raster.texture[0].size      = (4u << 16) | 4;
        raster.texture[0].control_b = 4u << 16;
        CHECK(nv10_celsius_translate(&raster, 5, 16, 1, &draw) && draw.texture_ok[0] && draw.state.texture[0].format == cases[i].format, "code %02x samples as gfx3d's %d", cases[i].code,
              draw.state.texture[0].format);
    }
}

/* The LOD bias is TEX_FILTER bits 12:0, signed, in 256ths of a level: nvTranslateLODBias (XP 29.57) sends
   round(bias x 256) & 1FFFh for Celsius, and Mesa an integer level count in bits 11:8. */
static void
test_lod_bias(void)
{
    static const struct {
        uint32_t filter;
        float    bias;
    } cases[] = {
        { 0x1f00, -1.0f         },
        { 0x0100, 1.0f          },
        { 0x0080, 0.5f          },
        { 0x1000, -16.0f        },
        { 0x0fff, 4095.0f / 256 }
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        nv10_celsius_raster_t raster;
        nv10_celsius_draw_t   draw;
        memset(&raster, 0, sizeof(raster));
        raster.texture[0].format = (5u << 7) | (2u << 16) | (2u << 20);
        raster.texture[0].filter = (1u << 24) | (1u << 28) | cases[i].filter;
        CHECK(nv10_celsius_translate(&raster, 5, 16, 1, &draw) && draw.state.texture[0].lod_bias == cases[i].bias,
              "filter %04x biases %f levels, not %f", cases[i].filter, draw.state.texture[0].lod_bias, cases[i].bias);
    }
}

/* Texture colour key: TEX_ENABLE bits 3:0 = 3 (rnndb's CULL) and TEX_COLOR_KEY the texel as stored, as
   nvSetCelsiusTextureState writes D3DRS_COLORKEYENABLE through nvCalculateColorKey. A 2x2 RGB565 texture, red texels
   keyed, drawn a texel a pixel over a blue target: the red ones leave blue, the green ones draw. */
static void
test_texture_key(void)
{
    static const uint16_t texels[] = { 0xf800, 0x07e0, 0x07e0, 0xf800 };
    static uint8_t        vram[8192];
    const gfx3d_memory_t  memory = { vram, sizeof(vram) };
    nv10_celsius_raster_t raster;
    nv10_celsius_draw_t   draw;
    for (unsigned i = 0; i < 1024; i++)
        ((uint16_t *) vram)[i] = 0x001f;
    memcpy(&vram[4096], texels, sizeof(texels));
    memset(&raster, 0, sizeof(raster));
    raster.color_mask           = 0x00010101;
    raster.texture[0].format    = (5u << 7) | (1u << 12) | (1u << 16) | (1u << 20) | (1u << 24) | (1u << 28);
    raster.texture[0].control_a = (1u << 30) | 3;
    raster.texture[0].filter    = (1u << 24) | (1u << 28);
    raster.texture[0].color_key = 0xf800;
    raster.combiner.enabled     = 1;
    raster.combiner.final[0]    = 8; /* D = texture 0 */
    CHECK(nv10_celsius_translate(&raster, 5, 16, 1, &draw) && draw.state.texture[0].key[0].func == GFX3D_CMP_EQUAL && draw.state.texture[0].key[0].key == 0xffff0000, "the key is the red texel");
    gfx3d_state_t *st      = &draw.state;
    st->color_buffer.pitch = 64;
    st->clip_right = st->clip_bottom = 32;
    st->texture[0].level_offset[0]   = 4096;
    gfx3d_vertex_t v[3];
    memset(v, 0, sizeof(v));
    const float corners[3][2] = {
        { 0, 0 },
        { 8, 0 },
        { 0, 8 }
    };
    for (unsigned k = 0; k < 3; k++) {
        v[k].x             = corners[k][0];
        v[k].y             = corners[k][1];
        v[k].attr.tex[0].s = corners[k][0] / 2;
        v[k].attr.tex[0].t = corners[k][1] / 2;
        v[k].attr.z        = 0.5f;
        v[k].attr.tex[0].w = 1.0f;
    }
    gfx3d_draw_triangle(&memory, st, &v[0], &v[1], &v[2], 0.5f);
    const uint16_t keyed = ((uint16_t *) vram)[0], drawn = ((uint16_t *) vram)[1];
    CHECK(keyed == 0x001f && drawn == 0x07e0, "the red texel left %04x, the green one drew %04x", keyed, drawn);
    raster.texture[0].control_a = 1u << 30;
    CHECK(nv10_celsius_translate(&raster, 5, 16, 1, &draw) && draw.state.texture[0].key[0].func == GFX3D_CMP_NEVER,
          "no key without bits 3:0 = 3");
}

/* TEX_FORMAT bit 2 makes a cube map, which the 5.32 GL ICD sets for GL_TEXTURE_CUBE_MAP: six faces in OpenGL's
   order, each with its stored chain at 128-byte alignment (Bochs). An 8x8 RGB565 map of one level, faces 128 bytes
   apart, +Z green: direction (0, 0, 1) samples it. Two levels stored and MAX_LOD 0 put the faces 256 bytes apart. */
static void
test_cube_map(void)
{
    static uint8_t        vram[8192];
    const gfx3d_memory_t  memory = { vram, sizeof(vram) };
    nv10_celsius_raster_t raster;
    nv10_celsius_draw_t   draw;
    for (unsigned i = 0; i < 6 * 64; i++)
        ((uint16_t *) &vram[4096])[i] = i / 64 == 4 ? 0x07e0 : 0xf800;
    memset(vram, 0, 4096);
    memset(&raster, 0, sizeof(raster));
    raster.color_mask           = 0x00010101;
    raster.texture[0].format    = 4u | (5u << 7) | (1u << 12) | (3u << 16) | (3u << 20) | (3u << 24) | (3u << 28);
    raster.texture[0].control_a = 1u << 30;
    raster.texture[0].filter    = (1u << 24) | (1u << 28);
    raster.combiner.enabled     = 1;
    raster.combiner.final[0]    = 8; /* D = texture 0 */
    CHECK(nv10_celsius_translate(&raster, 5, 16, 1, &draw) && draw.texture_ok[0] && draw.state.texture[0].cube && draw.state.texture[0].face_offset[5] == 640 && draw.texture_bytes[0] == 768,
          "six faces 128 bytes apart: face 5 at %u, %llu bytes", draw.state.texture[0].face_offset[5],
          (unsigned long long) draw.texture_bytes[0]);
    gfx3d_state_t *st      = &draw.state;
    st->color_buffer.pitch = 64;
    st->clip_right = st->clip_bottom = 32;
    st->texture[0].level_offset[0]   = 4096;
    gfx3d_vertex_t v[3];
    memset(v, 0, sizeof(v));
    const float corners[3][2] = {
        { 0, 0 },
        { 8, 0 },
        { 0, 8 }
    };
    for (unsigned k = 0; k < 3; k++) {
        v[k].x             = corners[k][0];
        v[k].y             = corners[k][1];
        v[k].attr.z        = 0.5f;
        v[k].attr.tex[0].w = 1.0f; /* direction (0, 0, 1) */
    }
    gfx3d_draw_triangle(&memory, st, &v[0], &v[1], &v[2], 0.5f);
    const uint16_t pixel = vram[2 * 64 + 2] | (vram[2 * 64 + 3] << 8);
    CHECK(pixel == 0x07e0, "direction (0, 0, 1) sampled %04x, not face +Z", pixel);
    raster.texture[0].format = (raster.texture[0].format & ~(15u << 12)) | (2u << 12);
    CHECK(nv10_celsius_translate(&raster, 5, 16, 1, &draw) && draw.state.texture[0].levels == 1 && draw.state.texture[0].face_offset[1] == 256, "a stored chain of 160 bytes: face 1 at %u",
          draw.state.texture[0].face_offset[1]);
}

/* A two-level 2x2 texture drawn at two texels a pixel samples level 1, with MAX_LOD 1 as the Direct3D driver writes
   it and 15 as the OpenGL ICD does: the level count is TEX_FORMAT bits 15:12. */
static void
test_levels(void)
{
    static const uint16_t texels[]   = { 0xf800, 0xf800, 0xf800, 0xf800, 0x07e0 };
    const unsigned        max_lods[] = { 1, 15 };
    for (unsigned i = 0; i < 2; i++) {
        static uint8_t        vram[8192];
        const gfx3d_memory_t  memory = { vram, sizeof(vram) };
        nv10_celsius_raster_t raster;
        nv10_celsius_draw_t   draw;
        memset(vram, 0, sizeof(vram));
        memcpy(&vram[2048], texels, sizeof(texels));
        memset(&raster, 0, sizeof(raster));
        raster.color_mask           = 0x00010101;
        raster.texture[0].format    = (5u << 7) | (2u << 12) | (1u << 16) | (1u << 20) | (1u << 24) | (1u << 28);
        raster.texture[0].control_a = (1u << 30) | (max_lods[i] << 14);
        raster.texture[0].filter    = (3u << 24) | (1u << 28);
        raster.combiner.enabled     = 1;
        raster.combiner.final[0]    = 8; /* D = texture 0 */
        CHECK(nv10_celsius_translate(&raster, 5, 16, 1, &draw) && draw.state.texture[0].levels == 2,
              "MAX_LOD %u: %u levels", max_lods[i], draw.state.texture[0].levels);
        gfx3d_state_t *st      = &draw.state;
        st->color_buffer.pitch = 64;
        st->clip_right = st->clip_bottom = 32;
        for (unsigned level = 0; level < st->texture[0].levels; level++)
            st->texture[0].level_offset[level] = 2048 + draw.texture_offset[0][level];
        /* s and t advance by one texture width a pixel: two level-0 texels */
        gfx3d_vertex_t v[3];
        memset(v, 0, sizeof(v));
        const float corners[3][2] = {
            { 0,  0  },
            { 16, 0  },
            { 0,  16 }
        };
        for (unsigned k = 0; k < 3; k++) {
            v[k].x = v[k].attr.tex[0].s = corners[k][0];
            v[k].y = v[k].attr.tex[0].t = corners[k][1];
            v[k].attr.z                 = 0.5f;
            v[k].attr.tex[0].w          = 1.0f;
        }
        gfx3d_draw_triangle(&memory, st, &v[0], &v[1], &v[2], 0.5f);
        const uint16_t pixel = vram[2 * 64 + 2 * 2] | (vram[2 * 64 + 2 * 2 + 1] << 8);
        CHECK(pixel == 0x07e0, "MAX_LOD %u sampled %04x, not level 1", max_lods[i], pixel);
    }
}

/* TEX_FORMAT format 0Ch, 0Eh and 0Fh are DXT1, DXT3 and DXT5 (nouveau's nv10_3d.xml): rows of 4x4 blocks, each level
   after the one before. NVIDIA's Linux 71.86 draws Enemy Territory's textures as DXT1 on the GeForce 256 (traced:
   TEX_FORMAT 33AA1650h); refused, its first draw stayed in CACHE1 and the game hung at a black screen. An 8x4 DXT1
   texture of a red block and a green one, two levels, drawn a texel a pixel. */
static void
test_dxt(void)
{
    static uint8_t        vram[8192];
    static const uint8_t  blocks[] = { 0x00, 0xf8, 0x1f, 0x00, 0, 0, 0, 0,   /* c0 red, c1 blue, every texel c0 */
                                       0xe0, 0x07, 0x1f, 0x00, 0, 0, 0, 0,   /* c0 green */
                                       0x1f, 0x00, 0x00, 0x00, 0, 0, 0, 0 }; /* level 1: blue */
    const gfx3d_memory_t  memory   = { vram, sizeof(vram) };
    nv10_celsius_raster_t raster;
    nv10_celsius_draw_t   draw;
    memset(vram, 0, sizeof(vram));
    memcpy(&vram[2048], blocks, sizeof(blocks));
    memset(&raster, 0, sizeof(raster));
    raster.color_mask           = 0x00010101;
    raster.texture[0].format    = (0xcu << 7) | (2u << 12) | (3u << 16) | (2u << 20) | (1u << 24) | (1u << 28);
    raster.texture[0].control_a = (1u << 30) | (15u << 14);
    raster.texture[0].filter    = (1u << 24) | (1u << 28);
    raster.combiner.enabled     = 1;
    raster.combiner.final[0]    = 8; /* D = texture 0 */
    CHECK(nv10_celsius_translate(&raster, 5, 16, 1, &draw) && draw.texture_ok[0], "a DXT1 texture draws");
    gfx3d_state_t *st = &draw.state;
    CHECK(st->texture[0].format == GFX3D_FMT_DXT1 && st->texture[0].levels == 2 && draw.texture_offset[0][1] == 16 && draw.texture_bytes[0] == 24, "format %d, %u levels, level 1 at %u, %llu bytes", st->texture[0].format,
          st->texture[0].levels, draw.texture_offset[0][1], (unsigned long long) draw.texture_bytes[0]);
    st->color_buffer.pitch = 64;
    st->clip_right = st->clip_bottom = 32;
    for (unsigned level = 0; level < st->texture[0].levels; level++)
        st->texture[0].level_offset[level] = 2048 + draw.texture_offset[0][level];
    gfx3d_vertex_t v[3];
    memset(v, 0, sizeof(v));
    const float corners[3][2] = {
        { 0,  0  },
        { 16, 0  },
        { 0,  16 }
    };
    for (unsigned k = 0; k < 3; k++) {
        v[k].x             = corners[k][0];
        v[k].y             = corners[k][1];
        v[k].attr.tex[0].s = corners[k][0] / 8;
        v[k].attr.tex[0].t = corners[k][1] / 4;
        v[k].attr.z        = 0.5f;
        v[k].attr.tex[0].w = 1.0f;
    }
    gfx3d_draw_triangle(&memory, st, &v[0], &v[1], &v[2], 0.5f);
    const uint16_t left = vram[64 + 2] | (vram[64 + 3] << 8), right = vram[64 + 10] | (vram[64 + 11] << 8);
    CHECK(left == 0xf800 && right == 0x07e0, "texels (1, 1) %04x and (5, 1) %04x", left, right);
    raster.texture[0].format = (raster.texture[0].format & ~(31u << 7)) | (0xfu << 7);
    CHECK(nv10_celsius_translate(&raster, 5, 16, 1, &draw) && draw.state.texture[0].format == GFX3D_FMT_DXT5 && draw.texture_offset[0][1] == 32 && draw.texture_bytes[0] == 48, "DXT5: level 1 at %u, %llu bytes",
          draw.texture_offset[0][1], (unsigned long long) draw.texture_bytes[0]);
}

/* A primitive translates the state once, again only after a state method or a PGRAPH register write. */
static void
test_translate_once(void)
{
    nv_t             *d             = calloc(1, sizeof(nv_t));
    const nv_class_t *cls           = &nv10_celsius_class;
    const float       corners[3][2] = {
        { 2,  2  },
        { 40, 2  },
        { 2,  40 }
    };
    static const nv_chip_t chip = { .celsius_blend_mask = 0xffffffff };
    d->chip                     = &chip;
    cls->method(d, cls, 0, 0, 0x3e8, 1);    /* pretransformed vertices */
    cls->method(d, cls, 0, 0, 0x340, 0x40); /* ALPHA_REF */
    cls->method(d, cls, 0, 0, 0x358, 0x00010101);
    cls->method(d, cls, 0, 0, 0xdfc, 5); /* triangles */
    draws = 0;
    for (unsigned v = 0; v < 3; v++) {
        cls->method(d, cls, 0, 0, 0xc18, float_word(corners[v][0]));
        cls->method(d, cls, 0, 0, 0xc1c, float_word(corners[v][1]));
        cls->method(d, cls, 0, 0, 0xc20, 0);
        cls->method(d, cls, 0, 0, 0xc24, float_word(1.0f));
    }
    CHECK(draws == 1 && drawn.alpha_ref == 0x40, "first triangle: %u draws", draws);
    /* behind the methods' back: the translation stays as it was */
    d->graph.celsius.current.raster.alpha_ref = 0x50;
    for (unsigned v = 0; v < 3; v++)
        cls->method(d, cls, 0, 0, 0xc24, float_word(1.0f)); /* each completes a vertex */
    CHECK(draws == 2 && drawn.alpha_ref == 0x40, "no method changed the state: alpha ref %02x", drawn.alpha_ref);
    cls->method(d, cls, 0, 0, 0xdfc, 0); /* state methods warn inside a primitive */
    cls->method(d, cls, 0, 0, 0x340, 0x60);
    cls->method(d, cls, 0, 0, 0xdfc, 5);
    for (unsigned v = 0; v < 3; v++)
        cls->method(d, cls, 0, 0, 0xc24, float_word(1.0f));
    CHECK(drawn.alpha_ref == 0x60, "ALPHA_REF translates again: %02x", drawn.alpha_ref);
    d->graph.celsius.current.raster.alpha_ref = 0x70;
    d->graph.ctx_control                      = 0x10010100; /* PGRAPH holds channel 0 */
    nv10_celsius_register_write(d, 0xe84, 0);
    for (unsigned v = 0; v < 3; v++)
        cls->method(d, cls, 0, 0, 0xc24, float_word(1.0f));
    CHECK(drawn.alpha_ref == 0x70, "a PGRAPH register write translates again: %02x", drawn.alpha_ref);
    free(d);
}

static void pipe_access(nv_t *d, uint32_t address, uint32_t *words, unsigned count, int write);

/* NVIDIA's resource manager loads a channel's Celsius registers and PIPE with CTX_CONTROL holding no channel and
   CTX_USER still another's, 0 for a fresh channel, and writes CTX_CONTROL and CTX_USER after
   (nvHalGrLoadChannelContext_NV10; nouveau's nv10_gr_load_context the same). PGRAPH has one set of those registers,
   so the load is the state of the channel it then holds, whichever channel CTX_USER named during it. */
static void
test_context_load(void)
{
    nv_t                  *d              = calloc(1, sizeof(nv_t));
    static const nv_chip_t chip           = { .celsius_blend_mask = 0xffffffff };
    d->chip                               = &chip;
    d->graph.celsius.current.raster.blend = (1u << 16) | (6u << 12); /* the logic op XOR a freed channel left */
    d->graph.ctx_control                  = 0x10000000;
    nv10_celsius_register_write(d, NV10_PGRAPH_PIPE_ADDRESS, NV10_PIPE_FOG_PLANE);
    for (unsigned i = 0; i < 4; i++)
        nv10_celsius_register_write(d, NV10_PGRAPH_PIPE_DATA, float_word(i == 2 ? 1.0f : 0.0f));
    nv10_celsius_register_write(d, NV10_PGRAPH_BLEND, 0);
    d->graph.ctx_control = 0x10010100;
    d->graph.ctx_user    = 1u << 24;
    nv10_celsius_register_write(d, NV10_PGRAPH_PIPE_ADDRESS, NV10_PIPE_FOG_PLANE + 8);
    const uint32_t z     = nv10_celsius_register_read(d, NV10_PGRAPH_PIPE_DATA, 1);
    const uint32_t blend = nv10_celsius_register_read(d, NV10_PGRAPH_BLEND, 1);
    CHECK(z == float_word(1.0f) && !blend, "channel 1 reads its load back: fog plane z %08x, blend %08x", z, blend);
    free(d);
}

/* The open primitive's vertices are the one state the model keeps for each channel (nv10_celsius_open_t): a channel
   switched between two vertices of a triangle goes on with its own, as the RMs' save and load of PIPE 0200h give. The
   switch here saves and loads what the RMs do of the primitive besides: CONFIG_C (400F48h) and PIPE 0040h. */
static void
test_open_primitive(void)
{
    nv_t              *d                = calloc(1, sizeof(nv_t));
    const nv_class_t  *cls              = &nv10_celsius_class;
    static const float corners[2][3][2] = {
        { { 2, 2 },   { 40, 2 },  { 2, 40 }  },
        { { 10, 10 }, { 20, 10 }, { 10, 20 } }
    };
    static const nv_chip_t chip        = { .celsius_blend_mask = 0xffffffff };
    uint32_t               saved[2][2] = { { 0 } }, zero = 0;
    d->chip              = &chip;
    d->graph.ctx_control = 0x10010100;
    cls->method(d, cls, 1, 0, 0x3e8, 1); /* pretransformed vertices, at their pixels */
    for (unsigned i = 0; i < 4; i++) {
        cls->method(d, cls, 1, 0, 0x440 + 4 * i, float_word(1.0f));
        cls->method(d, cls, 1, 0, 0x450 + 4 * i, float_word(i < 2 ? -2048.0f : 0));
    }
    cls->method(d, cls, 1, 0, 0x398, float_word(65536.0f));
    draws = 0;
    for (unsigned i = 0; i < 6; i++) {
        /* channel 1's first two vertices, channel 2's triangle, then channel 1's last vertex */
        const unsigned channel = i < 2 || i == 5 ? 1 : 2, v = i < 2 ? i : i == 5 ? 2
                                                                                 : i - 2;
        if (i == 2 || i == 5) {
            const unsigned from = 3 - channel;
            saved[from - 1][0]  = nv10_celsius_register_read(d, 0xf48, 1);
            pipe_access(d, NV10_PIPE_PRIMITIVE, &saved[from - 1][1], 1, 0);
            nv10_celsius_register_write(d, 0xf48, saved[channel - 1][0]);
            pipe_access(d, NV10_PIPE_PRIMITIVE, i == 2 ? &zero : &saved[channel - 1][1], 1, 1);
        }
        if (i == 0 || i == 2)
            cls->method(d, cls, channel, 0, 0xdfc, 5);
        cls->method(d, cls, channel, 0, 0xc18, float_word(corners[channel - 1][v][0]));
        cls->method(d, cls, channel, 0, 0xc1c, float_word(corners[channel - 1][v][1]));
        cls->method(d, cls, channel, 0, 0xc20, 0);
        cls->method(d, cls, channel, 0, 0xc24, float_word(1.0f));
    }
    float left = drawn_triangle[0].x, right = left;
    for (unsigned v = 1; v < 3; v++) {
        left  = drawn_triangle[v].x < left ? drawn_triangle[v].x : left;
        right = drawn_triangle[v].x > right ? drawn_triangle[v].x : right;
    }
    CHECK(draws == 2 && right - left == 38.0f, "channel 1's triangle has its own vertices: %u draws, %.1f wide", draws,
          right - left);
    free(d);
}

static void
pipe_access(nv_t *d, uint32_t address, uint32_t *words, unsigned count, int write)
{
    nv10_celsius_register_write(d, NV10_PGRAPH_PIPE_ADDRESS, address);
    for (unsigned i = 0; i < count; i++) {
        if (write)
            nv10_celsius_register_write(d, NV10_PGRAPH_PIPE_DATA, words[i]);
        else
            words[i] = nv10_celsius_register_read(d, NV10_PGRAPH_PIPE_DATA, 1);
    }
}

/* The PIPE words NVIDIA's resource manager reaches for software methods are the state the class methods set: 1648h
   loads the bypass offset row 0Dh (nvHalGrSetViewportOffsetBased_NV10), 1628h the material factor, light row 2Ah
   (nvHalGrSetMaterialEmission_NV10), and 010Ch = 6, 7 saves and restores the current vertex, PIPE 4400h, colours as
   floats (nvHalGrGetState_NV10, nvHalGrPutState_NV10; envytools' pgraph_idx_ubyte_to_float). */
static void
test_pipe_map(void)
{
    nv_t                  *d           = calloc(1, sizeof(nv_t));
    static const nv_chip_t chip        = { .celsius_blend_mask = 0xffffffff };
    nv10_celsius_t        *c           = &d->graph.celsius.current;
    uint32_t               offset[4]   = { float_word(4.0f - 2048.0f), float_word(2.0f - 2048.0f), 0, 0 };
    uint32_t               emission[3] = { 0, float_word(1.0f), 0 };
    uint32_t               saved[32];
    d->chip              = &chip;
    d->graph.ctx_control = 0x10010100;
    pipe_access(d, 0x64d0, offset, 4, 1);
    CHECK(!memcmp(&c->raster.modelview[1][4], offset, sizeof(offset)), "PIPE 64D0h is the bypass offset");
    pipe_access(d, 0x6aa0, emission, 3, 1);
    CHECK(!memcmp(c->raster.material_factor, emission, sizeof(emission)), "PIPE 6AA0h is the material factor");

    c->vertex.color         = 0xff00ff00u; /* A8B8G8R8: green */
    c->vertex.secondary     = 0x000000ffu;
    c->vertex.position[0]   = float_word(5.0f);
    c->vertex.texture[1][3] = float_word(0.5f);
    c->vertex.normal[2]     = float_word(-1.0f);
    c->vertex.weight        = float_word(0.75f);
    c->vertex.fog           = float_word(0.25f);
    pipe_access(d, 0x4400, saved, 32, 0);
    CHECK(saved[0] == float_word(5.0f) && !saved[4] && saved[5] == float_word(1.0f) && saved[7] == float_word(1.0f) && saved[8] == float_word(1.0f) && saved[11] == float_word(0.25f) && saved[19] == float_word(0.5f) && saved[22] == float_word(-1.0f) && saved[24] == float_word(0.75f),
          "the current vertex reads as floats: %08x %08x %08x %08x", saved[4], saved[5], saved[8], saved[11]);
    memset(&c->vertex, 0, sizeof(c->vertex));
    c->vertex.color = 0xff0000ffu;
    pipe_access(d, 0x4400, saved, 32, 1);
    CHECK(c->vertex.color == 0xff00ff00u && c->vertex.secondary == 0xffu && c->vertex.position[0] == float_word(5.0f) && c->vertex.texture[1][3] == float_word(0.5f) && c->vertex.normal[2] == float_word(-1.0f) && c->vertex.weight == float_word(0.75f) && c->vertex.fog == float_word(0.25f),
          "the restore puts it back: colour %08x, secondary %08x", c->vertex.color, c->vertex.secondary);
    free(d);
}

/* MMIO 400E70h-400E7Ch and 400F40h-400F48h, the bundle and transform mode words NVIDIA's resource manager saves and
   restores (010Ch = 6, 7: nvHalGrGetState_NV10, nvHalGrPutState_NV10; and its context switch), hold the state the
   methods set, packed as envytools' pgraph_class_celsius.cc packs it: they read back as the methods left them, and
   writing them back sets that state again. */
static void
test_bundle_words(void)
{
    static const struct {
        uint16_t method;
        uint32_t data;
    } methods[] = {
        { 0x33c, 0x204      },
        { 0x340, 0x7f       },
        { 0x300, 1          },
        { 0x30c, 1          },
        { 0x354, 0x203      },
        { 0x310, 1          },
        { 0x290, 0x01110101 },
        { 0x35c, 1          },
        { 0x358, 0x01000101 }, /* CONFIG_A */
        { 0x32c, 1          },
        { 0x364, 0x206      },
        { 0x368, 0x80       },
        { 0x36c, 0xf0       },
        { 0x360, 0x0f       }, /* STENCIL_A */
        { 0x370, 0x150a     },
        { 0x374, 0x8507     },
        { 0x378, 0x1e01     }, /* STENCIL_B */
        { 0x3f4, 1          },
        { 0x3b8, 1          },
        { 0x37c, 0x1d01     },
        { 0x2a4, 1          },
        { 0x318, 1          }, /* CONFIG_B */
        { 0x3bc, 9          },
        { 0x2a0, 2          },
        { 0x294, 0x10005    },
        { 0x298, 0xa        },
        { 0x328, 1          }, /* XF mode A */
        { 0x3e8, 4          },
        { 0x3e0, 1          },
        { 0x3c0, 0x2400     },
        { 0x3c4, 0x2402     },
        { 0x3c8, 0x8512     },
        { 0x3cc, 0x2401     },
        { 0x3d0, 0x855f     },
        { 0x314, 1          },
        { 0x3a4, 1          }, /* XF mode B */
        { 0x29c, 0x801      },
        { 0x2b4, 1          },
        { 0xdfc, 5          }, /* CONFIG_C */
    };
    static const uint16_t  address[7]  = { 0xe70, 0xe74, 0xe78, 0xe7c, 0xf40, 0xf44, 0xf48 };
    static const uint32_t  expected[7] = { 0x37c3547f, 0x0ff08061, 0x00000376, 0x000007e5,
                                           0x0b4e0009, 0xf00d2acb, 0x00000113 };
    static const uint32_t  masks[7]    = { 0x3fcf5fff, 0xfffffff1, 0x00000fff, 0x00003ff5,
                                           0x3bffffff, 0xffffffff, 0x17ff0117 };
    static const nv_chip_t chip        = { .celsius_blend_mask = 0xffffffff };
    const nv_class_t      *cls         = &nv10_celsius_class;
    nv_t                  *d           = calloc(1, sizeof(nv_t));
    nv10_celsius_t        *c = &d->graph.celsius.current, *before = malloc(sizeof(*before));
    uint32_t               words[7], primitive                    = 5;
    d->chip              = &chip;
    d->graph.ctx_control = 0x10010100; /* PGRAPH holds channel 0 */
    for (unsigned i = 0; i < sizeof(methods) / sizeof(methods[0]); i++)
        cls->method(d, cls, 0, 0, methods[i].method, methods[i].data);
    nv10_celsius_register_write(d, 0xe18, 0x40000000); /* TEX_CONTROL_A[0]: unit 0 enabled */
    for (unsigned i = 0; i < 7; i++) {
        words[i] = nv10_celsius_register_read(d, address[i], 1);
        CHECK(words[i] == expected[i], "%06Xh packs the methods' state: %08x, not %08x", 0x400000 + address[i],
              words[i], expected[i]);
    }

    memcpy(before, c, sizeof(*before));
    for (unsigned i = 0; i < 7; i++) {
        nv10_celsius_register_write(d, address[i], 0xffffffff);
        const uint32_t read = nv10_celsius_register_read(d, address[i], 1);
        CHECK(read == masks[i], "%06Xh keeps its writable bits: %08x", 0x400000 + address[i], read);
    }
    c->raster.shade_model = 0; /* as no SHADE_MODEL left it */
    nv10_celsius_register_write(d, 0xe7c, 0x80);
    CHECK(c->raster.shade_model == 0x1d01, "CONFIG_B bit 7 is SHADE_MODEL SMOOTH: %x", c->raster.shade_model);
    nv10_celsius_register_write(d, 0xf48, 0);
    CHECK(c->primitive == 5, "PIPE 0040h keeps the primitive the open flag no longer marks");
    cls->method(d, cls, 0, 0, 0x340, 0x10);
    CHECK(c->raster.alpha_ref == 0x10, "with 400F48h bit 8 clear, state methods take effect");

    for (unsigned i = 0; i < 7; i++)
        nv10_celsius_register_write(d, address[i], words[i]);
    pipe_access(d, 0x40, &primitive, 1, 1);
    CHECK(!memcmp(&c->raster, &before->raster, sizeof(c->raster)) && c->viewport_clip_mode == before->viewport_clip_mode && c->primitive == 5,
          "writing the words back restores the state: alpha func %x, stencil fail %x, fog %x, texgen T %x",
          c->raster.alpha_func, c->raster.stencil[4], c->raster.fog_mode, c->raster.texgen_mode[0][1]);
    for (unsigned i = 0; i < 7; i++) {
        const uint32_t read = nv10_celsius_register_read(d, address[i], 1);
        CHECK(read == words[i], "%06Xh reads as saved: %08x", 0x400000 + address[i], read);
    }
    cls->method(d, cls, 0, 0, 0x340, 0x20);
    CHECK(c->raster.alpha_ref == 0x7f, "the restored open flag makes state methods warn again");
    free(before);
    free(d);
}

/* MMIO 400E88h-400EA8h, the rest of the bundle the RMs save and restore with a channel (6.50's context save and load
   copy 400E00h-400EA8h): RASTER, FOG_COLOR, the polygon offset, the depth range, the two texture colour keys and
   POINT_SIZE, packed as envytools' class_celsius.cc packs them (pgraph_state.cc's masks). They read back as the
   methods left them, and writing them back sets that state again. */
static void
test_raster_words(void)
{
    static const struct {
        uint16_t method;
        uint32_t data;
    } methods[] = {
        { 0x38c, 0x1b00     },
        { 0x390, 0x1b01     },
        { 0x330, 1          },
        { 0x338, 1          },
        { 0x31c, 1          },
        { 0x324, 1          }, /* RASTER */
        { 0x380, 0x28       },
        { 0x39c, 0x405      },
        { 0x3a0, 0x901      },
        { 0x3f0, 2          },
        { 0x308, 1          },
        { 0x290, 0x1000     },
        { 0x3f8, 3          },
        { 0x2a8, 0x11223344 },
        { 0x384, 0x40000000 },
        { 0x388, 0x3f800000 },
        { 0x398, 0x477fff00 },
        { 0x2ac, 0xff00ff00 },
        { 0x2b0, 0x12345678 },
        { 0x3ec, 0x1ab      },
    };
    static const uint32_t  expected[9] = { 0xf8c28b49, 0x11443322, 0x40000000, 0x3f800000, 0,
                                           0x477fff00, 0xff00ff00, 0x12345678, 0x1ab };
    static const uint32_t  masks[9]    = { 0xfcffffcf, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
                                           0xffffffff, 0xffffffff, 0xffffffff, 0x1ff };
    static const nv_chip_t chip        = { .celsius_blend_mask = 0xffffffff, .celsius_line_width_mask = 0x1ff };
    const nv_class_t      *cls         = &nv10_celsius_class;
    nv_t                  *d           = calloc(1, sizeof(nv_t));
    uint32_t               words[9];
    d->chip              = &chip;
    d->graph.ctx_control = 0x10010100; /* PGRAPH holds channel 0 */
    for (unsigned i = 0; i < sizeof(methods) / sizeof(methods[0]); i++)
        cls->method(d, cls, 0, 0, methods[i].method, methods[i].data);
    for (unsigned i = 0; i < 9; i++) {
        words[i] = nv10_celsius_register_read(d, 0xe88 + 4 * i, 1);
        CHECK(words[i] == expected[i], "%06Xh packs the methods' state: %08x, not %08x", 0x400e88 + 4 * i, words[i],
              expected[i]);
    }
    for (unsigned i = 0; i < 9; i++) {
        nv10_celsius_register_write(d, 0xe88 + 4 * i, 0xffffffff);
        const uint32_t read = nv10_celsius_register_read(d, 0xe88 + 4 * i, 1);
        CHECK(read == masks[i], "%06Xh keeps its writable bits: %08x", 0x400e88 + 4 * i, read);
    }
    for (unsigned i = 0; i < 9; i++)
        nv10_celsius_register_write(d, 0xe88 + 4 * i, words[i]);
    for (unsigned i = 0; i < 9; i++) {
        const uint32_t read = nv10_celsius_register_read(d, 0xe88 + 4 * i, 1);
        CHECK(read == words[i], "%06Xh reads as saved: %08x", 0x400e88 + 4 * i, read);
    }
    free(d);
}

/* PGRAPH has one set of Celsius registers and one PIPE. The RMs switch them by MMIO: they save the held channel's
   and load the next one's with CTX_CONTROL holding none (6.50's context save and load; nouveau's
   nv10_gr_unload_context and nv10_gr_load_context). A word the load leaves alone keeps what the last channel left,
   whatever the next channel's slot held before. */
static void
test_one_pipe(void)
{
    static const nv_chip_t chip   = { .celsius_blend_mask = 0xffffffff };
    const nv_class_t      *cls    = &nv10_celsius_class;
    nv_t                  *d      = calloc(1, sizeof(nv_t));
    uint32_t               fog[4] = { 0, 0, float_word(1.0f), 0 }, read[4];
    d->chip                       = &chip;
    d->graph.ctx_control          = 0x10010100; /* PGRAPH holds channel 1, whose methods set a fog colour and plane */
    d->graph.ctx_user             = 1u << 24;
    cls->method(d, cls, 1, 0, 0x2a8, 0x00ff0000);
    pipe_access(d, NV10_PIPE_FOG_PLANE, fog, 4, 1);

    /* the RM loads channel 0 without the fog plane, then channel 1 again without the fog colour */
    d->graph.ctx_control = 0x10000000;
    nv10_celsius_register_write(d, NV10_PGRAPH_BLEND_COLOR, 0x11223344);
    d->graph.ctx_control = 0x10010100;
    d->graph.ctx_user    = 0;
    cls->method(d, cls, 0, 0, 0x2a8, 0x000000ff);
    pipe_access(d, NV10_PIPE_FOG_PLANE + 8, read, 1, 0);
    CHECK(read[0] == float_word(1.0f), "channel 0 finds the fog plane channel 1 left: z %08x", read[0]);
    d->graph.ctx_control = 0x10000000;
    pipe_access(d, NV10_PIPE_FOG_PLANE, fog, 4, 1);
    d->graph.ctx_control = 0x10010100;
    d->graph.ctx_user    = 1u << 24;
    CHECK(nv10_celsius_register_read(d, 0xe8c, 1) == 0x00ff0000 && nv10_celsius_register_read(d, NV10_PGRAPH_BLEND_COLOR, 1) == 0x11223344,
          "channel 1 finds channel 0's fog colour and blend colour: %08x, %08x",
          nv10_celsius_register_read(d, 0xe8c, 1), nv10_celsius_register_read(d, NV10_PGRAPH_BLEND_COLOR, 1));

    /* a light position's first words wait in the transform staging row, PIPE 4470h, which a load sets */
    uint32_t staging[4] = { float_word(5.0f), float_word(6.0f), float_word(7.0f), float_word(8.0f) }, position[3];
    cls->method(d, cls, 1, 0, 0x85c, float_word(1.0f));
    cls->method(d, cls, 1, 0, 0x860, float_word(2.0f));
    pipe_access(d, 0x4470, read, 2, 0);
    CHECK(read[0] == float_word(1.0f) && read[1] == float_word(2.0f), "PIPE 4470h holds the staged words: %08x %08x",
          read[0], read[1]);
    pipe_access(d, 0x4470, staging, 4, 1);
    cls->method(d, cls, 1, 0, 0x864, float_word(3.0f));
    pipe_access(d, 0x6640, position, 3, 0);
    CHECK(position[0] == staging[0] && position[1] == staging[1] && position[2] == float_word(3.0f),
          "light 0's position takes the loaded staging row: %08x %08x %08x", position[0], position[1], position[2]);
    free(d);
}

/* A primitive its state refuses still starts on the bridge, which charges what was batched before it, as one drawn
   does. */
static void
test_refused_starts(void)
{
    nv_t                  *d    = calloc(1, sizeof(nv_t));
    const nv_class_t      *cls  = &nv10_celsius_class;
    static const nv_chip_t chip = { .celsius_blend_mask = 0xffffffff };
    d->chip                     = &chip;
    cls->method(d, cls, 0, 0, 0x3e8, 1);
    d->graph.ctx_control = 0x10010100;            /* PGRAPH holds channel 0 */
    nv10_celsius_register_write(d, 0xe80, 8 | 7); /* blending, equation code 7: BLEND_EQUATION stores no such code */
    cls->method(d, cls, 0, 0, 0xdfc, 1);          /* points */
    begins = draws = 0;
    CHECK(!cls->method(d, cls, 0, 0, 0xc24, float_word(1.0f)), "the refused point stalls the method");
    CHECK(begins == 1 && draws == 0, "it started once and drew nothing: %u, %u", begins, draws);
    free(d);
}

/* A texture in VRAM after one a DMA object held samples VRAM, not the texels fetched for the other. */
static void
test_texture_memory(void)
{
    nv_t                  *d    = calloc(1, sizeof(nv_t));
    const nv_class_t      *cls  = &nv10_celsius_class;
    static const nv_chip_t chip = { .celsius_blend_mask = 0xffffffff };
    d->chip                     = &chip;
    cls->method(d, cls, 0, 0, 0x3e8, 1);
    cls->method(d, cls, 0, 0, 0x220, (6u << 7) | (1u << 12) | (1u << 16) | (1u << 20)); /* 2x2 A8R8G8B8 */
    cls->method(d, cls, 0, 0, 0x228, 0x40000000);                                       /* enabled */
    cls->method(d, cls, 0, 0, 0xdfc, 1);                                                /* points */
    texture_dma = 5;
    cls->method(d, cls, 0, 0, 0xc18, float_word(4.0f));
    cls->method(d, cls, 0, 0, 0xc1c, float_word(4.0f));
    cls->method(d, cls, 0, 0, 0xc24, float_word(1.0f));
    CHECK(drawn.textures == 1 && drawn.texture[0].memory == &staged && drawn.texture[0].memory_id == 7 && drawn.texture[0].level_offset[0] == 0, "a DMA texture samples the texels fetched");
    texture_dma = 0;
    cls->method(d, cls, 0, 0, 0xc24, float_word(1.0f));
    CHECK(!drawn.texture[0].memory && !drawn.texture[0].memory_id && drawn.texture[0].level_offset[0] == 4096,
          "a VRAM texture samples VRAM at its offset");
    free(d);
}

/* INDEX8 (TEX_FORMAT 0Bh) indexes 256 A8R8G8B8 entries at TEX_PALETTE bits 31:6, in DMA A, or in DMA B with bit 0
   set, where nvSetCelsiusTexturePalette points it; each draw reads them. */
static void
test_texture_palette(void)
{
    nv_t                  *d    = calloc(1, sizeof(nv_t));
    const nv_class_t      *cls  = &nv10_celsius_class;
    static const nv_chip_t chip = { .celsius_blend_mask = 0xffffffff };
    d->chip                     = &chip;
    cls->method(d, cls, 0, 0, 0x3e8, 1);
    cls->method(d, cls, 0, 0, 0x220, 0x111115d1); /* 2x2 INDEX8 in DMA A */
    cls->method(d, cls, 0, 0, 0x228, 0x40000000);
    cls->method(d, cls, 0, 0, 0x250, 0x00012340);
    cls->method(d, cls, 0, 0, 0xdfc, 1);
    cls->method(d, cls, 0, 0, 0xc18, float_word(4.0f));
    cls->method(d, cls, 0, 0, 0xc1c, float_word(4.0f));
    cls->method(d, cls, 0, 0, 0xc24, float_word(1.0f));
    CHECK(drawn.texture[0].format == GFX3D_FMT_CI8 && drawn.texture[0].palette && drawn.texture[0].palette[5] == 0x05050505u && palette_binding == 1 && palette_offset == 0x12340,
          "the palette of DMA A at 12340h: format %d, binding %u, offset %x", drawn.texture[0].format, palette_binding,
          palette_offset);
    cls->method(d, cls, 0, 0, 0x250, 0x00012341);
    cls->method(d, cls, 0, 0, 0xc24, float_word(1.0f));
    CHECK(palette_binding == 2, "bit 0 reads DMA B: binding %u", palette_binding);
    /* the colour key of an INDEX8 texture: nvCalculateColorKey sends the palette entry's colour, which the texels'
       palette colours are compared with, not their index */
    cls->method(d, cls, 0, 0, 0xdfc, 0);
    cls->method(d, cls, 0, 0, 0x228, 0x40000003);
    cls->method(d, cls, 0, 0, 0x2ac, 0x05050505);
    cls->method(d, cls, 0, 0, 0xdfc, 1);
    cls->method(d, cls, 0, 0, 0xc24, float_word(1.0f));
    CHECK(drawn.texture[0].key_color && drawn.texture[0].key[0].func == GFX3D_CMP_EQUAL && drawn.texture[0].key[0].key == 0x05050505u,
          "the key is entry 5's colour: key_color %d, func %d, key %08x", drawn.texture[0].key_color,
          drawn.texture[0].key[0].func, drawn.texture[0].key[0].key);
    free(d);
}

/* The short forms of the immediate vertex attributes (envytools' MthdCelsiusVtxAttrShort and MthdCelsiusVtxAttrNShort,
   pgraph_idx_short_to_float and pgraph_idx_nshort_to_float; the position forms after rnndb's VERTEX_POS_3I and _4I),
   and the 4-float secondary color, whose fourth float is the fog. A short is exact, but -32768 is -0.0 on NV10; a normalized short is (2v + 1) / 65535
   truncated, -32768 and 32767 exactly -1 and 1. Before, all of them stayed in CACHE1. */
static void
test_short_attributes(void)
{
    for (unsigned nv10 = 0; nv10 < 2; nv10++) {
        nv_t                 *d       = calloc(1, sizeof(nv_t));
        const nv_class_t     *cls     = &nv10_celsius_class;
        const nv_chip_t       chip    = { .celsius_blend_mask = 0xffffffff, .celsius_short_min_zero = nv10 };
        const nv10_celsius_t *celsius = &d->graph.celsius.current;
        const uint32_t       *t0 = celsius->vertex.texture[0], *t1 = celsius->vertex.texture[1];
        const uint32_t       *normal = celsius->vertex.normal, *position = celsius->vertex.position;
        d->chip = &chip;
        CHECK(cls->method(d, cls, 0, 0, 0xc98, 0x8000fffe) && t0[0] == 0xc0000000u && t0[1] == (nv10 ? 0x80000000u : 0xc7000000u) && !t0[2] && t0[3] == 0x3f800000u,
              "NV%u TX0_2I: %08x %08x %08x %08x", nv10 ? 10 : 15, t0[0], t0[1], t0[2], t0[3]);
        CHECK(cls->method(d, cls, 0, 0, 0xcdc, 0x00030004) && t1[2] == 0x40800000u && t1[3] == 0x40400000u,
              "TX1_4I second word: %08x %08x", t1[2], t1[3]);
        CHECK(cls->method(d, cls, 0, 0, 0xc40, 0x7fff8000) && normal[0] == 0xbf800000u && normal[1] == 0x3f800000u,
              "NOR_3I x, y: %08x %08x", normal[0], normal[1]);
        CHECK(cls->method(d, cls, 0, 0, 0xc44, 0xffff0000) && normal[2] == 0x37800080u, "NOR_3I z 0: %08x",
              normal[2]);
        CHECK(cls->method(d, cls, 0, 0, 0xc44, 0x3fff) && normal[2] == 0x3efffeffu, "NOR_3I z 3FFFh: %08x", normal[2]);
        CHECK(cls->method(d, cls, 0, 0, 0xc70, float_word(1.0f)) && cls->method(d, cls, 0, 0, 0xc7c, float_word(0.5f)) && celsius->vertex.secondary == 0xffu && celsius->vertex.fog == float_word(0.5f),
              "COL1_4F: %08x %08x", celsius->vertex.secondary, celsius->vertex.fog);
        cls->method(d, cls, 0, 0, 0x3e8, 1);
        cls->method(d, cls, 0, 0, 0xdfc, 1); /* points */
        draws = 0;
        CHECK(cls->method(d, cls, 0, 0, 0xc10, 0x00040002) && !draws && cls->method(d, cls, 0, 0, 0xc14, 0) && draws == 1 && position[0] == 0x40000000u && position[1] == 0x40800000u && !position[2] && position[3] == 0x3f800000u,
              "POS_3I: %u draws, %08x %08x %08x %08x", draws, position[0], position[1], position[2], position[3]);
        free(d);
    }
}

/* The secondary colour's fourth component is the vertex fog: one PIPE word, 442Ch, which VERTEX_FOG_1F and the fourth
   component of VERTEX_COL2_4F and _4UB both write (envytools' MthdCelsiusVtxAttrFloat and MthdCelsiusVtxAttrUByte,
   celsius_pipe_vtx[11]); the 3F form leaves it. Direct3D's fog rides in the specular alpha so, its fog array off
   (nvSetCelsiusVertexFormat): an inline vertex's 4UB secondary is the fog of its draw. */
static void
test_secondary_fog(void)
{
    nv_t                  *d       = calloc(1, sizeof(nv_t));
    const nv_class_t      *cls     = &nv15_celsius_class;
    static const nv_chip_t chip    = { .celsius_blend_mask = 0xffffffff };
    const nv10_celsius_t  *c       = &d->graph.celsius.current;
    uint32_t               bias[3] = { 0, 0, float_word(1.0f) }, fog = 0;
    d->chip              = &chip;
    d->graph.ctx_control = 0x10010100;
    cls->method(d, cls, 0, 0, 0xc8c, 0x80ff0000);
    pipe_access(d, 0x442c, &fog, 1, 0);
    CHECK(c->vertex.secondary == 0x00ff0000 && fog == float_word(128.0f / 255.0f),
          "COL2_4I: secondary %08x, PIPE 442Ch %08x", c->vertex.secondary, fog);
    cls->method(d, cls, 0, 0, 0xce0, float_word(0.25f));
    CHECK(c->vertex.secondary == 0x00ff0000 && c->vertex.fog == float_word(0.25f), "FOG_1F: %08x %08x",
          c->vertex.secondary, c->vertex.fog);
    cls->method(d, cls, 0, 0, 0xc70, float_word(1.0f));
    cls->method(d, cls, 0, 0, 0xc74, 0);
    cls->method(d, cls, 0, 0, 0xc78, 0);
    cls->method(d, cls, 0, 0, 0xc7c, float_word(0.75f));
    CHECK(c->vertex.secondary == 0xff && c->vertex.fog == float_word(0.75f), "COL2_4F: %08x %08x",
          c->vertex.secondary, c->vertex.fog);
    cls->method(d, cls, 0, 0, 0xc80, 0);
    cls->method(d, cls, 0, 0, 0xc84, float_word(1.0f));
    cls->method(d, cls, 0, 0, 0xc88, 0);
    CHECK(c->vertex.secondary == 0xff00 && c->vertex.fog == float_word(0.75f), "COL2_3F: %08x %08x",
          c->vertex.secondary, c->vertex.fog);

    /* bypass, LINEAR fog from the vertex value: factor = k0 x fog + light row 28h's sum - 1 = the fog */
    pipe_access(d, 0x6a80, bias, 3, 1);
    cls->method(d, cls, 0, 0, 0x3e8, 1);
    for (unsigned i = 0; i < 4; i++) {
        cls->method(d, cls, 0, 0, 0x440 + 4 * i, float_word(1.0f));
        cls->method(d, cls, 0, 0, 0x450 + 4 * i, float_word(i < 2 ? -2048.0f : 0));
    }
    cls->method(d, cls, 0, 0, 0x398, float_word(65536.0f));
    cls->method(d, cls, 0, 0, 0x29c, 0x2601);
    cls->method(d, cls, 0, 0, 0x2a0, 0);
    cls->method(d, cls, 0, 0, 0x2a4, 1);
    cls->method(d, cls, 0, 0, 0x680, float_word(1.0f));
    cls->method(d, cls, 0, 0, 0xd04, 0x1042); /* position: 4 floats */
    cls->method(d, cls, 0, 0, 0xd14, 0x0440); /* secondary: Direct3D's 4 bytes */
    cls->method(d, cls, 0, 0, 0xdfc, 1);
    cls->method(d, cls, 0, 0, 0x1800, 0x40000000); /* alpha 40h */
    cls->method(d, cls, 0, 0, 0x1804, float_word(8.0f));
    cls->method(d, cls, 0, 0, 0x1808, float_word(8.0f));
    cls->method(d, cls, 0, 0, 0x180c, 0);
    draws = 0;
    cls->method(d, cls, 0, 0, 0x1810, float_word(1.0f));
    cls->method(d, cls, 0, 0, 0xdfc, 0);
    CHECK(draws == 1 && drawn_fog > 64.0f / 255.0f - 1e-6f && drawn_fog < 64.0f / 255.0f + 1e-6f,
          "the inline vertex's fog: %u draws, %f", draws, drawn_fog);
    cls->method(d, cls, 0, 0, 0xd14, 0x1042); /* secondary: 4 floats */
    cls->method(d, cls, 0, 0, 0xdfc, 1);
    for (unsigned i = 0; i < 4; i++)
        cls->method(d, cls, 0, 0, 0x1800 + 4 * i, float_word(i == 3 ? 0.375f : 0));
    for (unsigned i = 0; i < 4; i++)
        cls->method(d, cls, 0, 0, 0x1810 + 4 * i, float_word(i < 2 ? 8.0f : i == 3 ? 1.0f
                                                                                   : 0));
    cls->method(d, cls, 0, 0, 0xdfc, 0);
    CHECK(draws == 2 && drawn_fog == 0.375f, "the fourth float of a secondary: %u draws, %f", draws, drawn_fog);
    free(d);
}

/* Whether a line was drawn between (x0, y0) and (x1, y1), either way round. */
static void
draw_triangle(nv_t *d, const nv_class_t *cls)
{
    static const float corners[3][2] = {
        { 2,  2  },
        { 40, 2  },
        { 2,  40 }
    };
    cls->method(d, cls, 0, 0, 0xdfc, 5);
    for (unsigned v = 0; v < 3; v++) {
        cls->method(d, cls, 0, 0, 0xc18, float_word(corners[v][0]));
        cls->method(d, cls, 0, 0, 0xc1c, float_word(corners[v][1]));
        cls->method(d, cls, 0, 0, 0xc20, 0);
        cls->method(d, cls, 0, 0, 0xc24, float_word(1.0f));
    }
    cls->method(d, cls, 0, 0, 0xdfc, 0);
}

static int
clipped_by(const gfx3d_clip_rect_t *rect)
{
    for (unsigned i = 0; i < drawn.clip_rects; i++)
        if (!memcmp(&drawn.clip_rect[i], rect, sizeof(*rect)))
            return 1;
    return 0;
}

/* The window clip rectangles (envytools' MthdCelsiusClipRectHoriz and Vert): a write to rectangle i sets rectangles i
   to 7, a value with bits outside the two 12-bit fields or with its first edge past its second stores nothing, and
   PGRAPH keeps the eight at 400F00h and 400F20h. Edges are signed, from pixel 2048 on, the second one inclusive, and
   VIEWPORT_CLIP_MODE 1 makes the rectangles exclude. */
static void
test_window_clip(void)
{
    nv_t                  *d    = calloc(1, sizeof(nv_t));
    const nv_class_t      *cls  = &nv15_celsius_class;
    static const nv_chip_t chip = { .celsius_blend_mask = 0xffffffff };
    const nv10_celsius_t  *c    = &d->graph.celsius.current;
    d->chip                     = &chip;
    cls->method(d, cls, 0, 0, 0x3e8, 1);
    cls->method(d, cls, 0, 0, 0x2c0, 0x08170808); /* pixels 8-23 */
    cls->method(d, cls, 0, 0, 0x2e0, 0x08130804); /* 4-19 */
    cls->method(d, cls, 0, 0, 0x2c8, 0x08270818); /* rectangles 2-7: 24-39 */
    cls->method(d, cls, 0, 0, 0x2c4, 0x08000820); /* left past right */
    cls->method(d, cls, 0, 0, 0x2cc, 0x18000800); /* a bit outside the fields */
    CHECK(c->viewport_clip[0][0] == 0x08170808 && c->viewport_clip[0][1] == 0x08170808 && c->viewport_clip[0][7] == 0x08270818 && c->viewport_clip[1][7] == 0x08130804,
          "rectangles i to 7: horizontal %08x %08x %08x, vertical 7 %08x", c->viewport_clip[0][0],
          c->viewport_clip[0][1], c->viewport_clip[0][7], c->viewport_clip[1][7]);
    draw_triangle(d, cls);
    const gfx3d_clip_rect_t first = { 8, 4, 24, 20, 0 }, second = { 24, 4, 40, 20, 0 };
    CHECK(drawn.clip_rects == 2 && clipped_by(&first) && clipped_by(&second), "the two rectangles include: %u",
          drawn.clip_rects);
    cls->method(d, cls, 0, 0, 0x2b4, 1);
    draw_triangle(d, cls);
    const gfx3d_clip_rect_t excluded = { 8, 4, 24, 20, 1 };
    CHECK(drawn.clip_rects == 2 && clipped_by(&excluded), "mode 1 excludes: %u", drawn.clip_rects);

    d->graph.ctx_control = 0x10010100;
    nv10_celsius_register_write(d, 0xf04, 0x07ff0800); /* only rectangle 1 */
    CHECK(c->viewport_clip[0][1] == 0x07ff0800 && c->viewport_clip[0][2] == 0x08270818 && nv10_celsius_register_read(d, 0xf3c, 1) == 0x08130804,
          "400F04h is rectangle 1 alone: %08x %08x", c->viewport_clip[0][1], c->viewport_clip[0][2]);
    free(d);

    /* eight different rectangles all clip */
    d       = calloc(1, sizeof(nv_t));
    d->chip = &chip;
    cls->method(d, cls, 0, 0, 0x3e8, 1);
    for (unsigned i = 0; i < 8; i++)
        cls->method(d, cls, 0, 0, 0x2c0 + 4 * i, (0x810u + i) << 16 | (0x800u + i));
    cls->method(d, cls, 0, 0, 0x2e0, 0x08130804);
    draw_triangle(d, cls);
    CHECK(drawn.clip_rects == 8, "eight different rectangles: %u", drawn.clip_rects);
    free(d);
}

static int
drawn_line(float x0, float y0, float x1, float y1)
{
    for (unsigned i = 0; i < drawn_lines; i++) {
        const float *e = drawn_ends[i];
        if ((e[0] == x0 && e[1] == y0 && e[2] == x1 && e[3] == y1) || (e[0] == x1 && e[1] == y1 && e[2] == x0 && e[3] == y0))
            return 1;
    }
    return 0;
}

/* In the LINE polygon mode a quad draws its four sides, not the diagonal its triangles share, and a POLYGON its own
   edges, not the fan's: the last fan triangle waits for END to draw its closing edge. */
static void
test_polygon_outline(void)
{
    nv_t                  *d             = calloc(1, sizeof(nv_t));
    const nv_class_t      *cls           = &nv10_celsius_class;
    static const nv_chip_t chip          = { .celsius_blend_mask = 0xffffffff };
    static const float     corners[5][2] = {
        { 10, 10 },
        { 40, 10 },
        { 50, 30 },
        { 30, 50 },
        { 10, 40 }
    };
    d->chip = &chip;
    cls->method(d, cls, 0, 0, 0x3e8, 1); /* pretransformed vertices */
    for (unsigned i = 0; i < 4; i++) {
        cls->method(d, cls, 0, 0, 0x440 + 4 * i, float_word(1.0f));                 /* bypass scale */
        cls->method(d, cls, 0, 0, 0x450 + 4 * i, float_word(i < 2 ? -2048.0f : 0)); /* bypass offset */
    }
    cls->method(d, cls, 0, 0, 0x398, float_word(65536.0f)); /* DEPTH_RANGE far */
    cls->method(d, cls, 0, 0, 0x38c, 0x1b01);               /* POLYGON_MODE LINE, both faces */
    cls->method(d, cls, 0, 0, 0x390, 0x1b01);
    cls->method(d, cls, 0, 0, 0xcec, 1); /* EDGEFLAG */
    static const unsigned primitives[2] = { 8, 10 }, counts[2] = { 4, 5 };
    for (unsigned p = 0; p < 2; p++) {
        cls->method(d, cls, 0, 0, 0xdfc, primitives[p]);
        draws = drawn_lines = 0;
        for (unsigned v = 0; v < counts[p]; v++) {
            cls->method(d, cls, 0, 0, 0xc18, float_word(corners[v][0]));
            cls->method(d, cls, 0, 0, 0xc1c, float_word(corners[v][1]));
            cls->method(d, cls, 0, 0, 0xc20, 0);
            cls->method(d, cls, 0, 0, 0xc24, float_word(1.0f));
        }
        if (p)
            CHECK(draws == 2, "a POLYGON holds its last triangle until END: %u draws", draws);
        cls->method(d, cls, 0, 0, 0xdfc, 0);
        unsigned sides = 0;
        for (unsigned v = 0; v < counts[p]; v++)
            sides += drawn_line(corners[v][0], corners[v][1], corners[(v + 1) % counts[p]][0],
                                corners[(v + 1) % counts[p]][1]);
        CHECK(drawn_lines == counts[p] && sides == counts[p], "primitive %u: %u lines, %u of them sides", primitives[p],
              drawn_lines, sides);
    }
    free(d);
}

/* The constant blend factors, BLEND codes 0Ch-0Fh (GL's CONSTANT_COLOR 8001h to ONE_MINUS_CONSTANT_ALPHA 8004h at
   0344h/0348h, as the 5.32 GL ICD sends glBlendFunc's), weigh by BLEND_COLOR (034Ch), A8R8G8B8. */
static void
test_constant_blend(void)
{
    nv10_celsius_raster_t raster;
    nv10_celsius_draw_t   draw;
    memset(&raster, 0, sizeof(raster));
    raster.color_mask  = 0x01010101;
    raster.blend_color = 0x80ff4000;
    raster.blend       = NV10_CELSIUS_BLEND_ENABLE | NV10_CELSIUS_BLEND_ADD | 12u << 4 | 15u << 8;
    CHECK(nv10_celsius_translate(&raster, 5, 16, 0, &draw) && draw.state.blend_src == GFX3D_BLEND_CONST_COLOR && draw.state.blend_dst == GFX3D_BLEND_INV_CONST_ALPHA && draw.state.blend_color == 0x80ff4000,
          "codes 0Ch and 0Fh: %d %d, constant %08x", draw.state.blend_src, draw.state.blend_dst, draw.state.blend_color);
    raster.blend = NV10_CELSIUS_BLEND_ENABLE | NV10_CELSIUS_BLEND_ADD | 13u << 4 | 14u << 8;
    CHECK(nv10_celsius_translate(&raster, 5, 16, 0, &draw) && draw.state.blend_src == GFX3D_BLEND_INV_CONST_COLOR && draw.state.blend_dst == GFX3D_BLEND_CONST_ALPHA,
          "codes 0Dh and 0Eh: %d %d", draw.state.blend_src, draw.state.blend_dst);
}

/* Polygon offset (0330h-0338h enables, 0384h factor, 0388h units), as nvSetCelsiusMiscState sends D3D's ZBIAS 16:
   factor -4 on the triangle's greater depth step, units -16 stored depth steps. A polygon's triangles take it under
   the FILL enable, its outline under LINE, the factor on the polygon's own depth step, as glPolygonOffset offsets a
   polygon drawn as lines; a line primitive never. */
static void
test_polygon_offset(void)
{
    nv_t                  *d    = calloc(1, sizeof(nv_t));
    const nv_class_t      *cls  = &nv10_celsius_class;
    static const nv_chip_t chip = { .celsius_blend_mask = 0xffffffff };
    d->chip                     = &chip;
    cls->method(d, cls, 0, 0, 0x3e8, 1);
    for (unsigned i = 0; i < 4; i++) {
        cls->method(d, cls, 0, 0, 0x440 + 4 * i, float_word(1.0f));
        cls->method(d, cls, 0, 0, 0x450 + 4 * i, float_word(i < 2 ? -2048.0f : 0));
    }
    cls->method(d, cls, 0, 0, 0x398, float_word(65536.0f));
    cls->method(d, cls, 0, 0, 0x384, float_word(-4.0f));
    cls->method(d, cls, 0, 0, 0x388, float_word(-16.0f));
    cls->method(d, cls, 0, 0, 0x338, 1);
    draw_triangle(d, cls);
    CHECK(drawn.depth_slope_bias == -4.0f && drawn.depth_bias == -16, "FILL: slope %g, bias %d",
          (double) drawn.depth_slope_bias, drawn.depth_bias);
    cls->method(d, cls, 0, 0, 0x38c, 0x1b01);
    cls->method(d, cls, 0, 0, 0x390, 0x1b01);
    cls->method(d, cls, 0, 0, 0xcec, 1);
    draw_triangle(d, cls);
    CHECK(drawn.depth_bias == 0, "an outline without the LINE enable: bias %d", drawn.depth_bias);
    cls->method(d, cls, 0, 0, 0x334, 1);
    draw_triangle(d, cls);
    CHECK(drawn.depth_bias == -16, "an outline under LINE: bias %d", drawn.depth_bias);
    /* a sloped triangle's outline, its depth 0, 30000 and 0 */
    cls->method(d, cls, 0, 0, 0xdfc, 5);
    for (unsigned v = 0; v < 3; v++) {
        cls->method(d, cls, 0, 0, 0xc18, float_word(v == 1 ? 40.0f : 2.0f));
        cls->method(d, cls, 0, 0, 0xc1c, float_word(v == 2 ? 40.0f : 2.0f));
        cls->method(d, cls, 0, 0, 0xc20, float_word(v == 1 ? 30000.0f : 0.0f));
        cls->method(d, cls, 0, 0, 0xc24, float_word(1.0f));
    }
    cls->method(d, cls, 0, 0, 0xdfc, 0);
    const float slope = gfx3d_depth_slope_of(&drawn_primitive.vertex[0][0], &drawn_primitive.vertex[1][0],
                                             &drawn_primitive.vertex[2][0]);
    CHECK(drawn_primitive.kind == NV10_CELSIUS_LINE && drawn_primitive.count == 3 && slope > 0.0f && drawn.depth_slope == slope && drawn.depth_slope_bias == -4.0f,
          "a sloped outline takes its polygon's step: %g, want %g", (double) drawn.depth_slope, (double) slope);
    cls->method(d, cls, 0, 0, 0xdfc, 2);
    for (unsigned v = 0; v < 2; v++) {
        cls->method(d, cls, 0, 0, 0xc18, float_word(v ? 30.0f : 4.0f));
        cls->method(d, cls, 0, 0, 0xc1c, float_word(8.0f));
        cls->method(d, cls, 0, 0, 0xc20, 0);
        cls->method(d, cls, 0, 0, 0xc24, float_word(1.0f));
    }
    cls->method(d, cls, 0, 0, 0xdfc, 0);
    CHECK(drawn.depth_bias == 0 && drawn.depth_slope_bias == 0.0f && drawn.depth_slope == 0.0f,
          "a line primitive: bias %d", drawn.depth_bias);
    free(d);
}

/* Class 56h's triangle over (0, 0), (16, 0), (0, 16) in bypass, at depth `z` of the Z16 zeta's range and RHW `rhw`,
   drawn through gfx3d into `vram`, the 64 x 64 R5G6B5 target with its zeta at 32 KB that the stubs describe. */
static void
draw_depth_triangle(nv_t *d, const nv_class_t *cls, uint8_t *vram, float z, float rhw)
{
    static const float corners[3][2] = {
        { 0,  0  },
        { 16, 0  },
        { 0,  16 }
    };
    const gfx3d_memory_t memory = { vram, 65536 };
    cls->method(d, cls, 0, 0, 0xdfc, 5);
    for (unsigned v = 0; v < 3; v++) {
        cls->method(d, cls, 0, 0, 0xc18, float_word(corners[v][0]));
        cls->method(d, cls, 0, 0, 0xc1c, float_word(corners[v][1]));
        cls->method(d, cls, 0, 0, 0xc20, float_word(z * 65535.0f));
        cls->method(d, cls, 0, 0, 0xc24, float_word(rhw));
    }
    cls->method(d, cls, 0, 0, 0xdfc, 0);
    gfx3d_draw_triangle(&memory, &drawn, &drawn_triangle[0], &drawn_triangle[1], &drawn_triangle[2], 0.5f);
}

/* The W buffer: CONFIG (0290h) bit 16, which 30.82's Direct3D state sends for D3DZB_USEW. It sets CONFIG_A bit 23
   (envytools' MthdCelsiusConfig), as the NV10 translation of 54h's CONTROL bit 23, Z_PERSPECTIVE_ENABLE, does
   (MthdEmuD3D56Control), so the depth is 1/RHW as there: W in unsigned fixed point over the zeta's range, held to 1.
   On a Z16 zeta held at its greatest, under LESS with Z writes, a triangle at depth 0.75 and RHW 4, then one at
   depth 0.125 and RHW 2: by W the first one's 0.25 stays in front, by Z the second one draws. */
static uint16_t
w_buffer_zeta(int w)
{
    static uint8_t         vram[65536];
    nv_t                  *d    = calloc(1, sizeof(nv_t));
    const nv_class_t      *cls  = &nv10_celsius_class;
    static const nv_chip_t chip = { .celsius_blend_mask = 0xffffffff };
    uint16_t               zeta;
    d->chip = &chip;
    memset(vram, 0xff, sizeof(vram));
    cls->method(d, cls, 0, 0, 0x3e8, 1);
    for (unsigned i = 0; i < 4; i++) {
        cls->method(d, cls, 0, 0, 0x440 + 4 * i, float_word(1.0f));
        cls->method(d, cls, 0, 0, 0x450 + 4 * i, float_word(i < 2 ? -2048.0f : 0));
    }
    cls->method(d, cls, 0, 0, 0x398, float_word(65536.0f));
    cls->method(d, cls, 0, 0, 0x2c0, 0x083f0800); /* the window clip: pixels 0-63 */
    cls->method(d, cls, 0, 0, 0x2e0, 0x083f0800);
    cls->method(d, cls, 0, 0, 0x290, 0x00100000u | (uint32_t) w << 16);
    cls->method(d, cls, 0, 0, 0x30c, 1);
    cls->method(d, cls, 0, 0, 0x354, 0x201); /* LESS */
    cls->method(d, cls, 0, 0, 0x35c, 1);
    draw_depth_triangle(d, cls, vram, 0.75f, 4.0f);
    draw_depth_triangle(d, cls, vram, 0.125f, 2.0f);
    memcpy(&zeta, &vram[32768 + 1 * 128 + 1 * 2], sizeof(zeta));
    free(d);
    return zeta;
}

static void
test_w_buffer(void)
{
    uint16_t zeta = w_buffer_zeta(1);
    CHECK(drawn.depth_source == GFX3D_DEPTH_W_FIXED && zeta == 0x3fff, "W buffer: source %d, zeta %04x",
          (int) drawn.depth_source, zeta);
    zeta = w_buffer_zeta(0);
    CHECK(drawn.depth_source == GFX3D_DEPTH_Z && zeta == 0x1fff, "by Z: source %d, zeta %04x", (int) drawn.depth_source,
          zeta);
}

/* LINE_SMOOTH_ENABLE (0320h) and POLYGON_SMOOTH_ENABLE (0324h) smooth lines and polygons through gfx3d; POINT_SMOOTH
   (031Ch), where Direct3D sends POINTSPRITEENABLE, does not. */
static void
test_smoothing(void)
{
    static const struct {
        uint32_t method, data;
        uint8_t  smooth;
    } steps[] = {
        { 0x320, 1, GFX3D_SMOOTH_LINES                         },
        { 0x324, 1, GFX3D_SMOOTH_LINES | GFX3D_SMOOTH_POLYGONS },
        { 0x31c, 1, GFX3D_SMOOTH_LINES | GFX3D_SMOOTH_POLYGONS },
        { 0x320, 0, GFX3D_SMOOTH_POLYGONS                      },
        { 0x324, 0, 0                                          },
    };
    nv_t                  *d    = calloc(1, sizeof(nv_t));
    const nv_class_t      *cls  = &nv10_celsius_class;
    static const nv_chip_t chip = { .celsius_blend_mask = 0xffffffff };
    d->chip                     = &chip;
    cls->method(d, cls, 0, 0, 0x3e8, 1);
    for (unsigned i = 0; i < 4; i++) {
        cls->method(d, cls, 0, 0, 0x440 + 4 * i, float_word(1.0f));
        cls->method(d, cls, 0, 0, 0x450 + 4 * i, float_word(i < 2 ? -2048.0f : 0));
    }
    cls->method(d, cls, 0, 0, 0x398, float_word(65536.0f));
    for (unsigned i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
        cls->method(d, cls, 0, 0, steps[i].method, steps[i].data);
        draw_triangle(d, cls);
        CHECK(drawn.smooth == steps[i].smooth, "%03Xh = %u: smooth %u, want %u", steps[i].method, steps[i].data,
              drawn.smooth, steps[i].smooth);
    }
    free(d);
}

/* TEX_FORMAT wrap modes 1-5 (Mesa's nv10_state_tex.c: GL_REPEAT, GL_MIRRORED_REPEAT, GL_CLAMP_TO_EDGE,
   GL_CLAMP_TO_BORDER, GL_CLAMP): 5 clamps the coordinate to the map like 3, the border colour aside. */
static void
test_wrap_modes(void)
{
    static const gfx3d_wrap_t wraps[] = { GFX3D_WRAP_REPEAT, GFX3D_WRAP_MIRROR, GFX3D_WRAP_CLAMP, GFX3D_WRAP_CLAMP,
                                          GFX3D_WRAP_CLAMP };
    for (unsigned mode = 1; mode <= 5; mode++) {
        nv10_celsius_raster_t raster;
        nv10_celsius_draw_t   draw;
        memset(&raster, 0, sizeof(raster));
        raster.color_mask           = 0x00010101;
        raster.texture[0].format    = (5u << 7) | (1u << 12) | (1u << 16) | (1u << 20) | (mode << 24) | (mode << 28);
        raster.texture[0].control_a = 1u << 30;
        raster.texture[0].filter    = (1u << 24) | (1u << 28);
        raster.combiner.enabled     = 1;
        raster.combiner.final[0]    = 8;
        CHECK(nv10_celsius_translate(&raster, 5, 16, 1, &draw) && draw.state.texture[0].wrap_s == wraps[mode - 1] && draw.state.texture[0].wrap_t == wraps[mode - 1],
              "wrap mode %u: %d, %d", mode, draw.state.texture[0].wrap_s, draw.state.texture[0].wrap_t);
    }
}

/* TEX_ENABLE MIN_LOD (29:26; D3DSAMP_MAXMIPLEVEL, GL_TEXTURE_MIN_LOD), as GL_TEXTURE_MIN_LOD clamps the level of
   detail before the magnify filter is chosen: a draw magnifying a 4x4 grey, 2x2 red-green-blue-white, 1x1 yellow chain
   with a nearest minify and a linear magnify filter samples grey at MIN_LOD 0, level 1's red texel unfiltered at
   MIN_LOD 1, and the last level at MIN_LOD 5. */
static void
test_min_lod(void)
{
    static const uint16_t texels[] = { 0x8410, 0x8410, 0x8410, 0x8410, 0x8410, 0x8410, 0x8410, 0x8410, 0x8410,
                                       0x8410, 0x8410, 0x8410, 0x8410, 0x8410, 0x8410, 0x8410, 0xf800, 0x07e0,
                                       0x001f, 0xffff, 0xffe0 };
    static const struct {
        unsigned min_lod;
        float    clamp;
        uint16_t pixel;
    } cases[] = {
        { 0, 0.0f, 0x8410 },
        { 1, 1.0f, 0xf800 },
        { 5, 2.0f, 0xffe0 }
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        static uint8_t        vram[8192];
        const gfx3d_memory_t  memory = { vram, sizeof(vram) };
        nv10_celsius_raster_t raster;
        nv10_celsius_draw_t   draw;
        memset(vram, 0, sizeof(vram));
        memcpy(&vram[2048], texels, sizeof(texels));
        memset(&raster, 0, sizeof(raster));
        raster.color_mask               = 0x00010101;
        raster.texture[0].format        = (5u << 7) | (3u << 12) | (2u << 16) | (2u << 20) | (1u << 24) | (1u << 28);
        raster.texture[0].control_a     = (1u << 30) | (cases[i].min_lod << 26) | (15u << 14);
        raster.texture[0].filter        = (3u << 24) | (2u << 28);
        raster.combiner.enabled         = 1;
        raster.combiner.final[0]        = 8; /* D = texture 0 */
        const int              drawable = nv10_celsius_translate(&raster, 5, 16, 1, &draw);
        const gfx3d_texture_t *texture  = &draw.state.texture[0];
        CHECK(drawable && texture->levels == 3 && texture->log2_width == 2 && draw.texture_offset[0][0] == 0 && texture->min_lod == cases[i].clamp,
              "MIN_LOD %u: %u levels, log2 width %u, first at %u, clamp %g", cases[i].min_lod, texture->levels,
              texture->log2_width, draw.texture_offset[0][0], (double) texture->min_lod);
        gfx3d_state_t *st      = &draw.state;
        st->color_buffer.pitch = 64;
        st->clip_right = st->clip_bottom = 32;
        for (unsigned level = 0; level < st->texture[0].levels; level++)
            st->texture[0].level_offset[level] = 2048 + draw.texture_offset[0][level];
        gfx3d_vertex_t v[3];
        memset(v, 0, sizeof(v));
        const float corners[3][2] = {
            { 0,  0  },
            { 16, 0  },
            { 0,  16 }
        };
        for (unsigned k = 0; k < 3; k++) {
            v[k].x             = corners[k][0];
            v[k].y             = corners[k][1];
            v[k].attr.tex[0].s = corners[k][0] / 64;
            v[k].attr.tex[0].t = corners[k][1] / 64;
            v[k].attr.z        = 0.5f;
            v[k].attr.tex[0].w = 1.0f;
        }
        gfx3d_draw_triangle(&memory, st, &v[0], &v[1], &v[2], 0.5f);
        const uint16_t pixel = vram[2 * 64 + 2 * 2] | (vram[2 * 64 + 2 * 2 + 1] << 8);
        CHECK(pixel == cases[i].pixel, "MIN_LOD %u sampled %04x, want %04x", cases[i].min_lod, pixel, cases[i].pixel);
    }
}

/* Unit 0's texture word that `method` writes. */
static const uint32_t *
texture_word(const nv10_celsius_texture_t *texture, unsigned method)
{
    switch ((method - 0x218) >> 3) {
        case 0:
            return &texture->offset;
        case 1:
            return &texture->format;
        case 2:
            return &texture->control_a;
        case 3:
            return &texture->control_b;
        case 4:
            return &texture->control_c;
        case 5:
            return &texture->size;
        case 6:
            return &texture->filter;
        default:
            return &texture->palette;
    }
}

/* The texture words take only the values envytools' hwtest found PGRAPH takes (MthdCelsiusTexOffset to TexPalette,
   is_valid_val): another is a data error (the stub takes nv_pgraph_data_valid's word for it) and stores nothing.
   TEX_FORMAT stores a level count past the larger side's as that side's count. */
static void
test_texture_data_errors(void)
{
    static const struct {
        unsigned method;
        uint32_t good, bad;
    } words[] = {
        { 0x218, 0x00000100, 0x00000240 }, /* offset: 128-byte aligned */
        { 0x250, 0x00000041, 0x00000002 }, /* palette: bits 5:1 clear */
        { 0x220, 0x111112d1, 0x111116d1 }, /* format: code 0Dh */
        { 0x220, 0x111112d1, 0x111112d3 }, /* format: DMA 3 */
        { 0x220, 0x111112d1, 0x111112c1 }, /* format: bits 4:3 0 */
        { 0x220, 0x111112d1, 0x111102d1 }, /* format: no level */
        { 0x220, 0x111112d1, 0x611112d1 }, /* format: wrap 6 */
        { 0x220, 0x111112d1, 0x111c12d1 }, /* format: height past 2048 */
        { 0x220, 0x111112d5, 0x111212d5 }, /* format: a cube map not square */
        { 0x220, 0x331218d1, 0x111218d1 }, /* format: a rectangle code with repeat */
        { 0x220, 0x331218d1, 0x331228d1 }, /* format: a rectangle code with two levels */
        { 0x220, 0x111112d1, 0x11111cd1 }, /* format: code 19h, class 99h only */
        { 0x228, 0x40000000, 0x40000020 }, /* control A: bit 5 */
        { 0x230, 0x00080000, 0x00000000 }, /* pitch: 0 */
        { 0x230, 0x00080000, 0x00090001 }, /* pitch: bits 15:0 */
        { 0x240, 0x00040002, 0x00030002 }, /* size: bit 16 */
        { 0x240, 0x00040002, 0x00040000 }, /* size: height 0 */
        { 0x248, 0x22000000, 0x22002001 }, /* filter: bit 13 */
        { 0x248, 0x22000000, 0x32000000 }, /* filter: magnify 3 */
    };
    nv_t                         *d       = calloc(1, sizeof(nv_t));
    const nv_class_t             *cls     = &nv15_celsius_class;
    static const nv_chip_t        chip    = { .celsius_blend_mask = 0xffffffff };
    const nv10_celsius_texture_t *texture = &d->graph.celsius.current.raster.texture[0];
    d->chip                               = &chip;
    for (unsigned i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
        const uint32_t *stored = texture_word(texture, words[i].method);
        cls->method(d, cls, 0, 0, words[i].method, words[i].good);
        const uint32_t before = *stored;
        CHECK(before == (words[i].good & (words[i].method == 0x220 ? 0xffffffd6u : 0xffffffffu)),
              "%03xh %08x is taken: %08x", words[i].method, words[i].good, before);
        cls->method(d, cls, 0, 0, words[i].method, words[i].bad);
        CHECK(*stored == before, "%03xh %08x is a data error storing nothing: %08x", words[i].method, words[i].bad,
              *stored);
    }
    cls->method(d, cls, 0, 0, 0x220, 0x111152d1);
    CHECK(((texture->format >> 12) & 15) == 2, "five levels of a 2x2 map store two: %08x", texture->format);
    cls->method(d, cls, 0, 0, 0x220, 0x113142d1);
    CHECK(((texture->format >> 12) & 15) == 4, "four levels of a 2x8 map stay: %08x", texture->format);
    free(d);
}

int
main(void)
{
    test_refused_starts();
    test_short_attributes();
    test_secondary_fog();
    test_texture_memory();
    test_translate();
    test_logic_op();
    test_target_formats();
    test_rectangular();
    test_eight_bit_formats();
    test_lod_bias();
    test_texture_key();
    test_texture_palette();
    test_cube_map();
    test_levels();
    test_min_lod();
    test_wrap_modes();
    test_dxt();
    test_translate_once();
    test_polygon_outline();
    test_polygon_offset();
    test_w_buffer();
    test_smoothing();
    test_constant_blend();
    test_window_clip();
    test_texture_data_errors();
    test_context_load();
    test_open_primitive();
    test_pipe_map();
    test_bundle_words();
    test_raster_words();
    test_one_pipe();
    if (failures)
        fprintf(stderr, "%d failures\n", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
