/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the NVIDIA NV4 to NV15 image classes: an indexed
 *          image holds its pixels until a row completes, and draws them
 *          before it reads a palette entry they write.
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

#define VRAM_SIZE   (1u << 20)
#define PALETTE_DMA 0x100   /* the instance of the palette's DMA object */
#define SURFACE     0x8000u /* where the image lands, rows of 64 R5G6B5 pixels */
#define PITCH       128u

static int       failures;
static uint8_t   vram[VRAM_SIZE];
static uint8_t   changed[VRAM_SIZE >> 12];
static monitor_t monitor;
static nv_t      nv;
static uint32_t  object[5];

static const nv_chip_t chip = { .vram_size = VRAM_SIZE };

const uint8_t nv10_context_slots_ifc[6];
const uint8_t nv1_context_slots_ifc[6];
const uint8_t nv1_context_slots_sifc[5];
const uint8_t nv10_context_slots_image[5];

/* The object, surfaces and context objects an indexed image of X8R8G8B8 entries into an R5G6B5 surface sees. */

uint32_t *
nv_pgraph_object(nv_t *d, unsigned subchannel)
{
    (void) d;
    (void) subchannel;
    return object;
}

uint32_t
nv_pgraph_valid(const nv_t *d)
{
    (void) d;
    return 0x101;
}

/* The images here take only values their methods take. */
void
nv_pgraph_data_error(nv_t *d)
{
    (void) d;
}

int
nv_ctx_can_draw(nv_t *d, uint32_t context_a, uint32_t bound, uint32_t valid, unsigned format)
{
    return (context_a & bound) && (nv_pgraph_valid(d) & valid) == valid && format;
}

uint32_t
nv_surface_2d_bound_mask(const nv_t *d)
{
    (void) d;
    return 0x01000000;
}

void
nv_surface_linear(const nv_t *d, unsigned index, unsigned bytes, nv_2d_surface_t *surface)
{
    (void) d;
    (void) index;
    *surface = (nv_2d_surface_t) { .offset = SURFACE, .pitch = PITCH, .limit = VRAM_SIZE - 1, .bytes = bytes };
}

uint32_t
nv_surface_2d_target(const nv_t *d, uint32_t context_a, nv_2d_surface_t *surface)
{
    (void) context_a;
    nv_surface_linear(d, 0, 2, surface); /* R5G6B5 */
    return 0x101;
}

void
nv_ctx_combine(nv_t *d, uint32_t context_a, nv_2d_combine_t *combine)
{
    (void) d;
    (void) context_a;
    *combine = (nv_2d_combine_t) { .mode = NV_2D_ROP, .rop = 0xcc };
}

uint32_t
nv_ctx_image(nv_t *d, uint32_t context_a, nv_2d_image_t *image)
{
    memset(image, 0, sizeof(*image));
    nv_ctx_combine(d, context_a, &image->combine);
    return nv_surface_2d_target(d, context_a, &image->surface);
}

/* The PGRAPH registers the image's methods set besides the vertex RAM: the DMA registers, VALID and the object
   clip, which takes the whole surface. */
static uint32_t dma_registers[NV_M2MF_SIFM_MODE + 1];
static uint32_t vertex_valid;

uint32_t
nv_m2mf_dma(nv_t *d, unsigned reg)
{
    (void) d;
    return dma_registers[reg];
}

void
nv_m2mf_set_dma(nv_t *d, unsigned reg, uint32_t value)
{
    (void) d;
    dma_registers[reg] = value;
}

uint32_t
nv_pgraph_vertex_valid(const nv_t *d)
{
    (void) d;
    return vertex_valid;
}

void
nv_pgraph_set_vertex_valid(nv_t *d, uint32_t clear, uint32_t set)
{
    (void) d;
    vertex_valid = (vertex_valid & ~clear) | set;
}

void
nv4_d3d_load_copy(nv_t *d, nv4_d3d_copy_t word, uint32_t value)
{
    (void) d;
    (void) word;
    (void) value;
}

void
nv_ctx_set_clip(nv_t *d, const nv_class_t *cls, unsigned which, unsigned corner, uint32_t data)
{
    (void) d;
    (void) cls;
    (void) which;
    (void) corner;
    (void) data;
}

void
nv_ctx_object_clip(const nv_t *d, nv_2d_rect_t *clip)
{
    (void) d;
    *clip = (nv_2d_rect_t) { 0, 0, 0x8000, 0x8000 };
}

void
nv_ctx_clip(const nv_t *d, nv_2d_rect_t *clip)
{
    nv_ctx_object_clip(d, clip);
}

/* The engines around: no PGRAPH time, no tiling, no trace, no system memory. */

void
nv10_pgraph_charge(nv_t *d, uint64_t core_cycles, uint64_t bytes)
{
    (void) d;
    (void) core_cycles;
    (void) bytes;
}

void
nv10_pgraph_charge_each(nv_t *d, uint64_t core_cycles, uint64_t bytes, uint64_t count)
{
    (void) d;
    (void) core_cycles;
    (void) bytes;
    (void) count;
}

int
nv10_pfb_graph_aliased(const nv_t *d)
{
    (void) d;
    return 0;
}

void
nv_pfb_vram_writel(nv_t *d, uint32_t addr, uint32_t value)
{
    (void) d;
    (void) addr;
    (void) value;
}

unsigned
nv_pfb_graph_span(const nv_t *d, uint32_t *address, unsigned length)
{
    (void) d;
    (void) address;
    return length;
}

uint64_t
nv_ptimer_time(nv_t *d)
{
    (void) d;
    return 0;
}

int
nv_trace_replay_dma(nv_trace_t *trace, uint32_t addr, void *data, unsigned length)
{
    (void) trace;
    (void) addr;
    (void) data;
    (void) length;
    return 0;
}

void
nv_trace_record_dma(nv_trace_t *trace, uint32_t addr, const void *data, unsigned length)
{
    (void) trace;
    (void) addr;
    (void) data;
    (void) length;
}

void
nv_trace_written(nv_trace_t *trace, uint32_t addr, const void *data, unsigned length)
{
    (void) trace;
    (void) addr;
    (void) data;
    (void) length;
}

void
nv_trace_digest_point(nv_trace_t *trace)
{
    (void) trace;
}

void
always_log(const char *fmt, ...)
{
    (void) fmt;
}

uint8_t
mem_readb_phys(uint32_t addr)
{
    (void) addr;
    return 0;
}

uint32_t
mem_readl_phys(uint32_t addr)
{
    (void) addr;
    return 0;
}

void
mem_writeb_phys(uint32_t addr, uint8_t val)
{
    (void) addr;
    (void) val;
}

uint32_t
mem_read_phys_block(void *dest, uint32_t addr, uint32_t len)
{
    (void) dest;
    (void) addr;
    (void) len;
    return 0;
}

uint32_t
mem_write_phys_block(const void *src, uint32_t addr, uint32_t len)
{
    (void) src;
    (void) addr;
    (void) len;
    return 0;
}

void *
agpgart_bus_ptr(uint32_t addr, uint32_t len)
{
    (void) addr;
    (void) len;
    return NULL;
}

static void
write_ramin(uint32_t offset, uint32_t value)
{
    const uint32_t address = nv_ramin_address(&nv, offset);

    for (unsigned i = 0; i < 4; i++)
        vram[address + i] = value >> (i * 8);
}

static uint32_t
palette_entry(unsigned index)
{
    return 0x00102030u + index * 0x00030507u;
}

static uint16_t
pixel(unsigned x)
{
    return vram[SURFACE + 2 * x] | (vram[SURFACE + 2 * x + 1] << 8);
}

static void
method(unsigned method, uint32_t data)
{
    CHECK(nv_iifc_class.method(&nv, &nv_iifc_class, 0, 0, method, data) == 1, "method %03x refused", method);
}

/* A device with an indexed image object whose palette, X8R8G8B8 entries in VRAM at `palette`, its DMA object reaches,
   and an image 32 pixels wide at the surface's start. */
static void
start(uint32_t palette)
{
    memset(&nv, 0, sizeof(nv));
    memset(vram, 0, sizeof(vram));
    memset(dma_registers, 0, sizeof(dma_registers));
    vertex_valid        = 0;
    nv.chip             = &chip;
    nv.svga.vram        = vram;
    nv.svga.vram_mask   = VRAM_SIZE - 1;
    nv.svga.changedvram = changed;
    nv.svga.monitor     = &monitor;
    nv_gfx3d_init(&nv);
    write_ramin(PALETTE_DMA << 4, 0x1000 | 0x2000); /* present, linear, in VRAM */
    write_ramin((PALETTE_DMA << 4) + 4, VRAM_SIZE - 1);
    write_ramin((PALETTE_DMA << 4) + 8, 3);
    for (unsigned i = 0; i < 256; i++)
        for (unsigned b = 0; b < 4; b++)
            vram[palette + 4 * i + b] = palette_entry(i) >> (b * 8);
    object[0] = nv_surface_2d_bound_mask(&nv);
    object[1] = 0xe << 8; /* X8R8G8B8 entries */
    object[2] = PALETTE_DMA;
    method(0x3ec, 0);       /* 8-bit indices */
    method(0x3f0, palette); /* palette offset */
    method(0x3f4, 0);       /* point */
    method(0x3f8, 0x20020); /* 32 x 2 drawn */
    method(0x3fc, 0x20020); /* of 32 x 2 */
}

/* Pixels held over the palette are drawn before the next word reads entries they overwrite: the first word's four
   pixels land on entries 0 and 1, which the second word's first two indices then read. */
static void
test_palette_under_held_pixels(void)
{
    uint16_t first[4];
    uint32_t entry[2];

    start(SURFACE);
    for (unsigned i = 0; i < 4; i++)
        first[i] = nv_2d_rgb888_to_rgb565(palette_entry(100 + i));
    entry[0] = first[0] | ((uint32_t) first[1] << 16);
    entry[1] = first[2] | ((uint32_t) first[3] << 16);
    method(0x400, 0x67666564); /* indices 100 to 103 */
    method(0x404, 0x03020100); /* indices 0 to 3 */
    nv_pgraph_settle(&nv);
    for (unsigned i = 0; i < 4; i++)
        CHECK(pixel(i) == first[i], "pixel %u is %04x, expected %04x", i, pixel(i), first[i]);
    for (unsigned i = 0; i < 2; i++)
        CHECK(pixel(4 + i) == nv_2d_rgb888_to_rgb565(entry[i]), "pixel %u is %04x, expected entry %u as drawn, %04x",
              4 + i, pixel(4 + i), i, nv_2d_rgb888_to_rgb565(entry[i]));
    for (unsigned i = 2; i < 4; i++)
        CHECK(pixel(4 + i) == nv_2d_rgb888_to_rgb565(palette_entry(i)), "pixel %u is %04x", 4 + i, pixel(4 + i));
    nv_gfx3d_close(&nv);
}

/* A palette away from the pixels held leaves them held until their row completes. */
static void
test_palette_apart(void)
{
    start(0x20000);
    method(0x400, 0x67666564);
    method(0x404, 0x03020100);
    CHECK(!pixel(0) && !pixel(7), "pixels drawn before their row completes");
    nv_pgraph_settle(&nv);
    for (unsigned i = 0; i < 4; i++)
        CHECK(pixel(4 + i) == nv_2d_rgb888_to_rgb565(palette_entry(i)), "pixel %u is %04x", 4 + i, pixel(4 + i));
    nv_gfx3d_close(&nv);
}

int
main(void)
{
    test_palette_under_held_pixels();
    test_palette_apart();
    if (failures)
        fprintf(stderr, "%d failures\n", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
