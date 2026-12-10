/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the NVIDIA NV4 Direct3D classes 54h and 55h on gfx3d:
 *          the gfx3d state their methods translate to, class 55h's two
 *          combiner stages on the register combiner, and translating
 *          again only when the state changed.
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

/* What the class reaches besides gfx3d: a 64 x 64 target and textures at 4096, and the draws it makes. */
static uint32_t       surface_format = 5 << 8;
static uint32_t       object[5]      = { 0x02000000 };
static gfx3d_state_t  drawn;
static unsigned       draws;
static uint8_t        vram[1 << 16];
static gfx3d_memory_t memory = { vram, sizeof(vram) };

void
pclog(const char *fmt, ...)
{
    (void) fmt;
}

uint32_t
nv_ramin_readl(nv_t *d, uint32_t offset)
{
    (void) d;
    (void) offset;
    return 0;
}

void
nv_bind_dma_aligned(nv_t *d, unsigned subchannel, unsigned slot, unsigned expected, uint32_t instance)
{
    (void) d;
    (void) subchannel;
    (void) slot;
    (void) expected;
    (void) instance;
}

void
nv_bind_surface_3d(nv_t *d, unsigned subchannel, int nv10, uint32_t instance)
{
    (void) d;
    (void) subchannel;
    (void) nv10;
    (void) instance;
}

void
nv_pgraph_data_error(nv_t *d)
{
    (void) d;
}

int
nv_pgraph_data_valid(nv_t *d, int valid)
{
    (void) d;
    (void) valid;
    return 1;
}

/* The Celsius registers the GeForce 256 family's legacy classes keep their state in, 400E00h-400FFCh, as a store. */
static uint32_t celsius_registers[0x80];

uint32_t
nv10_celsius_register_read(nv_t *d, uint32_t addr, int completes)
{
    (void) d;
    (void) completes;
    return celsius_registers[((addr - 0xe00) >> 2) & 0x7f];
}

void
nv10_celsius_register_write(nv_t *d, uint32_t addr, uint32_t value)
{
    (void) d;
    celsius_registers[((addr - 0xe00) >> 2) & 0x7f] = value;
}

void
nv_pgraph_error(nv_t *d, uint32_t source)
{
    (void) d;
    (void) source;
}

uint32_t
nv_pgraph_vertex_valid(const nv_t *d)
{
    (void) d;
    return 0;
}

void
nv_pgraph_set_vertex_valid(nv_t *d, uint32_t clear, uint32_t set)
{
    (void) d;
    (void) clear;
    (void) set;
}

uint32_t
nv_pgraph_valid2(nv_t *d)
{
    (void) d;
    return 0;
}

void
nv_pgraph_set_valid2(nv_t *d, uint32_t clear, uint32_t set)
{
    (void) d;
    (void) clear;
    (void) set;
}

/* The XY vertex RAM and MISC words, as PGRAPH's XY module keeps them. */
int32_t *
nv_xy_vertex(nv_t *d, unsigned index)
{
    return d->graph.xy.vertex[index & 0x1f];
}

uint32_t
nv_xy_misc32(const nv_t *d, unsigned index)
{
    return d->graph.xy.misc32[index];
}

void
nv_xy_set_misc32(nv_t *d, unsigned index, uint32_t value)
{
    d->graph.xy.misc32[index] = value;
}

uint32_t
nv_xy_misc24(const nv_t *d, unsigned index)
{
    return d->graph.xy.misc24[index];
}

void
nv_xy_set_misc24(nv_t *d, unsigned index, uint32_t value)
{
    d->graph.xy.misc24[index] = value & 0xffffff;
}

unsigned
nv_xy_clip_status(const nv_t *d, const nv_class_t *cls, unsigned axis, int32_t coordinate)
{
    (void) d;
    (void) cls;
    (void) axis;
    (void) coordinate;
    return 0;
}

void
nv_xy_set_status(nv_t *d, const nv_class_t *cls, unsigned axis, unsigned index, int carry, int out, int overflow,
                 unsigned status)
{
    (void) d;
    (void) cls;
    (void) axis;
    (void) index;
    (void) carry;
    (void) out;
    (void) overflow;
    (void) status;
}

uint32_t *
nv_pgraph_object(nv_t *d, unsigned subchannel)
{
    (void) d;
    (void) subchannel;
    return object;
}

uint32_t
nv_surface_formats(const nv_t *d)
{
    (void) d;
    return surface_format;
}

const uint8_t nv3_context_slots_d3d0[3];

uint32_t
nv_surface_type(const nv_t *d)
{
    (void) d;
    return 1;
}

int
nv_ctx_can_draw(nv_t *d, uint32_t context_a, uint32_t bound, uint32_t valid, unsigned format)
{
    (void) d;
    (void) valid;
    return (context_a & bound) && format;
}

void
nv_ctx_clip_3d(const nv_t *d, int32_t clip[4])
{
    (void) d;
    clip[0] = clip[1] = 0;
    clip[2] = clip[3] = 64;
}

int
nv_target_surfaces(const nv_t *d, unsigned type, unsigned color_bytes, unsigned depth_bytes, const int32_t clip[4],
                   nv4_triangle_target_t *target)
{
    (void) d;
    (void) type;
    (void) depth_bytes;
    memset(target, 0, sizeof(*target));
    target->color_pitch  = 64 * color_bytes;
    target->depth_offset = 32768;
    target->depth_pitch  = 64 * color_bytes;
    target->color_format = (surface_format >> 8) & 15;
    target->left         = clip[0];
    target->top          = clip[1];
    target->right        = clip[2];
    target->bottom       = clip[3];
    return 1;
}

/* With dma_texture set, the texture's DMA object lies in system memory (`system`), as XP's in-box TNT driver puts
   Direct3D textures in a paged PCI object when AGP is not available; as the real nv_target_texture, such a texture
   needs a target that takes DMA textures. */
static int     dma_texture;
static uint8_t system_memory[4096];
static uint8_t fetched[4096];

int
nv_target_texture(nv_t *d, unsigned subchannel, unsigned unit, unsigned binding, uint32_t offset,
                  nv4_triangle_target_t *target)
{
    (void) d;
    (void) subchannel;
    (void) binding;
    if (dma_texture) {
        if (!target->dma_textures)
            return 0;
        target->texture_offset[unit] = offset;
        target->texture_bytes[unit]  = sizeof(system_memory) - offset;
        target->texture_dma[unit]    = 0x14b8;
        return 1;
    }
    target->texture_offset[unit] = 16384 + offset;
    target->texture_bytes[unit]  = 16384;
    return 1;
}

int
nv_dma_load(nv_t *d, unsigned instance, nv_dma_t *dma)
{
    (void) d;
    memset(dma, 0, sizeof(*dma));
    dma->object = instance << 4;
    dma->target = 2;
    return instance == 0x14b8;
}

int
nv_dma_read(nv_t *d, const nv_dma_t *dma, uint64_t offset, uint8_t *dest, unsigned size)
{
    (void) d;
    (void) dma;
    if (offset + size > sizeof(system_memory))
        return 0;
    memcpy(dest, system_memory + offset, size);
    return 1;
}

void
nv_gfx3d_note_target(nv_t *d, const nv4_triangle_target_t *target)
{
    (void) d;
    (void) target;
}

/* The vertices of the last triangle drawn. */
static gfx3d_vertex_t drawn_vertices[3];

gfx3d_coverage_t
nv_gfx3d_draw(nv_t *d, const gfx3d_state_t *state, const gfx3d_vertex_t vertices[3], float pixel_center)
{
    const gfx3d_coverage_t none = { 0, 0 };
    (void) d;
    drawn = *state;
    memcpy(drawn_vertices, vertices, sizeof(drawn_vertices));
    draws++;
    gfx3d_draw_triangle(&memory, state, &vertices[0], &vertices[1], &vertices[2], pixel_center);
    return none;
}

void
nv_gfx3d_charge_draw(nv_t *d, const gfx3d_state_t *state, gfx3d_coverage_t covered)
{
    (void) d;
    (void) state;
    (void) covered;
}

/* NV3's class 17h shares the file; these tests do not draw with it. */
static uint32_t nv3_registers[0x800];

uint32_t
nv3_pgraph_get(const nv_t *d, uint32_t reg)
{
    (void) d;
    return nv3_registers[(reg & 0x1fff) >> 2];
}

uint32_t *
nv3_pgraph_reg(nv_t *d, uint32_t reg)
{
    (void) d;
    return &nv3_registers[(reg & 0x1fff) >> 2];
}

int
nv3_prep_draw(nv_t *d, uint32_t required, int noclip, uint32_t clear_after)
{
    (void) d;
    (void) required;
    (void) noclip;
    (void) clear_after;
    return 0;
}

nv_2d_rect_t
nv3_clip_bounds(const nv_t *d, int canvas_only)
{
    (void) d;
    (void) canvas_only;
    return (nv_2d_rect_t) { 0, 0, 0, 0 };
}

nv3_dma_t
nv3_dma_object(nv_t *d, uint32_t instance)
{
    (void) d;
    return (nv3_dma_t) { .instance = instance };
}

int
nv3_dma_translate(nv_t *d, const nv3_dma_t *dma, uint32_t offset, int write, uint32_t *address, int *vram)
{
    (void) d;
    (void) dma;
    (void) offset;
    (void) write;
    (void) address;
    (void) vram;
    return 0;
}

unsigned
nv3_dma_target(const nv3_dma_t *dma)
{
    (void) dma;
    return NV_DMA_TARGET_VRAM;
}

void
nv3_dma_read(nv_t *d, const nv3_dma_t *dma, uint32_t offset, uint8_t *dest, uint32_t size)
{
    (void) d;
    (void) dma;
    (void) offset;
    memset(dest, 0, size);
}

uint64_t
nv_gfx3d_triangle_pixels(const gfx3d_state_t *state, const gfx3d_vertex_t vertices[3])
{
    (void) state;
    (void) vertices;
    return 0;
}

void
nv3_pgraph_charge(nv_t *d, uint64_t engine_cycles, uint64_t vram_bytes, uint32_t unit)
{
    (void) d;
    (void) engine_cycles;
    (void) vram_bytes;
    (void) unit;
}

uint8_t *
nv_gfx3d_texture_fetch(nv_t *d, uint32_t size)
{
    (void) d;
    return size <= sizeof(fetched) ? fetched : NULL;
}

const gfx3d_memory_t *
nv_gfx3d_texture_staged(nv_t *d, unsigned unit, uint32_t size, uint64_t *id)
{
    static gfx3d_memory_t staged;
    (void) d;
    (void) unit;
    staged = (gfx3d_memory_t) { fetched, size };
    *id    = 1;
    return &staged;
}

void
nv_gfx3d_texture_from(nv_t *d, unsigned unit, const gfx3d_memory_t *memory, unsigned target)
{
    (void) d;
    (void) unit;
    (void) memory;
    (void) target;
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

static uint32_t
float_word(float value)
{
    uint32_t word;
    memcpy(&word, &value, sizeof(word));
    return word;
}

/* A device of the TNT family (`celsius` 0), or of the GeForce family, whose PGRAPH runs the legacy classes on
   Celsius. */
static nv_t *
new_device(int celsius)
{
    static nv_chip_t chips[2] = { { .celsius = 0 }, { .celsius = 1 } };
    nv_t            *d        = calloc(1, sizeof(nv_t));
    d->chip                   = &chips[celsius != 0];
    memset(celsius_registers, 0, sizeof(celsius_registers));
    return d;
}

/* Every field of CONTROL, BLEND and a texture's FORMAT and FILTER, on a R5G6B5 target. */
static void
test_translate_dx5(void)
{
    nv4_triangle_state_t state;
    nv_d3d_draw_t        draw;
    memset(&state, 0, sizeof(state));
    state.control           = 0x80 | (5u << 8) | 0x1000 | 0x4000 | (4u << 16) | 0x400000 | 0x1000000 | (1u << 20);
    state.blend             = 2 | (1u << 6) | 0x100 | 0x1000 | 0x10000 | 0x100000 | (5u << 24) | (6u << 28);
    state.fog               = 0xff123456;
    state.texture[0].format = 1 | (6u << 8) | (3u << 12) | (3u << 16) | (2u << 20) | (2u << 24) | (3u << 28);
    state.texture[0].filter = (0xf0u << 16) | (5u << 24) | (2u << 28);
    CHECK(nv_d3d_translate(&state, 5, 1, 0, &draw), "a DX5 state draws");
    const gfx3d_state_t *st = &draw.state;
    CHECK(st->color_format == GFX3D_FMT_RGB565 && st->depth_bits == 16, "format %d depth %u", st->color_format,
          st->depth_bits);
    CHECK(st->alpha_test && st->alpha_ref == 0x80 && st->alpha_func == GFX3D_CMP_GREATER, "alpha test");
    CHECK(st->depth_test && st->depth_write && st->depth_func == GFX3D_CMP_LESS_EQUAL, "depth");
    CHECK(st->dither && !st->gouraud && st->perspective && st->specular && st->fog && st->fog_color == 0x123456,
          "shading");
    CHECK(st->blend && st->blend_src == GFX3D_BLEND_SRC_ALPHA && st->blend_dst == GFX3D_BLEND_INV_SRC_ALPHA, "blend");
    CHECK(st->textures == 1 && st->texture_function == GFX3D_TEX_MODULATE && !st->register_combine, "texture");
    const gfx3d_texture_t *t = &st->texture[0];
    CHECK(t->format == GFX3D_FMT_ARGB8888 && t->log2_width == 3 && t->log2_height == 2 && t->levels == 3,
          "texture format %d %ux%u, %u levels", t->format, t->log2_width, t->log2_height, t->levels);
    CHECK(t->layout == GFX3D_LAYOUT_COMPACT_MORTON && t->wrap_s == GFX3D_WRAP_MIRROR && t->wrap_t == GFX3D_WRAP_CLAMP,
          "texture layout and wraps");
    CHECK(t->min_filter == GFX3D_FILTER_NEAREST && t->mag_filter == GFX3D_FILTER_LINEAR && t->mip_filter == GFX3D_MIP_LINEAR && t->lod_bias == -2.0f, "texture filters, LOD bias F0h -2: %g",
          t->lod_bias);
    CHECK(draw.texture_bytes[0] == (32 + 8 + 2) * 4 && draw.texture_offset[0][1] == 128 && draw.texture_offset[0][2] == 160,
          "texture levels: %u bytes", draw.texture_bytes[0]);
    CHECK(t->key[0].func == GFX3D_CMP_NEVER, "no color key");

    state.blend = (state.blend & ~15u) | 9;
    CHECK(!nv_d3d_translate(&state, 5, 1, 0, &draw), "texture function 9 does not draw");
    CHECK(nv_d3d_translate(&state, 5, 0, 0, &draw), "untextured, the texture function does not matter");
    CHECK(!nv_d3d_translate(&state, 0xd, 0, 0, &draw), "Y32 does not draw");
    CHECK(nv_d3d_translate(&state, 1, 0, 0, &draw) && draw.state.color_format == GFX3D_FMT_B8 && draw.state.depth_bits == 24, "Y8, which only a register write sets, draws as Celsius B8 with 24-bit depth");
    CHECK(nv_d3d_translate(&state, 0xc, 0, 0, &draw) && draw.state.depth_bits == 24 && draw.state.color_format == GFX3D_FMT_ARGB8888, "A8R8G8B8 draws with 24-bit depth");
}

/* FORMAT's texel origins, ORIGIN_ZOH (5:4) for nearest and ORIGIN_FOH (7:6) for bilinear: CORNER (2), which NVIDIA's
   drivers send, keeps gfx3d's grid, CENTER (1) moves it half a texel; with mixed filters the magnify filter's decides.
   PGRAPH keeps the corner bits 5 and 7 alone, so 0, which 48h's CONFIG gives ZOH and FOH, is centred. */
static void
test_texel_origins(void)
{
    static const struct {
        uint32_t origins, minify, magnify;
        float    offset;
    } cases[] = {
        { 0xa0, 1, 1, 0.0f },
        { 0xa0, 2, 2, 0.0f },
        { 0x50, 1, 1, 0.5f },
        { 0x50, 2, 2, 0.5f },
        { 0x90, 1, 1, 0.5f },
        { 0x90, 6, 2, 0.0f },
        { 0x60, 3, 1, 0.0f },
        { 0x60, 2, 2, 0.5f },
        { 0x90, 2, 1, 0.5f },
        { 0x00, 1, 1, 0.5f },
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        nv4_triangle_state_t state;
        nv_d3d_draw_t        draw;
        memset(&state, 0, sizeof(state));
        state.texture[0].format = 1 | cases[i].origins | (5u << 8) | (1u << 12) | (2u << 16) | (2u << 20) | (1u << 24) | (1u << 28);
        state.texture[0].filter = (cases[i].minify << 24) | (cases[i].magnify << 28);
        state.blend             = 2; /* MODULATE */
        CHECK(nv_d3d_translate(&state, 5, 1, 0, &draw) && draw.state.texture[0].texel_offset == cases[i].offset,
              "origins %02x, filters %u/%u: texel offset %g", cases[i].origins, cases[i].minify, cases[i].magnify,
              draw.state.texture[0].texel_offset);
    }
}

/* X1A7R8G8B8 targets (SURFACE_FORMAT 9 and 0Ah) draw their colour into the low 24 bits and keep the top byte, the
   X bit and a 7-bit alpha gfx3d has no format for, in either class. */
static void
test_translate_x1a7(void)
{
    nv4_triangle_state_t state;
    nv_d3d_draw_t        draw;
    memset(&state, 0, sizeof(state));
    state.control = 0x1fu << 25;
    for (uint32_t format = 9; format <= 0xa; format++)
        for (int multitexture = 0; multitexture < 2; multitexture++)
            CHECK(nv_d3d_translate(&state, format, 0, multitexture, &draw) == 1 && draw.state.color_format == GFX3D_FMT_XRGB8888 && draw.state.depth_bits == 24 && draw.state.color_write_mask == 0x00ffffff,
                  "format %x, class %s: write mask %08x", format, multitexture ? "55h" : "54h",
                  draw.state.color_write_mask);
    state.control = 0x18u << 25;
    nv_d3d_translate(&state, 0xa, 0, 1, &draw);
    CHECK(draw.state.color_write_mask == 0x0000ffff, "55h writes green and blue: %08x", draw.state.color_write_mask);
}

/* FORMAT bit 2 keys texels equal to COLOR_KEY_VALUE in the texture's format, which nothing past its bytes matches. */
static void
test_color_key(void)
{
    nv4_triangle_state_t state;
    nv_d3d_draw_t        draw;
    memset(&state, 0, sizeof(state));
    state.blend             = 2;
    state.texture[0].format = 4 | (5u << 8);
    state.key               = 0xf81f;
    CHECK(nv_d3d_translate(&state, 5, 1, 0, &draw), "keyed texture draws");
    CHECK(draw.state.texture[0].key[0].func == GFX3D_CMP_EQUAL && draw.state.texture[0].key[0].key == 0xffff00ff,
          "R5G6B5 key %08x", draw.state.texture[0].key[0].key);
    state.key = 0x1f81f;
    nv_d3d_translate(&state, 5, 1, 0, &draw);
    CHECK(draw.state.texture[0].key[0].func == GFX3D_CMP_NEVER, "a key past 16 bits never matches");
}

/* Class 55h's combiner on the register combiner and its write mask. */
static void
test_translate_dx6(void)
{
    nv4_triangle_state_t state;
    nv_d3d_draw_t        draw;
    memset(&state, 0, sizeof(state));
    state.combine_color[0]  = (5u << 2) | ((3u << 2) << 8) | ((2u << 2 | 1) << 16) | ((4u << 2 | 2) << 24) | (7u << 29);
    state.combine_alpha[1]  = (4u << 2) | (3u << 29);
    state.combine_constant  = 0x80402010;
    state.control           = (0xau << 26);
    state.texture[1].format = 2 | (5u << 8);
    CHECK(nv_d3d_translate(&state, 5, 2, 1, &draw), "a DX6 state draws");
    const gfx3d_register_combiner_t *rc = &draw.state.register_combiner;
    CHECK(draw.state.register_combine && rc->precision == GFX3D_RC_UNSIGNED && rc->stages == 2, "two unsigned stages");
    CHECK(rc->stage[0].rgb.a.reg == GFX3D_RC_TEXTURE0 && rc->stage[0].rgb.b.reg == GFX3D_RC_PRIMARY && rc->stage[0].rgb.c.reg == GFX3D_RC_CONSTANT0 && rc->stage[0].rgb.c.mapping == GFX3D_RC_UNSIGNED_INVERT && rc->stage[0].rgb.d.reg == GFX3D_RC_TEXTURE0 && rc->stage[0].rgb.d.alpha, "stage 0 operands, PREVIOUS texture 0");
    CHECK(rc->stage[0].rgb.scale == GFX3D_RC_SCALE_TWO && rc->stage[0].rgb.bias && rc->stage[0].rgb.sum_out == GFX3D_RC_SPARE0,
          "stage 0 operation");
    CHECK(rc->stage[1].alpha.a.reg == GFX3D_RC_SPARE0 && rc->stage[1].alpha.a.alpha && rc->stage[1].alpha.scale == GFX3D_RC_SCALE_FOUR,
          "stage 1 reads the result so far");
    CHECK(rc->constant[0] == 0x80402010, "constant");
    CHECK(draw.state.color_write_mask == 0xf81f, "R and B written: %08x", draw.state.color_write_mask);
    CHECK(draw.state.textures == 2 && draw.state.texture[0].memory && draw.state.texture[1].format == GFX3D_FMT_RGB565,
          "unit 1 alone keeps its stage, unit 0 reads 0");
}

/* Class 55h's stencil test (CONTROL1) and operations (CONTROL2) on a 32-bit target's Z24S8 zeta, the depth in bits
   31:8 and the stencil in 7:0 as nvClear2 fills it, written under CONTROL0 bit 25. A 16-bit target's Z16 holds no
   stencil. */
static void
test_translate_stencil(void)
{
    nv4_triangle_state_t state;
    nv_d3d_draw_t        draw;
    const gfx3d_state_t *st = &draw.state;
    memset(&state, 0, sizeof(state));
    state.control           = 0x3eu << 24;
    state.stencil_func      = 1 | (4u << 4) | (0x81u << 8) | (0x7fu << 16) | (0xfeu << 24);
    state.stencil_operation = 3 | (7u << 4) | (6u << 8);
    CHECK(nv_d3d_translate(&state, 0xc, 0, 1, &draw) == 1, "a stencil test draws");
    CHECK(st->depth_bits == 24 && st->depth_shift == 8 && st->stencil_shift == 0, "Z24S8: depth shift %u",
          st->depth_shift);
    CHECK(st->stencil_test && st->stencil_func == GFX3D_CMP_LESS_EQUAL && st->stencil_ref == 0x81 && st->stencil_mask == 0x7f && st->stencil_write_mask == 0xfe, "stencil test");
    CHECK(st->stencil_fail == GFX3D_STENCIL_REPLACE && st->stencil_depth_fail == GFX3D_STENCIL_INCR_WRAP && st->stencil_pass == GFX3D_STENCIL_INVERT, "stencil operations");
    state.control &= ~(1u << 25);
    nv_d3d_translate(&state, 0xc, 0, 1, &draw);
    CHECK(st->stencil_test && !st->stencil_write_mask, "CONTROL0 bit 25 clear writes no stencil");
    nv_d3d_translate(&state, 5, 0, 1, &draw);
    CHECK(!st->stencil_test && st->depth_bits == 16 && st->depth_shift == 0, "Z16 has no stencil");
    nv_d3d_translate(&state, 0xc, 1, 0, &draw);
    CHECK(!st->stencil_test, "class 54h has no stencil");
}

/* The combiner of NV4's two stages, channel by channel: (a * b + c * d + 127) / 255, less 128 and scaled as the
   operation says, held to 0 to 255. PREVIOUS is texture 0 in stage 0 and stage 0's result in stage 1. MAP 5 takes
   c * d alone when PREVIOUS's alpha is at least 128, else a * b; MAP 6 takes 255 less the held sum. */
static uint32_t
reference_combiner(const uint32_t alpha[2], const uint32_t color[2], uint32_t constant, uint32_t primary, uint32_t tex0,
                   uint32_t tex1)
{
    uint32_t sources[7] = { 0, 0, constant, primary, tex0, tex0, tex1 };
    for (unsigned stage = 0; stage < 2; stage++) {
        uint32_t out = 0;
        for (unsigned channel = 0; channel < 4; channel++) {
            const uint32_t word  = channel == 3 ? alpha[stage] : color[stage];
            const unsigned shift = channel == 3 ? 24 : 16 - 8 * channel;
            int            values[4];
            for (unsigned i = 0; i < 4; i++) {
                const unsigned operand = (word >> (i * 8)) & (i == 3 ? 31 : 255);
                const unsigned source  = operand >> 2;
                const uint32_t value   = (source < 7 ? sources[source] : 0) ^ ((operand & 1) ? 0xffffffffu : 0);
                values[i]              = (channel == 3 || (operand & 2)) ? value >> 24 : (value >> shift) & 255;
            }
            const unsigned operation = word >> 29;
            const int      bias      = (operation == 4 || operation == 7) ? -128 : 0;
            const int      scale     = operation == 3 ? 4 : (operation == 2 || operation == 7) ? 2
                                                                                               : 1;
            const int      ab = (values[0] * values[1] + 127) / 255, cd = (values[2] * values[3] + 127) / 255;
            int            sum = operation == 5 ? (sources[4] >> 24 >= 128 ? cd : ab) : (values[0] * values[1] + values[2] * values[3] + 127) / 255;
            sum                = (sum + bias) * scale;
            sum                = sum < 0 ? 0 : sum > 255 ? 255
                                                         : sum;
            out |= (uint32_t) (operation == 6 ? 255 - sum : sum) << shift;
        }
        sources[4] = out;
    }
    return sources[4];
}

static uint32_t
next(uint32_t *seed)
{
    *seed ^= *seed << 13;
    *seed ^= *seed >> 17;
    *seed ^= *seed << 5;
    return *seed;
}

/* The first pixel of `state` drawn on an A8R8G8B8 target from a diffuse colour and 1x1 A8R8G8B8 textures, unit 0
   alone in class 54h and both in 55h; 1 when the state translates. */
static int
draw_pixel(nv4_triangle_state_t *state, int multitexture, uint32_t primary, uint32_t tex0, uint32_t tex1,
           uint32_t *pixel)
{
    nv_d3d_draw_t draw;
    state->texture[0].format = state->texture[1].format = 6u << 8;
    if (nv_d3d_translate(state, 0xc, multitexture ? 3 : 1, multitexture, &draw) <= 0)
        return 0;
    memcpy(&vram[16384], &tex0, 4);
    memcpy(&vram[16388], &tex1, 4);
    gfx3d_state_t *st      = &draw.state;
    st->color_buffer.pitch = 256;
    st->clip_right = st->clip_bottom = 4;
    st->texture[0].level_offset[0]   = 16384;
    st->texture[1].level_offset[0]   = 16388;
    gfx3d_vertex_t v[3];
    memset(v, 0, sizeof(v));
    for (unsigned k = 0; k < 3; k++) {
        v[k].attr.r      = (primary >> 16) & 255;
        v[k].attr.g      = (primary >> 8) & 255;
        v[k].attr.b      = primary & 255;
        v[k].attr.a      = primary >> 24;
        v[k].attr.tex[0] = v[k].attr.tex[1] = (gfx3d_coord_t) { 0.5f, 0.5f, 1.0f };
    }
    v[1].x = 4.0f;
    v[2].y = 4.0f;
    memset(vram, 0, 1024);
    gfx3d_draw_triangle(&memory, st, &v[0], &v[1], &v[2], 0.5f);
    memcpy(pixel, vram, 4);
    return 1;
}

/* A class 55h combiner program's pixel under BLEND `blend`, every colour written. */
static int
combiner_pixel_blend(uint32_t blend, const uint32_t alpha[2], const uint32_t color[2], uint32_t constant,
                     uint32_t primary, uint32_t tex0, uint32_t tex1, uint32_t *pixel)
{
    nv4_triangle_state_t state;
    memset(&state, 0, sizeof(state));
    memcpy(state.combine_alpha, alpha, sizeof(state.combine_alpha));
    memcpy(state.combine_color, color, sizeof(state.combine_color));
    state.combine_constant = constant;
    state.control          = 0x3cu << 24;
    state.blend            = blend;
    return draw_pixel(&state, 1, primary, tex0, tex1, pixel);
}

/* The same, MASK_BIT MSB. */
static int
combiner_pixel(const uint32_t alpha[2], const uint32_t color[2], uint32_t constant, uint32_t primary, uint32_t tex0,
               uint32_t tex1, uint32_t *pixel)
{
    return combiner_pixel_blend(0x20, alpha, color, constant, primary, tex0, tex1, pixel);
}

/* Class 54h DECALMASK (5) and MODULATEMASK (6) with mask bit MSB, as 3.68's DX5 state sends them (BLEND low byte
   A0h): where the texel alpha's MSB is clear the diffuse colour, where set the texel or its product with the
   diffuse colour; the alpha is the diffuse alpha. With mask bit LSB (BLEND low byte 90h) the texel alpha's lowest
   bit selects (rnndb nv4_3d.xml MASK_BIT). */
static void
test_mask_functions(void)
{
    static const struct {
        unsigned blend;
        uint32_t texel, pixel;
    } cases[] = {
        { 0xa5, 0x80ff8000, 0x40ff8000 },
        { 0xa5, 0x7fff8000, 0x40ffff00 },
        { 0xa6, 0x80ff8000, 0x40ff8000 },
        { 0xa6, 0xffff8040, 0x40ff8000 },
        { 0xa6, 0x7fff8000, 0x40ffff00 },
        { 0x95, 0x01ff8000, 0x40ff8000 },
        { 0x95, 0xfeff8000, 0x40ffff00 },
        { 0x96, 0x01ff8000, 0x40ff8000 },
        { 0x96, 0xfeff8000, 0x40ffff00 },
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        nv4_triangle_state_t state;
        uint32_t             pixel = 0;
        memset(&state, 0, sizeof(state));
        state.blend = cases[i].blend;
        CHECK(draw_pixel(&state, 0, 0x40ffff00, cases[i].texel, 0, &pixel) && pixel == cases[i].pixel,
              "BLEND %02x, texel %08x: %08x, expected %08x", cases[i].blend, cases[i].texel, pixel, cases[i].pixel);
    }
}

/* Pixels of random combiner programs on 1x1 textures match the reference. */
static void
test_combiner_pixels(void)
{
    uint32_t seed   = 0x2545f491;
    unsigned differ = 0;
    for (unsigned i = 0; i < 2000; i++) {
        uint32_t alpha[2], color[2], pixel;
        for (unsigned stage = 0; stage < 2; stage++) {
            alpha[stage] = next(&seed);
            color[stage] = next(&seed);
        }
        const uint32_t constant = next(&seed), primary = next(&seed), tex0 = next(&seed), tex1 = next(&seed);
        if (!combiner_pixel(alpha, color, constant, primary, tex0, tex1, &pixel))
            continue;
        const uint32_t expected = reference_combiner(alpha, color, constant, primary, tex0, tex1);
        if (pixel != expected && differ++ < 5)
            CHECK(0, "program %u: %08x, expected %08x", i, pixel, expected);
    }
    CHECK(!differ, "%u combiner pixels differ", differ);
}

/* D3DTOP_SUBTRACT as both drivers' nvSetMultiTextureHardwareState builds it, C508050Dh: MAP 6 of the inverted
   diffuse and TFACTOR gives diffuse less TFACTOR. A stage 1 mux then selects on that stage's MAP 6 alpha. */
static void
test_combiner_complement(void)
{
    const uint32_t alpha[2] = { 0x2404050c, 0x24040510 }, color[2] = { 0xc508050d, 0x24040510 };
    uint32_t       pixel = 0;
    CHECK(combiner_pixel(alpha, color, 0x00204080, 0x80c08040, 0, 0, &pixel) && pixel == 0x80a04000,
          "diffuse less TFACTOR: %08x", pixel);
    /* stage 0's alpha, MAP 6 of the inverted diffuse alpha, is the diffuse alpha: 40h selects a * b (texture 0), C0h
       c * d (texture 1) */
    const uint32_t mux_alpha[2] = { 0xc404050d, 0x24040510 }, mux_color[2] = { 0x24040510, 0xa5180514 };
    CHECK(combiner_pixel(mux_alpha, mux_color, 0, 0x40000000, 0x00ff0000, 0x0000ff00, &pixel) && (pixel & 0xffffff) == 0xff0000, "complemented alpha 40h selects a * b: %08x", pixel);
    CHECK(combiner_pixel(mux_alpha, mux_color, 0, 0xc0000000, 0x00ff0000, 0x0000ff00, &pixel) && (pixel & 0xffffff) == 0x00ff00, "complemented alpha C0h selects c * d: %08x", pixel);
    /* MASK_BIT LSB: the alpha's lowest bit selects */
    CHECK(combiner_pixel_blend(0x10, mux_alpha, mux_color, 0, 0x41000000, 0x00ff0000, 0x0000ff00, &pixel) && (pixel & 0xffffff) == 0x00ff00, "LSB, complemented alpha 41h selects c * d: %08x", pixel);
    CHECK(combiner_pixel_blend(0x10, mux_alpha, mux_color, 0, 0xc0000000, 0x00ff0000, 0x0000ff00, &pixel) && (pixel & 0xffffff) == 0xff0000, "LSB, complemented alpha C0h selects a * b: %08x", pixel);
}

/* A draw translates the state again only when it or the target's format changed, whatever changed it: a method, or a
   write of its register, as a resource manager's context load makes. */
static void
test_translate_once(void)
{
    nv_t             *d             = new_device(0);
    const nv_class_t *cls           = &nv_d3d5_class;
    const float       corners[3][2] = {
        { 0,  0  },
        { 32, 0  },
        { 0,  32 }
    };
    for (unsigned v = 0; v < 3; v++) {
        cls->method(d, cls, 0, 0, 0x400 + v * 32, float_word(corners[v][0]));
        cls->method(d, cls, 0, 0, 0x404 + v * 32, float_word(corners[v][1]));
    }
    cls->method(d, cls, 0, 0, 0x314, 0x40u | (1u << 20)); /* ALPHA_REF 40h, no culling */
    draws = 0;
    CHECK(cls->method(d, cls, 0, 0, 0x600, 0x210) == 1 && draws == 1 && drawn.alpha_ref == 0x40, "first draw");
    /* behind the state's back: the translation is kept while the state stays */
    d->graph.d3d.draw.state.alpha_ref = 0x11;
    cls->method(d, cls, 0, 0, 0x600, 0x210);
    CHECK(draws == 2 && drawn.alpha_ref == 0x11, "an unchanged state translates again: alpha ref %02x",
          drawn.alpha_ref);
    cls->method(d, cls, 0, 0, 0x420, float_word(1.0f));
    cls->method(d, cls, 0, 0, 0x600, 0x210);
    CHECK(drawn.alpha_ref == 0x11, "a vertex is not state");
    cls->method(d, cls, 0, 0, 0x314, 0x60u | (1u << 20));
    cls->method(d, cls, 0, 0, 0x600, 0x210);
    CHECK(drawn.alpha_ref == 0x60, "CONTROL translates again: alpha ref %02x", drawn.alpha_ref);
    nv4_d3d_register_write(d, 0x818, 0x70u | (1u << 20)); /* CONFIG, as a context load writes it */
    cls->method(d, cls, 0, 0, 0x600, 0x210);
    CHECK(drawn.alpha_ref == 0x70, "CONFIG written translates again: alpha ref %02x", drawn.alpha_ref);
    d->graph.d3d.draw.state.alpha_ref = 0x11;
    surface_format                    = 0xc << 8;
    cls->method(d, cls, 0, 0, 0x600, 0x210);
    CHECK(drawn.alpha_ref == 0x70 && drawn.color_format == GFX3D_FMT_ARGB8888, "a new target format translates again");
    surface_format = 5 << 8;
    free(d);
}

/* A class 55h triangle under an ALWAYS stencil test that replaces draws, its reference written below the depth it
   keeps; a second pass under NOTEQUAL to that reference draws nothing there. */
static void
test_stencil_draw(void)
{
    nv_t             *d             = new_device(0);
    const nv_class_t *cls           = &nv_d3d6_class;
    const float       corners[3][2] = {
        { 0, 0 },
        { 8, 0 },
        { 0, 8 }
    };
    uint32_t zeta  = 0xabcdef00, pixel;
    surface_format = 0xc << 8;
    memset(vram, 0, sizeof(vram));
    for (unsigned i = 0; i < 64 * 64; i++)
        memcpy(&vram[32768 + 4 * i], &zeta, sizeof(zeta));
    for (unsigned v = 0; v < 3; v++) {
        cls->method(d, cls, 0, 0, 0x400 + v * 0x28, float_word(corners[v][0]));
        cls->method(d, cls, 0, 0, 0x404 + v * 0x28, float_word(corners[v][1]));
        cls->method(d, cls, 0, 0, 0x40c + v * 0x28, float_word(1.0f));
        cls->method(d, cls, 0, 0, 0x410 + v * 0x28, 0xff00ff00);
        cls->method(d, cls, 0, 0, 0x424 + v * 0x28, 0); /* V1, which stores the vertex */
    }
    cls->method(d, cls, 0, 0, 0x320, 0x2404050c); /* diffuse alpha and colour */
    cls->method(d, cls, 0, 0, 0x324, 0x2404050c);
    cls->method(d, cls, 0, 0, 0x32c, 0x24040510);
    cls->method(d, cls, 0, 0, 0x330, 0x24040510);
    cls->method(d, cls, 0, 0, 0x33c, (0x3eu << 24) | (1u << 20)); /* stencil and colour writes, no culling */
    cls->method(d, cls, 0, 0, 0x340, 0xffff5a81);                 /* ALWAYS, reference 5Ah */
    cls->method(d, cls, 0, 0, 0x344, 0x311);                      /* KEEP, KEEP, REPLACE */
    draws = 0;
    CHECK(cls->method(d, cls, 0, 0, 0x540, 0x210) == 1 && draws == 1, "the stencil pass draws: %u", draws);
    memcpy(&zeta, &vram[32768 + (1 * 64 + 1) * 4], sizeof(zeta));
    CHECK(zeta == 0xabcdef5a, "stencil 5Ah below depth ABCDEFh: %08x", zeta);
    for (unsigned v = 0; v < 3; v++) {
        cls->method(d, cls, 0, 0, 0x410 + v * 0x28, 0xffff0000);
        cls->method(d, cls, 0, 0, 0x424 + v * 0x28, 0);
    }
    cls->method(d, cls, 0, 0, 0x340, 0xffff5a61); /* NOTEQUAL 5Ah */
    cls->method(d, cls, 0, 0, 0x540, 0x210);
    memcpy(&pixel, &vram[(1 * 64 + 1) * 4], sizeof(pixel));
    CHECK((pixel & 0xffffff) == 0x00ff00, "NOTEQUAL to the stencil draws nothing: %08x", pixel);
    surface_format = 5 << 8;
    free(d);
}

/* The red pixels of a class 54h triangle from (0, 0) to (16, 0) and (0, 16) on a 4x1 (or with `v`, 1x4) A8R8G8B8
   texture green in texels 0 and 3 and red in 1 and 2, its U (V) coordinates 0.875, 0.125 and 0.875, under FORMAT
   address mode `address` and WRAPU (WRAPV) `cylindrical`. */
static unsigned
cylindrical_red(int v, unsigned address, int cylindrical)
{
    static const uint32_t texels[4]     = { 0xff00ff00, 0xffff0000, 0xffff0000, 0xff00ff00 };
    static const float    corners[3][3] = {
        { 0,  0,  0.875f },
        { 16, 0,  0.125f },
        { 0,  16, 0.875f }
    };
    nv_t             *d     = new_device(0);
    const nv_class_t *cls   = &nv_d3d5_class;
    const unsigned    shift = v ? 28 : 24;
    unsigned          red   = 0;
    memset(vram, 0, 64 * 64 * 4);
    memcpy(&vram[16384], texels, sizeof(texels));
    surface_format = 0xc << 8;
    for (unsigned i = 0; i < 3; i++) {
        cls->method(d, cls, 0, 0, 0x400 + i * 32, float_word(corners[i][0]));
        cls->method(d, cls, 0, 0, 0x404 + i * 32, float_word(corners[i][1]));
        cls->method(d, cls, 0, 0, 0x40c + i * 32, float_word(1.0f));
        cls->method(d, cls, 0, 0, 0x418 + i * 32, float_word(v ? 0.5f : corners[i][2]));
        cls->method(d, cls, 0, 0, 0x41c + i * 32, float_word(v ? corners[i][2] : 0.5f));
    }
    /* DMA A, A8R8G8B8, one level, 4x1 or 1x4, the other axis wrapping */
    cls->method(d, cls, 0, 0, 0x308, 1 | (6u << 8) | (1u << 12) | (2u << (v ? 20 : 16)) | (1u << (v ? 24 : 28)) | (address << shift) | ((unsigned) cylindrical << (shift + 3)));
    cls->method(d, cls, 0, 0, 0x310, 1);        /* DECAL */
    cls->method(d, cls, 0, 0, 0x314, 1u << 20); /* no culling */
    cls->method(d, cls, 0, 0, 0x600, 0x210);
    for (unsigned y = 0; y < 16; y++)
        for (unsigned x = 0; x + y < 15; x++) {
            uint32_t pixel;
            memcpy(&pixel, &vram[(y * 64 + x) * 4], sizeof(pixel));
            red += (pixel & 0xffffff) == 0xff0000;
        }
    surface_format = 5 << 8;
    free(d);
    return red;
}

/* Cylindrical wrap, FORMAT bit 27 for U and 31 for V, as nvSetDX6TextureState sets them from D3DRENDERSTATE_WRAPU
   and WRAPV: between vertices a coordinate takes the short way round, 0.875 to 0.125 through 1.0, and the triangle
   samples green alone. NV10 keeps the bits only with that axis's address mode wrap (1). */
static void
test_cylindrical_wrap(void)
{
    for (int v = 0; v < 2; v++) {
        CHECK(cylindrical_red(v, 1, 0), "%c unwrapped crosses red", v ? 'V' : 'U');
        CHECK(!cylindrical_red(v, 1, 1), "%c cylindrical: %u red pixels", v ? 'V' : 'U', cylindrical_red(v, 1, 1));
        CHECK(cylindrical_red(v, 3, 1), "%c clamped ignores the bit", v ? 'V' : 'U');
    }
}

/* A class 54h triangle whose texture comes through a DMA object in system memory draws its texels. */
static void
test_dma_texture(void)
{
    nv_t             *d             = new_device(0);
    const nv_class_t *cls           = &nv_d3d5_class;
    const float       corners[3][2] = {
        { 0, 0 },
        { 8, 0 },
        { 0, 8 }
    };
    const uint32_t texel = 0xff00ff00;
    memcpy(system_memory + 0x200, &texel, sizeof(texel));
    memset(vram, 0, 64 * 64 * 4);
    surface_format = 0xc << 8;
    dma_texture    = 1;
    for (unsigned v = 0; v < 3; v++) {
        cls->method(d, cls, 0, 0, 0x400 + v * 32, float_word(corners[v][0]));
        cls->method(d, cls, 0, 0, 0x404 + v * 32, float_word(corners[v][1]));
        cls->method(d, cls, 0, 0, 0x40c + v * 32, float_word(1.0f));
        cls->method(d, cls, 0, 0, 0x418 + v * 32, float_word(0.5f));
        cls->method(d, cls, 0, 0, 0x41c + v * 32, float_word(0.5f));
    }
    cls->method(d, cls, 0, 0, 0x304, 0x200);
    cls->method(d, cls, 0, 0, 0x308, 1 | (6u << 8) | (1u << 12)); /* DMA A, A8R8G8B8, 1x1 */
    cls->method(d, cls, 0, 0, 0x310, 1);                          /* DECAL */
    cls->method(d, cls, 0, 0, 0x314, 1u << 20);                   /* no culling */
    draws = 0;
    CHECK(cls->method(d, cls, 0, 0, 0x600, 0x210) == 1 && draws == 1, "the triangle draws: %u", draws);
    uint32_t pixel;
    memcpy(&pixel, &vram[(1 * 64 + 1) * 4], sizeof(pixel));
    CHECK((pixel & 0xffffff) == 0x00ff00, "pixel %08x", pixel);
    dma_texture    = 0;
    surface_format = 5 << 8;
    free(d);
}

/* TLVERTEX on the TNT family (doc/hardware/nvidia-nv15-celsius.md, "Legacy fields" and "Legacy arithmetic on NV15";
   envytools hwtest/pgraph_class_d3d56.cc): SX and SY become signed 12.4 fixed point, truncated toward zero, below
   1/16 zero and held to -2048..2047.9375; TU, TV and RHW lose their low 6 bits; SZ stays. NV10's translation copies
   the floats. */
static void
test_tnt_vertices(void)
{
    static const float xs[3] = { 4000.0f, -3000.0f, 3.99f }, ys[3] = { 0.03f, 2.0f, -5.97f };
    static const float tnt_xs[3] = { 2047.9375f, -2048.0f, 3.9375f }, tnt_ys[3] = { 0.0f, 2.0f, -5.9375f };
    for (int celsius = 0; celsius < 2; celsius++) {
        nv_t             *d   = new_device(celsius);
        const nv_class_t *cls = &nv_d3d5_class;
        surface_format        = 0xc << 8;
        for (unsigned v = 0; v < 3; v++) {
            cls->method(d, cls, 0, 0, 0x400 + v * 32, float_word(xs[v]));
            cls->method(d, cls, 0, 0, 0x404 + v * 32, float_word(ys[v]));
            cls->method(d, cls, 0, 0, 0x408 + v * 32, 0x3f00003f);
            cls->method(d, cls, 0, 0, 0x40c + v * 32, 0x3f80003f);
            cls->method(d, cls, 0, 0, 0x418 + v * 32, 0x3e80007f);
            cls->method(d, cls, 0, 0, 0x41c + v * 32, 0xbf40003f);
        }
        cls->method(d, cls, 0, 0, 0x314, 1u << 20); /* no culling */
        draws = 0;
        cls->method(d, cls, 0, 0, 0x600, 0x210);
        CHECK(draws == 1, "%s: the triangle draws", celsius ? "NV10" : "TNT");
        for (unsigned v = 0; v < 3 && draws; v++) {
            const gfx3d_vertex_t *vertex = &drawn_vertices[v];
            const float           x = celsius ? xs[v] : tnt_xs[v], y = celsius ? ys[v] : tnt_ys[v];
            CHECK(vertex->x == x && vertex->y == y, "%s vertex %u: (%g, %g), expected (%g, %g)",
                  celsius ? "NV10" : "TNT", v, vertex->x, vertex->y, x, y);
            CHECK(float_word(vertex->attr.z) == 0x3f00003f, "SZ stays: %08x", float_word(vertex->attr.z));
            CHECK(float_word(vertex->attr.tex[0].s) == (celsius ? 0x3e80007fu : 0x3e800040u) && float_word(vertex->attr.tex[0].t) == (celsius ? 0xbf40003fu : 0xbf400000u) && float_word(vertex->attr.tex[0].w) == (celsius ? 0x3f80003fu : 0x3f800000u),
                  "%s TU, TV, RHW: %08x %08x %08x", celsius ? "NV10" : "TNT", float_word(vertex->attr.tex[0].s),
                  float_word(vertex->attr.tex[0].t), float_word(vertex->attr.tex[0].w));
        }
        surface_format = 5 << 8;
        free(d);
    }
}

/* Class 54h's two triangles over (0, 0), (16, 0), (0, 16) on a zeta held at its greatest value, under LESS with Z
   writes and Z format `format` (CONTROL bits 31:30) and, with `w`, bit 23: green at SZ 0.75 and RHW 4, then red at
   SZ 0.125 and RHW 2. Returns pixel (1, 1) and puts its zeta word in *zeta. */
static uint32_t
w_buffer_pixel(int celsius, uint32_t target, uint32_t format, int w, uint32_t *zeta)
{
    static const float corners[3][2] = {
        { 0,  0  },
        { 16, 0  },
        { 0,  16 }
    };
    static const struct {
        float    z, rhw;
        uint32_t color;
    } tris[2] = {
        { 0.75f,  4.0f, 0xff00ff00 },
        { 0.125f, 2.0f, 0xffff0000 }
    };
    nv_t             *d     = new_device(celsius);
    const nv_class_t *cls   = &nv_d3d5_class;
    const unsigned    bytes = target == 5 ? 2 : 4;
    uint32_t          pixel = 0;
    surface_format          = target << 8;
    memset(vram, 0, sizeof(vram));
    memset(&vram[32768], 0xff, 64 * 64 * bytes);
    cls->method(d, cls, 0, 0, 0x314, 0x4000 | (2u << 16) | (1u << 20) | 0x1000000 | (format << 30) | ((uint32_t) w << 23));
    for (unsigned t = 0; t < 2; t++) {
        for (unsigned v = 0; v < 3; v++) {
            cls->method(d, cls, 0, 0, 0x400 + v * 32, float_word(corners[v][0]));
            cls->method(d, cls, 0, 0, 0x404 + v * 32, float_word(corners[v][1]));
            cls->method(d, cls, 0, 0, 0x408 + v * 32, float_word(tris[t].z));
            cls->method(d, cls, 0, 0, 0x40c + v * 32, float_word(tris[t].rhw));
            cls->method(d, cls, 0, 0, 0x410 + v * 32, tris[t].color);
            cls->method(d, cls, 0, 0, 0x41c + v * 32, 0); /* V, which stores the vertex */
        }
        cls->method(d, cls, 0, 0, 0x600, 0x210);
    }
    *zeta = 0;
    memcpy(&pixel, &vram[(1 * 64 + 1) * bytes], bytes);
    memcpy(zeta, &vram[32768 + (1 * 64 + 1) * bytes], bytes);
    surface_format = 5 << 8;
    free(d);
    return pixel;
}

/* The W buffer, CONTROL bit 23 (Z_PERSPECTIVE), which nvSetDX6State and nvSetDx5TriangleState (XP 29.57; 3.68's DX5
   state) set for D3DZB_USEW: the depth is 1/RHW, which nvCalcRWFar's scale of RHW by the far W puts at 1 on the far
   plane, in unsigned fixed point over the zeta's range. The green triangle's W of 0.25 is nearer than the red one's
   0.5, so red fails LESS although its SZ is nearer. FLOAT (Z format 2), which the drivers send at 32 bpp, is stored
   in fixed point too: how the chip encodes it is not known. */
static void
test_w_buffer(void)
{
    for (int celsius = 0; celsius < 2; celsius++) {
        const char *chip = celsius ? "NV10" : "TNT";
        uint32_t    zeta, pixel;
        pixel = w_buffer_pixel(celsius, 5, 1, 1, &zeta);
        CHECK(pixel == 0x07e0 && zeta == 0x3fff, "%s Z16 W buffer: pixel %04x, zeta %04x", chip, pixel, zeta);
        pixel = w_buffer_pixel(celsius, 5, 1, 0, &zeta);
        CHECK(pixel == 0xf800 && zeta == 0x1fff, "%s Z16 by SZ: pixel %04x, zeta %04x", chip, pixel, zeta);
        pixel = w_buffer_pixel(celsius, 0xc, 2, 1, &zeta);
        CHECK((pixel & 0xffffff) == 0x00ff00 && zeta == 0x3fffffff, "%s Z24S8 FLOAT W buffer: pixel %08x, zeta %08x",
              chip, pixel, zeta);
        pixel = w_buffer_pixel(celsius, 0xc, 1, 1, &zeta);
        CHECK((pixel & 0xffffff) == 0x00ff00 && zeta == 0x3fffffff, "%s Z24S8 W buffer: pixel %08x, zeta %08x", chip,
              pixel, zeta);
    }
}

int
main(void)
{
    test_translate_dx5();
    test_color_key();
    test_translate_x1a7();
    test_translate_dx6();
    test_translate_stencil();
    test_combiner_pixels();
    test_combiner_complement();
    test_mask_functions();
    test_translate_once();
    test_dma_texture();
    test_stencil_draw();
    test_cylindrical_wrap();
    test_texel_origins();
    test_tnt_vertices();
    test_w_buffer();
    if (failures)
        fprintf(stderr, "%d failures\n", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
