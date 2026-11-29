/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the triangle pipeline: the software rasterizer, texel
 *          fetch, fills, and the renderer's choice of backend.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <86box/gfx3d.h>
#include "gfx3d_atlas.h"

#define CHECK(cond)                                                    \
    do {                                                               \
        if (!(cond)) {                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                \
        }                                                              \
    } while (0)

#define WIDTH  32
#define HEIGHT 32
#define PITCH  (WIDTH * 2)

static int            failures;
static uint8_t        vram[PITCH * HEIGHT * 2];
static gfx3d_memory_t mem = { vram, sizeof(vram) };

static uint16_t
pixel(int x, int y)
{
    return (uint16_t) (vram[y * PITCH + x * 2] | (vram[y * PITCH + x * 2 + 1] << 8));
}

static void
state_rgb565(gfx3d_state_t *st)
{
    gfx3d_state_reset(st);
    st->color_buffer.pitch  = PITCH;
    st->clip_right          = WIDTH;
    st->clip_bottom         = HEIGHT;
    st->depth_buffer.offset = PITCH * HEIGHT;
    st->depth_buffer.pitch  = PITCH;
}

static gfx3d_vertex_t
vertex(float x, float y, float z, uint32_t argb)
{
    gfx3d_vertex_t v;

    memset(&v, 0, sizeof(v));
    v.x      = x;
    v.y      = y;
    v.attr.z = z;
    v.attr.tex[0].w = 1.0f;
    v.attr.a = (float) (argb >> 24);
    v.attr.r = (float) ((argb >> 16) & 0xff);
    v.attr.g = (float) ((argb >> 8) & 0xff);
    v.attr.b = (float) (argb & 0xff);
    return v;
}

/* Two triangles sharing the diagonal of a square: the fill rule draws every pixel of it once. */
static void
test_shared_edge_covers_once(void)
{
    gfx3d_state_t        st;
    const gfx3d_vertex_t a = vertex(2.0f, 2.0f, 0.0f, 0xff080808);
    const gfx3d_vertex_t b = vertex(18.0f, 2.0f, 0.0f, 0xff080808);
    const gfx3d_vertex_t c = vertex(18.0f, 18.0f, 0.0f, 0xff080808);
    const gfx3d_vertex_t d = vertex(2.0f, 18.0f, 0.0f, 0xff080808);
    unsigned int         covered;

    memset(vram, 0, sizeof(vram));
    state_rgb565(&st);
    st.blend     = 1;
    st.blend_src = GFX3D_BLEND_ONE;
    st.blend_dst = GFX3D_BLEND_ONE;
    covered      = gfx3d_draw_triangle(&mem, &st, &a, &b, &c, 0.5f) + gfx3d_draw_triangle(&mem, &st, &a, &c, &d, 0.5f);
    CHECK(covered == 16 * 16);
    for (int y = 0; y < HEIGHT; y++)
        for (int x = 0; x < WIDTH; x++)
            CHECK(pixel(x, y) == (((x >= 2) && (x < 18) && (y >= 2) && (y < 18)) ? 0x0841 : 0));
}

/* The nearer of two overlapping triangles stays, whichever is drawn first. */
static void
test_depth_keeps_nearer(void)
{
    gfx3d_state_t        st;
    const gfx3d_vertex_t near[3] = { vertex(0, 0, 0.25f, 0xffff0000), vertex(32, 0, 0.25f, 0xffff0000), vertex(0, 32, 0.25f, 0xffff0000) };
    const gfx3d_vertex_t far[3]  = { vertex(0, 0, 0.75f, 0xff0000ff), vertex(32, 0, 0.75f, 0xff0000ff), vertex(0, 32, 0.75f, 0xff0000ff) };

    state_rgb565(&st);
    st.depth_test  = 1;
    st.depth_write = 1;
    st.depth_func  = GFX3D_CMP_LESS;
    for (int order = 0; order < 2; order++) {
        const gfx3d_vertex_t *first  = order ? far : near;
        const gfx3d_vertex_t *second = order ? near : far;

        memset(vram, 0xff, sizeof(vram));
        gfx3d_draw_triangle(&mem, &st, &first[0], &first[1], &first[2], 0.5f);
        gfx3d_draw_triangle(&mem, &st, &second[0], &second[1], &second[2], 0.5f);
        CHECK(pixel(4, 4) == 0xf800);
    }
}

static void
test_wrap_modes(void)
{
    gfx3d_texture_t tex;

    memset(vram, 0, sizeof(vram));
    for (int i = 0; i < 4; i++)
        vram[i] = (uint8_t) (0x10 * (i + 1)); /* a 4x1 Y8 texture: 10h 20h 30h 40h */
    gfx3d_texture_reset(&tex);
    tex.format     = GFX3D_FMT_Y8;
    tex.log2_width = 2;
    tex.wrap_s     = GFX3D_WRAP_CLAMP;
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 5, 0, NULL) == 0xff404040);
    tex.wrap_s = GFX3D_WRAP_REPEAT;
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 5, 0, NULL) == 0xff202020);
    tex.wrap_s = GFX3D_WRAP_MIRROR;
    CHECK(gfx3d_fetch_texel(&mem, &tex, 0, 5, 0, NULL) == 0xff303030);
}

static void
test_rgb565_round_trip(void)
{
    for (uint32_t p = 0; p < 0x10000; p += 0x0101)
        CHECK(gfx3d_pack_color(GFX3D_FMT_RGB565, gfx3d_unpack_color(GFX3D_FMT_RGB565, p, NULL)) == p);
}

static void
test_fill(void)
{
    const gfx3d_fill_t fill = { .buffer = { .pitch = PITCH }, .bytes = 2, .left = 3, .top = 1, .right = 5, .bottom = 3, .value = 0x1234 };

    memset(vram, 0, sizeof(vram));
    gfx3d_fill_memory(&mem, &fill);
    CHECK((pixel(3, 1) == 0x1234) && (pixel(4, 2) == 0x1234));
    CHECK((pixel(2, 1) == 0) && (pixel(5, 1) == 0) && (pixel(3, 0) == 0) && (pixel(3, 3) == 0));
}

/* A backend this build lacks falls back to software, which draws what the software pipeline draws. */
/* Tiles of 128 bytes by 32 rows, two to a band: pixels go to their tiles, and a fill to the pixels in them. */
static void
test_tiled_buffer(void)
{
    static uint8_t       tiled[3 * 8192];
    const gfx3d_memory_t tmem  = { tiled, sizeof(tiled) };
    const gfx3d_buffer_t b     = { .offset = 16, .pitch = 8192, .tiled = 1, .log2_tile_width = 7, .log2_tile_height = 5 };
    const gfx3d_fill_t   fill  = { .buffer = b, .bytes = 2, .left = 60, .top = 30, .right = 70, .bottom = 34, .value = 0x5a5a };
    int                  count = 0;

    CHECK(gfx3d_address(&b, 0, 1, 2) == (16 + 128));
    CHECK(gfx3d_address(&b, 64, 0, 2) == (16 + 4096));
    CHECK(gfx3d_address(&b, 70, 33, 2) == (16 + 8192 + 128 + 4096 + 12));
    CHECK(gfx3d_run(&b, 60, 100, 2) == 4);
    CHECK(gfx3d_run(&b, 64, 70, 2) == 6);

    memset(tiled, 0, sizeof(tiled));
    gfx3d_fill_memory(&tmem, &fill);
    for (int y = fill.top; y < fill.bottom; y++)
        for (int x = fill.left; x < fill.right; x++)
            CHECK(tiled[gfx3d_address(&b, x, y, 2)] == 0x5a);
    for (size_t i = 0; i < sizeof(tiled); i++)
        count += tiled[i] == 0x5a;
    CHECK(count == (2 * 10 * 4));
}

/* A fill past the end of the memory writes nothing beyond it. */
static void
test_fill_stays_in_memory(void)
{
    static uint8_t       backing[80];
    const gfx3d_memory_t small = { backing, 64 };
    const gfx3d_fill_t   fill  = { .buffer = { .pitch = 16 }, .bytes = 2, .left = 0, .top = 3, .right = 8, .bottom = 5, .value = 0xabcd };

    memset(backing, 0, sizeof(backing));
    gfx3d_fill_memory(&small, &fill);
    CHECK((backing[48] == 0xcd) && (backing[63] == 0xab));
    for (size_t i = 64; i < sizeof(backing); i++)
        CHECK(backing[i] == 0);
}

static void
test_renderer_falls_back_to_software(void)
{
    static uint8_t       expected[sizeof(vram)];
    gfx3d_renderer_t    *renderer = gfx3d_renderer_create(&mem, GFX3D_BACKEND_COUNT);
    gfx3d_state_t        st;
    const gfx3d_vertex_t v[3] = { vertex(1, 1, 0, 0xff00ff00), vertex(30, 4, 0, 0xffff0000), vertex(6, 29, 0, 0xff0000ff) };

    CHECK(renderer && (gfx3d_renderer_backend(renderer) == GFX3D_BACKEND_SOFTWARE));
    CHECK(gfx3d_backend_named("vulkan") == GFX3D_BACKEND_VULKAN);
    CHECK(gfx3d_backend_named("bogus") == GFX3D_BACKEND_SOFTWARE);
    if (!renderer)
        return;
    state_rgb565(&st);
    memset(vram, 0, sizeof(vram));
    gfx3d_draw_triangle(&mem, &st, &v[0], &v[1], &v[2], 0.5f);
    memcpy(expected, vram, sizeof(vram));
    memset(vram, 0, sizeof(vram));
    gfx3d_draw(renderer, &st, &v[0], &v[1], &v[2], 0.5f);
    gfx3d_synchronize(renderer);
    CHECK(!gfx3d_deferred(renderer));
    CHECK(!memcmp(vram, expected, sizeof(vram)));
    gfx3d_renderer_close(renderer);
}

/* Blocks never overlap, and releasing them all gives back the whole square. */
static void
test_atlas_packs_and_merges(void)
{
    static const int sizes[3][2] = {
        { 16, 32 },
        { 16, 16 },
        { 5,  3  }
    };
    static uint8_t used[64][64];
    gfx3d_atlas_t  atlas;
    gfx3d_block_t  blocks[64];
    int            n = 0;

    memset(used, 0, sizeof(used));
    CHECK(gfx3d_atlas_init(&atlas, 6));
    while ((n < 64) && gfx3d_atlas_allocate(&atlas, sizes[n % 3][0], sizes[n % 3][1], &blocks[n])) {
        const gfx3d_block_t *b = &blocks[n];

        CHECK((gfx3d_block_width(b) >= sizes[n % 3][0]) && (gfx3d_block_height(b) >= sizes[n % 3][1]));
        for (int y = b->y; y < (b->y + gfx3d_block_height(b)); y++)
            for (int x = b->x; x < (b->x + gfx3d_block_width(b)); x++) {
                CHECK((x < 64) && (y < 64) && !used[y & 63][x & 63]);
                used[y & 63][x & 63] = 1;
            }
        n++;
    }
    CHECK(n > 4);
    for (int i = 0; i < n; i += 2)
        gfx3d_atlas_release(&atlas, &blocks[i]);
    for (int i = 1; i < n; i += 2)
        gfx3d_atlas_release(&atlas, &blocks[i]);
    CHECK(gfx3d_atlas_allocate(&atlas, 64, 64, &blocks[0]));
    gfx3d_atlas_close(&atlas);
}

int
main(void)
{
    test_shared_edge_covers_once();
    test_depth_keeps_nearer();
    test_wrap_modes();
    test_rgb565_round_trip();
    test_fill();
    test_fill_stays_in_memory();
    test_tiled_buffer();
    test_renderer_falls_back_to_software();
    test_atlas_packs_and_merges();

    if (failures) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    return 0;
}
