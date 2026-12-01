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
static uint32_t      object[5];
static gfx3d_state_t drawn;
static unsigned      draws;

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
STUB(int, nv_bind_dma, (nv_t * d, unsigned s, unsigned slot, unsigned e, uint32_t i), 1)
STUB(uint8_t, nv_dma_bus_readb, (const nv_t *d, uint32_t a), 0)
STUB(int, nv_dma_load, (nv_t * d, unsigned i, nv_dma_t *dma), 1)
STUB(int, nv_dma_read, (nv_t * d, const nv_dma_t *dma, uint64_t o, uint8_t *dest, unsigned size), 1)
STUB(unsigned, nv_dma_span, (nv_t * d, const nv_dma_t *dma, uint64_t o, int w, uint32_t *a), 0)
STUB(const uint8_t *, nv_dma_system_ptr, (const nv_t *d, uint32_t a, unsigned l), NULL)
STUB(int, nv_gfx3d_deferred, (const nv_t *d), 0)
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
STUB(unsigned, nv_pgraph_channel, (const nv_t *d), 0)
STUB(uint32_t *, nv_pgraph_object, (nv_t * d, unsigned s), object)
STUB(uint32_t, nv_pgraph_valid, (const nv_t *d), 0xc)
STUB(uint32_t, nv_ramin_readl, (nv_t * d, uint32_t o), 0)
STUB(int, nv_surface_3d_format, (nv_t * d, uint32_t data), 1)
STUB(int, nv_surface_bind, (nv_t * d, unsigned s, unsigned e, unsigned m, uint32_t i), 1)
STUB(uint32_t, nv_surface_formats, (const nv_t *d), 5 << 8)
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
    target->texture_bytes[unit] = 65536;
    target->texture_dma[unit] = texture_dma;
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
nv_surface_set_pitch(nv_t *d, unsigned index, uint32_t pitch)
{
    (void) d;
    (void) index;
    (void) pitch;
}

void
nv_surface_set_offset(nv_t *d, unsigned index, uint32_t offset)
{
    (void) d;
    (void) index;
    (void) offset;
}

int
nv_target_surfaces(const nv_t *d, unsigned color_bytes, unsigned depth_bytes, const int32_t clip[4],
                   nv4_triangle_target_t *target)
{
    (void) d;
    (void) depth_bytes;
    (void) clip;
    memset(target, 0, sizeof(*target));
    target->color_pitch = target->depth_pitch = 64 * color_bytes;
    target->depth_offset = 32768;
    target->color_format = 5;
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
    (void) primitive;
    drawn = *state;
    draws++;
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
    nv10_celsius_draw_t draw;
    memset(&raster, 0, sizeof(raster));
    raster.depth_enable = raster.depth_write = 1;
    raster.depth_func = 0x203;
    raster.raster_enables = NV10_CELSIUS_STENCIL_ENABLE;
    raster.stencil[0] = 0x0f;
    raster.stencil[1] = 0x206;
    raster.stencil[2] = 0x80;
    raster.stencil[3] = 0xf0;
    raster.stencil[4] = 0x150a;
    raster.stencil[5] = 0x8507;
    raster.stencil[6] = 0x1e01;
    raster.alpha_enable = 1;
    raster.alpha_func = 0x204;
    raster.alpha_ref = 0x7f;
    raster.blend = NV10_CELSIUS_BLEND_ENABLE | NV10_CELSIUS_BLEND_ADD | (4u << 4) | (5u << 8);
    raster.fog_enable = 1;
    raster.fog_color = 0x00112233;
    raster.color_mask = 0x01000101;
    raster.specular = 1;
    CHECK(nv10_celsius_translate(&raster, 0xc, 24, 0, &draw), "the state draws");
    const gfx3d_state_t *st = &draw.state;
    CHECK(st->color_format == GFX3D_FMT_ARGB8888 && st->depth_bits == 24 && st->depth_shift == 8, "Z24S8");
    CHECK(st->depth_test && st->depth_write && st->depth_func == GFX3D_CMP_LESS_EQUAL, "depth");
    CHECK(st->stencil_test && st->stencil_shift == 0 && st->stencil_write_mask == 0x0f &&
          st->stencil_func == GFX3D_CMP_GREATER_EQUAL && st->stencil_ref == 0x80 && st->stencil_mask == 0xf0, "stencil");
    CHECK(st->stencil_fail == GFX3D_STENCIL_INVERT && st->stencil_depth_fail == GFX3D_STENCIL_INCR_WRAP &&
          st->stencil_pass == GFX3D_STENCIL_REPLACE, "stencil operations");
    CHECK(st->alpha_test && st->alpha_func == GFX3D_CMP_GREATER && st->alpha_ref == 0x7f, "alpha test");
    CHECK(st->blend && st->blend_src == GFX3D_BLEND_SRC_ALPHA && st->blend_dst == GFX3D_BLEND_INV_SRC_ALPHA, "blend");
    CHECK(st->fog && st->fog_color == 0x332211 && st->specular, "fog %06x", st->fog_color);
    CHECK(st->color_write_mask == 0xff00ffff, "A, G and B written: %08x", st->color_write_mask);
    CHECK(st->gouraud && st->perspective && !st->textures && !st->register_combine, "shading");

    raster.combiner.enabled = 1;
    CHECK(nv10_celsius_translate(&raster, 0xc, 24, 0, &draw), "with the combiners");
    CHECK(draw.state.register_combine && !draw.state.fog && !draw.state.specular,
          "the combiners make the color, fog and specular included");
    raster.blend = (raster.blend & ~7u) | 3;
    CHECK(!nv10_celsius_translate(&raster, 0xc, 24, 0, &draw), "a blend equation but add does not draw");
    CHECK(!nv10_celsius_translate(&raster, 3, 16, 0, &draw), "X1R5G5B5 targets do not draw");
    raster.blend = 0;
    CHECK(nv10_celsius_translate(&raster, 5, 16, 0, &draw) && !draw.state.stencil_test && draw.state.depth_bits == 16,
          "no stencil with 16-bit depth");
}

/* A rectangular texture samples rows of its pitch, its coordinates divided by its power-of-two size. */
static void
test_rectangular(void)
{
    nv10_celsius_raster_t raster;
    nv10_celsius_draw_t draw;
    memset(&raster, 0, sizeof(raster));
    raster.texture[0].format = 0x11u << 7;
    raster.texture[0].size = (100u << 16) | 30;
    raster.texture[0].control_b = 256u << 16;
    CHECK(nv10_celsius_translate(&raster, 5, 16, 1, &draw) && draw.texture_ok[0], "the texture draws");
    const gfx3d_texture_t *t = &draw.state.texture[0];
    CHECK(t->format == GFX3D_FMT_RGB565 && t->layout == GFX3D_LAYOUT_ROWS && t->level_pitch[0] == 128 &&
          t->clamp_width == 100 && t->clamp_height == 30 && t->log2_width == 7 && t->log2_height == 5, "rows");
    CHECK(draw.texture_bytes[0] == 29 * 256 + 200 && draw.texture_size[0][0] == 128.0f &&
          draw.texture_size[0][1] == 32.0f, "%llu bytes", (unsigned long long) draw.texture_bytes[0]);
    raster.texture[0].control_b = 100u << 16;
    nv10_celsius_translate(&raster, 5, 16, 1, &draw);
    CHECK(!draw.texture_ok[0], "a pitch short of the width does not draw");
}

/* A two-level 2x2 texture drawn at two texels a pixel samples level 1, with MAX_LOD 1 as the Direct3D driver writes
   it and 15 as the OpenGL ICD does: the level count is TEX_FORMAT bits 15:12. */
static void
test_levels(void)
{
    static const uint16_t texels[] = { 0xf800, 0xf800, 0xf800, 0xf800, 0x07e0 };
    const unsigned max_lods[] = { 1, 15 };
    for (unsigned i = 0; i < 2; i++) {
        static uint8_t vram[8192];
        const gfx3d_memory_t memory = { vram, sizeof(vram) };
        nv10_celsius_raster_t raster;
        nv10_celsius_draw_t draw;
        memset(vram, 0, sizeof(vram));
        memcpy(&vram[2048], texels, sizeof(texels));
        memset(&raster, 0, sizeof(raster));
        raster.color_mask = 0x00010101;
        raster.texture[0].format = (5u << 7) | (2u << 12) | (1u << 16) | (1u << 20) | (1u << 24) | (1u << 28);
        raster.texture[0].control_a = (1u << 30) | (max_lods[i] << 14);
        raster.texture[0].filter = (3u << 24) | (1u << 28);
        raster.combiner.enabled = 1;
        raster.combiner.final[0] = 8; /* D = texture 0 */
        CHECK(nv10_celsius_translate(&raster, 5, 16, 1, &draw) && draw.state.texture[0].levels == 2,
              "MAX_LOD %u: %u levels", max_lods[i], draw.state.texture[0].levels);
        gfx3d_state_t *st = &draw.state;
        st->color_buffer.pitch = 64;
        st->clip_right = st->clip_bottom = 32;
        for (unsigned level = 0; level < st->texture[0].levels; level++)
            st->texture[0].level_offset[level] = 2048 + draw.texture_offset[0][level];
        /* s and t advance by one texture width a pixel: two level-0 texels */
        gfx3d_vertex_t v[3];
        memset(v, 0, sizeof(v));
        const float corners[3][2] = { { 0, 0 }, { 16, 0 }, { 0, 16 } };
        for (unsigned k = 0; k < 3; k++) {
            v[k].x = v[k].attr.tex[0].s = corners[k][0];
            v[k].y = v[k].attr.tex[0].t = corners[k][1];
            v[k].attr.z = 0.5f;
            v[k].attr.tex[0].w = 1.0f;
        }
        gfx3d_draw_triangle(&memory, st, &v[0], &v[1], &v[2], 0.5f);
        const uint16_t pixel = vram[2 * 64 + 2 * 2] | (vram[2 * 64 + 2 * 2 + 1] << 8);
        CHECK(pixel == 0x07e0, "MAX_LOD %u sampled %04x, not level 1", max_lods[i], pixel);
    }
}

/* A primitive translates the state once, again only after a state method or a PGRAPH register write. */
static void
test_translate_once(void)
{
    nv_t *d = calloc(1, sizeof(nv_t));
    const nv_class_t *cls = &nv10_celsius_class;
    const float corners[3][2] = { { 2, 2 }, { 40, 2 }, { 2, 40 } };
    static const nv_chip_t chip = { .celsius_blend_mask = 0xffffffff };
    d->chip = &chip;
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
    d->graph.celsius.channel[0].raster.alpha_ref = 0x50;
    for (unsigned v = 0; v < 3; v++)
        cls->method(d, cls, 0, 0, 0xc24, float_word(1.0f)); /* each completes a vertex */
    CHECK(draws == 2 && drawn.alpha_ref == 0x40, "no method changed the state: alpha ref %02x", drawn.alpha_ref);
    cls->method(d, cls, 0, 0, 0x340, 0x60);
    for (unsigned v = 0; v < 3; v++)
        cls->method(d, cls, 0, 0, 0xc24, float_word(1.0f));
    CHECK(drawn.alpha_ref == 0x60, "ALPHA_REF translates again: %02x", drawn.alpha_ref);
    d->graph.celsius.channel[0].raster.alpha_ref = 0x70;
    nv10_celsius_register_write(d, 0xe84, 0);
    for (unsigned v = 0; v < 3; v++)
        cls->method(d, cls, 0, 0, 0xc24, float_word(1.0f));
    CHECK(drawn.alpha_ref == 0x70, "a PGRAPH register write translates again: %02x", drawn.alpha_ref);
    free(d);
}

/* A primitive its state refuses still starts on the bridge, which charges what was batched before it, as one drawn
   does. */
static void
test_refused_starts(void)
{
    nv_t *d = calloc(1, sizeof(nv_t));
    const nv_class_t *cls = &nv10_celsius_class;
    static const nv_chip_t chip = { .celsius_blend_mask = 0xffffffff };
    d->chip = &chip;
    cls->method(d, cls, 0, 0, 0x3e8, 1);
    cls->method(d, cls, 0, 0, 0x304, 1);      /* blending */
    cls->method(d, cls, 0, 0, 0x350, 0x800a); /* FUNC_SUBTRACT, which gfx3d is not given */
    cls->method(d, cls, 0, 0, 0xdfc, 1);      /* points */
    begins = draws = 0;
    CHECK(!cls->method(d, cls, 0, 0, 0xc24, float_word(1.0f)), "the refused point stalls the method");
    CHECK(begins == 1 && draws == 0, "it started once and drew nothing: %u, %u", begins, draws);
    free(d);
}

/* A texture in VRAM after one a DMA object held samples VRAM, not the texels fetched for the other. */
static void
test_texture_memory(void)
{
    nv_t *d = calloc(1, sizeof(nv_t));
    const nv_class_t *cls = &nv10_celsius_class;
    static const nv_chip_t chip = { .celsius_blend_mask = 0xffffffff };
    d->chip = &chip;
    cls->method(d, cls, 0, 0, 0x3e8, 1);
    cls->method(d, cls, 0, 0, 0x220, (6u << 7) | (1u << 12) | (1u << 16) | (1u << 20)); /* 2x2 A8R8G8B8 */
    cls->method(d, cls, 0, 0, 0x228, 0x40000000);                                     /* enabled */
    cls->method(d, cls, 0, 0, 0xdfc, 1);                                              /* points */
    texture_dma = 5;
    cls->method(d, cls, 0, 0, 0xc18, float_word(4.0f));
    cls->method(d, cls, 0, 0, 0xc1c, float_word(4.0f));
    cls->method(d, cls, 0, 0, 0xc24, float_word(1.0f));
    CHECK(drawn.textures == 1 && drawn.texture[0].memory == &staged && drawn.texture[0].memory_id == 7 &&
          drawn.texture[0].level_offset[0] == 0, "a DMA texture samples the texels fetched");
    texture_dma = 0;
    cls->method(d, cls, 0, 0, 0xc24, float_word(1.0f));
    CHECK(!drawn.texture[0].memory && !drawn.texture[0].memory_id && drawn.texture[0].level_offset[0] == 4096,
          "a VRAM texture samples VRAM at its offset");
    free(d);
}

int
main(void)
{
    test_refused_starts();
    test_texture_memory();
    test_translate();
    test_rectangular();
    test_levels();
    test_translate_once();
    if (failures)
        fprintf(stderr, "%d failures\n", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
