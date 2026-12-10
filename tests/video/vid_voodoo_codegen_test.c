/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the Voodoo pixel pipeline recompiler.
 *
 *          The renderer is included as C, with the recompiler of the host,
 *          and draws triangles straight through voodoo_triangle(), once
 *          recompiled and once interpreted.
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
#ifdef _WIN32
#    include <windows.h>
#else
#    include <pthread.h>
#    include <sys/mman.h>
#endif

#include "../../src/video/vid_voodoo_render.c"

#define CHECK(cond)                                                    \
    do {                                                               \
        if (!(cond)) {                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                \
        }                                                              \
    } while (0)

#if defined __amd64__ || defined _M_X64 || defined __aarch64__ || defined _M_ARM64
#    define HAVE_RECOMPILER 1
#endif

#define FB_SIZE    (1 << 20)
#define ROW_BYTES  1024
#define TEX_WORDS  (256 * 256 + 256 * 256 + 128 * 128 + 64 * 64 + 32 * 32 + 16 * 16 + 8 * 8 + 4 * 4 + 2 * 2)
#define TRI_WIDTH  32
#define TRI_HEIGHT 16
#define TRI_PIXELS (TRI_WIDTH * TRI_HEIGHT / 2)
#define TEXTUREMODE_BILINEAR 6 /*minification and magnification filters*/
#define TMU_TEXEL            (1 | (1 << 6)) /*a TMU combine of zero_other and add_clocal: its texel*/

static int failures;

/* Stubs for what the renderer calls outside this test. */
rgba8_t rgb565[0x10000];
int     tris;

void *
plat_mmap(size_t size, uint8_t executable, UNUSED(uint8_t *large))
{
#ifdef _WIN32
    return VirtualAlloc(NULL, size, MEM_COMMIT, executable ? PAGE_EXECUTE_READWRITE : PAGE_READWRITE);
#else
    int   flags = MAP_ANON | MAP_PRIVATE;
    void *ret;

#    if defined __APPLE__ && defined MAP_JIT
    if (executable)
        flags |= MAP_JIT;
#    endif
    ret = mmap(0, size, PROT_READ | PROT_WRITE | (executable ? PROT_EXEC : 0), flags, -1, 0);
    return (ret == MAP_FAILED) ? NULL : ret;
#endif
}

void
plat_munmap(void *ptr, size_t size)
{
#ifdef _WIN32
    (void) size;
    VirtualFree(ptr, 0, MEM_RELEASE);
#else
    munmap(ptr, size);
#endif
}

uint64_t
plat_timer_read(void)
{
    return 0;
}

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
voodoo_use_texture(UNUSED(voodoo_t *voodoo), UNUSED(voodoo_params_t *params), UNUSED(int tmu))
{
}

void
voodoo_gfx3d_triangle(UNUSED(voodoo_gfx3d_t *g), UNUSED(const voodoo_t *voodoo), UNUSED(const voodoo_params_t *params))
{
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

static voodoo_t *
voodoo_create(void)
{
    voodoo_t *voodoo = calloc(1, sizeof(voodoo_t));

    voodoo->type             = VOODOO_3;
    voodoo->dual_tmus        = 1;
    voodoo->bilinear_enabled = 1;
    voodoo->render_threads   = 1;
    voodoo->fb_mem           = calloc(1, FB_SIZE);
    voodoo->fb_mask          = FB_SIZE - 1;
    for (int tmu = 0; tmu < 2; tmu++)
        for (int c = 0; c < TEX_CACHE_MAX; c++)
            voodoo->texture_cache[tmu][c].data = calloc(TEX_WORDS, sizeof(uint32_t));
#ifdef HAVE_RECOMPILER
    voodoo_codegen_init(voodoo);
#endif
    return voodoo;
}

/* A right triangle with its right angle at the bottom left, TRI_WIDTH by TRI_HEIGHT pixels.
   Iterated colours and texture coordinates have non-zero low bytes, so a register left
   holding one of them does not read as black. */
static void
params_triangle(voodoo_params_t *params)
{
    memset(params, 0, sizeof(*params));
    params->vertexAx = 0;
    params->vertexAy = 0;
    params->vertexBx = TRI_WIDTH << 4;
    params->vertexBy = TRI_HEIGHT << 4;
    params->vertexCx = 0;
    params->vertexCy = TRI_HEIGHT << 4;
    params->startR   = 0x8f7f7;
    params->startG   = 0x4f7f7;
    params->startB   = 0x2f7f7;
    params->startA   = 0xff << 12;
    params->dRdX     = 1 << 12;
    params->startW   = 1LL << 32;
    for (int tmu = 0; tmu < 2; tmu++) {
        params->tmu[tmu].startS = 0x123456789LL;
        params->tmu[tmu].startT = 0x987654321LL;
        params->tmu[tmu].startW = 1LL << 32;
        params->tmu[tmu].dSdX   = 0x10203040LL;
        params->tmu[tmu].dTdX   = 0x50607080LL;
    }
    params->fbzMode       = FBZ_RGB_WMASK;
    params->row_width     = ROW_BYTES;
    params->aux_row_width = ROW_BYTES;
    params->aux_offset    = FB_SIZE / 2;
}

static void
draw(voodoo_t *voodoo, const voodoo_params_t *params, int recompiled)
{
    voodoo_params_t copy = *params;

    memset(voodoo->fb_mem, 0xaa, FB_SIZE);
    voodoo->use_recompiler = recompiled;
    voodoo_triangle(voodoo, &copy, 0);
}

static uint16_t
pixel(const voodoo_t *voodoo, int x, int y)
{
    return ((const uint16_t *) voodoo->fb_mem)[(y * ROW_BYTES) / 2 + x];
}

/* With texturing off the colour combine may still select the texture colour, which the
   interpreter keeps at 0. Both recompilers read it from a register they had not set, so
   such pixels took the previous pixel's iterated colour or texture coordinates. */
static void
test_untextured_texture_colour_is_black(voodoo_t *voodoo)
{
    voodoo_params_t params;
    int             drawn = 0;

    params_triangle(&params);
    params.fbzColorPath = CC_LOCALSELECT_TEX;

    for (int recompiled = 0; recompiled < 2; recompiled++) {
        draw(voodoo, &params, recompiled);
        for (int y = 0; y < TRI_HEIGHT; y++)
            for (int x = 0; x < TRI_WIDTH; x++) {
                if (pixel(voodoo, x, y) == 0xaaaa)
                    continue;
                drawn++;
                if (pixel(voodoo, x, y) != 0) {
                    fprintf(stderr, "%s: pixel %d,%d = %04x\n", recompiled ? "recompiled" : "interpreted", x, y, pixel(voodoo, x, y));
                    failures++;
                    return;
                }
            }
    }
    CHECK(drawn >= TRI_PIXELS / 2);
}

static uint16_t
aux_pixel(const voodoo_t *voodoo, int x, int y)
{
    return ((const uint16_t *) voodoo->fb_mem)[(FB_SIZE / 2 + y * ROW_BYTES) / 2 + x];
}

/* How many pixels of the triangle one pipeline draws. */
static int
drawn_pixels(voodoo_t *voodoo, const voodoo_params_t *params, int recompiled)
{
    int drawn = 0;

    draw(voodoo, params, recompiled);
    for (int y = 0; y < TRI_HEIGHT; y++)
        for (int x = 0; x < TRI_WIDTH; x++)
            drawn += pixel(voodoo, x, y) != 0xaaaa;
    return drawn;
}

/* How many colour and aux values two triangles draw differently through one pipeline. */
static int
drawn_differently(voodoo_t *voodoo, const voodoo_params_t *a, const voodoo_params_t *b, int recompiled)
{
    static uint16_t first[2][TRI_HEIGHT][TRI_WIDTH];
    int             differ = 0;

    draw(voodoo, a, recompiled);
    for (int y = 0; y < TRI_HEIGHT; y++)
        for (int x = 0; x < TRI_WIDTH; x++) {
            first[0][y][x] = pixel(voodoo, x, y);
            first[1][y][x] = aux_pixel(voodoo, x, y);
        }
    draw(voodoo, b, recompiled);
    for (int y = 0; y < TRI_HEIGHT; y++)
        for (int x = 0; x < TRI_WIDTH; x++)
            differ += (pixel(voodoo, x, y) != first[0][y][x]) || (aux_pixel(voodoo, x, y) != first[1][y][x]);
    return differ;
}

/* Draws with both and returns how many colour and aux values the recompiled pipeline got wrong. */
static int
recompiled_mismatches(voodoo_t *voodoo, const voodoo_params_t *params)
{
    static uint16_t interpreted[2][TRI_HEIGHT][TRI_WIDTH];
    int             drawn      = 0;
    int             mismatches = 0;

    draw(voodoo, params, 0);
    for (int y = 0; y < TRI_HEIGHT; y++)
        for (int x = 0; x < TRI_WIDTH; x++) {
            interpreted[0][y][x] = pixel(voodoo, x, y);
            interpreted[1][y][x] = aux_pixel(voodoo, x, y);
            drawn += interpreted[0][y][x] != 0xaaaa;
        }
    CHECK(drawn >= TRI_PIXELS / 4);
    draw(voodoo, params, 1);
    for (int y = 0; y < TRI_HEIGHT; y++)
        for (int x = 0; x < TRI_WIDTH; x++) {
            if (pixel(voodoo, x, y) != interpreted[0][y][x] || aux_pixel(voodoo, x, y) != interpreted[1][y][x]) {
                if (!mismatches)
                    fprintf(stderr, "pixel %d,%d: recompiled %04x aux %04x, interpreted %04x aux %04x\n", x, y, pixel(voodoo, x, y), aux_pixel(voodoo, x, y), interpreted[0][y][x],
                            interpreted[1][y][x]);
                mismatches++;
            }
        }
    return mismatches;
}

/* The alpha planes keep 8-bit alpha in the aux buffer, where depth values may also be.
   The interpreter takes the low byte as destination alpha. The recompilers took all 16 bits
   and indexed their 256-entry blend tables with it: garbage factors, or a crash when the read
   left mapped memory. */
static void
test_dest_alpha_is_low_byte_of_aux(voodoo_t *voodoo)
{
    voodoo_params_t params;

    params_triangle(&params);
    params.fbzColorPath = CC_LOCALSELECT_COLOR1;
    params.color1       = 0xff808080;
    params.fbzMode      = FBZ_RGB_WMASK | FBZ_ALPHA_ENABLE;
    params.alphaMode    = (1 << 4) | (AFUNC_AONE << 8) | (AFUNC_ADST_ALPHA << 12);
    CHECK(recompiled_mismatches(voodoo, &params) == 0);
}

/* The alpha planes store the combined alpha in the aux buffer. The arm64 recompiler only
   computed that alpha for the alpha test and alpha blending, and otherwise stored whatever
   its register held. */
static void
test_alpha_planes_without_alpha_test_or_blend(voodoo_t *voodoo)
{
    voodoo_params_t params;

    params_triangle(&params);
    params.fbzColorPath = CC_LOCALSELECT_ITER_RGB;
    params.fbzMode      = FBZ_RGB_WMASK | FBZ_DEPTH_WMASK | FBZ_ALPHA_ENABLE;
    CHECK(recompiled_mismatches(voodoo, &params) == 0);
}

/* With both alpha factors one the alpha planes take the source and destination alphas' sum held to 255, as the
   Glide reference's blend equation has it: FFh over AAh stays FFh, with the colour blended or not. The interpreter
   and both recompilers stored the 9-bit sum. */
static void
test_alpha_planes_hold_a_sum_to_255(voodoo_t *voodoo)
{
    static const uint32_t colour[] = { (AFUNC_AONE << 8) | (AFUNC_AZERO << 12), (AFUNC_ASRC_ALPHA << 8) | (AFUNC_AOMSRC_ALPHA << 12) };
    voodoo_params_t       params;
    int                   drawn = 0;
    int                   wrong = 0;

    params_triangle(&params);
    params.fbzColorPath = CC_LOCALSELECT_ITER_RGB;
    params.fbzMode      = FBZ_RGB_WMASK | FBZ_DEPTH_WMASK | FBZ_ALPHA_ENABLE;
    for (int c = 0; c < 2; c++)
        for (int recompiled = 0; recompiled < 2; recompiled++) {
            params.alphaMode = (1 << 4) | colour[c] | (AFUNC_AONE << 16) | (AFUNC_AONE << 20);
            draw(voodoo, &params, recompiled);
            for (int y = 0; y < TRI_HEIGHT; y++)
                for (int x = 0; x < TRI_WIDTH; x++)
                    if (pixel(voodoo, x, y) != 0xaaaa) {
                        drawn++;
                        wrong += aux_pixel(voodoo, x, y) != 0x00ff;
                    }
        }
    CHECK(drawn >= TRI_PIXELS);
    CHECK(wrong == 0);
}

/* The alpha mask test drops pixels whose a_other is even. The arm64 recompiler only ran
   it together with the alpha test or alpha blending. */
static void
test_alpha_mask_without_alpha_test_or_blend(voodoo_t *voodoo)
{
    voodoo_params_t params;

    params_triangle(&params);
    params.fbzColorPath = CC_LOCALSELECT_ITER_RGB;
    params.fbzMode      = FBZ_RGB_WMASK | FBZ_ALPHA_MASK;
    params.startA       = 0x80 << 12;
    params.dAdX         = 1 << 12;
    CHECK(recompiled_mismatches(voodoo, &params) == 0);
}

/* cc_mselect AOTHER scales the colour by a_other. The arm64 recompiler took the combined
   alpha instead, or 0 without alpha test or blending. */
static void
test_colour_factor_aother_is_a_other(voodoo_t *voodoo)
{
    voodoo_params_t params;

    params_triangle(&params);
    params.fbzColorPath = (CC_MSELECT_AOTHER << 10) | (1 << 17); /*cca_zero_other: the combined alpha is 0*/
    params.startA       = 0x60 << 12;
    params.dAdX         = 3 << 12;
    CHECK(recompiled_mismatches(voodoo, &params) == 0);
    params.alphaMode = (1 << 4) | (AFUNC_AONE << 8) | (AFUNC_AZERO << 12);
    CHECK(recompiled_mismatches(voodoo, &params) == 0);
}

/* Dithering looks up a matrix entry by x and y; the arm64 recompiler finds the row for y once per span. */
static void
test_dither_matches_interpreter(voodoo_t *voodoo)
{
    voodoo_params_t params;

    params_triangle(&params);
    params.dGdX    = 3 << 12;
    params.dBdX    = 5 << 12;
    params.fbzMode = FBZ_RGB_WMASK | FBZ_DITHER;
    CHECK(recompiled_mismatches(voodoo, &params) == 0);
    params.fbzMode |= FBZ_DITHER_2x2;
    CHECK(recompiled_mismatches(voodoo, &params) == 0);
}

/* With texturing off the interpreter keeps the texture alpha at 0. The x86-64 recompiler still
   ran the texture fetch and took the alpha from what the S and T computation left in a register. */
static void
test_untextured_texture_alpha_is_zero(voodoo_t *voodoo)
{
    voodoo_params_t params;

    params_triangle(&params);
    params.fbzColorPath  = CC_LOCALSELECT_ITER_RGB | (1 << 2); /*cc_aselect: texture alpha*/
    params.fbzMode       = FBZ_RGB_WMASK | FBZ_DEPTH_WMASK | FBZ_ALPHA_ENABLE;
    params.tmu[0].startS = -(1LL << 40);
    params.tmu[1].startS = -(1LL << 40);
    for (int persp = 0; persp < 2; persp++) {
        params.textureMode[0] = persp;
        CHECK(recompiled_mismatches(voodoo, &params) == 0);
    }
}

/* Texture combine selects 6 and 7 are reserved; the interpreter takes a zero factor for them.
   The x86-64 recompiler emitted no factor and blended with what the texel fetch left in the
   register, part of a host address. */
static void
test_reserved_texture_factor_is_zero(voodoo_t *voodoo)
{
    voodoo_params_t params;

    for (int tmu = 0; tmu < 2; tmu++)
        for (int i = 0; i < TEX_WORDS; i++)
            voodoo->texture_cache[tmu][0].data[i] = 0x80c06040;
    params_triangle(&params);
    params.fbzColorPath = CC_LOCALSELECT_TEX | (1 << 2) | FBZCP_TEXTURE_ENABLED; /*cc_aselect: texture alpha*/
    params.fbzMode      = FBZ_RGB_WMASK | FBZ_DEPTH_WMASK | FBZ_ALPHA_ENABLE;
    for (int mselect = 6; mselect < 8; mselect++) {
        params.textureMode[0] = TEXTUREMODE_BILINEAR | (mselect << 23);
        params.textureMode[1] = TEXTUREMODE_BILINEAR | (TMU_TEXEL << 12) | (TMU_TEXEL << 21);
        CHECK(recompiled_mismatches(voodoo, &params) == 0);
        params.textureMode[0] = TEXTUREMODE_BILINEAR | (mselect << 14);
        CHECK(recompiled_mismatches(voodoo, &params) == 0);
        params.textureMode[0] = TEXTUREMODE_BILINEAR | (1 << 12); /*tc_zero_other: only TMU1's combine reaches the output*/
        params.textureMode[1] = TEXTUREMODE_BILINEAR | (1 << 13) | (mselect << 14) | (1 << 22) | (mselect << 23);
        CHECK(recompiled_mismatches(voodoo, &params) == 0);
    }
    for (int tmu = 0; tmu < 2; tmu++)
        memset(voodoo->texture_cache[tmu][0].data, 0, TEX_WORDS * 4);
}

/* The depth source tests zaColor against the stored depth in place of the pixel's depth. The
   interpreter's depth test macro took its operand bare, so the ternary kept the comparison in
   its other branch and every pixel passed while zaColor's depth was non-zero. */
static void
test_depth_source_tests_za_color(voodoo_t *voodoo)
{
    voodoo_params_t params;

    params_triangle(&params);
    params.fbzMode = FBZ_RGB_WMASK | FBZ_DEPTH_ENABLE | FBZ_DEPTH_SOURCE | (DEPTHOP_LESSTHAN << 5);
    for (int recompiled = 0; recompiled < 2; recompiled++) {
        params.zaColor = 0xa000; /*below the stored 0xaaaa*/
        CHECK(drawn_pixels(voodoo, &params, recompiled) >= TRI_PIXELS / 4);
        params.zaColor = 0xb000;
        CHECK(drawn_pixels(voodoo, &params, recompiled) == 0);
    }
}

/* A TMU's colour and alpha combine, at bit 0 of its field. */
#define TMU_PASS_OTHER   ((TC_MSELECT_ALOCAL << 2) | (1 << 5))                /*other * (alocal + 1)*/
#define TMU_DETAIL_BLEND (1 | (1 << 1) | (TC_MSELECT_DETAIL << 2) | (1 << 6)) /*zero_other, sub_clocal, add_clocal*/

/* TMU1's alpha combine subtracts and weighs its texel's alpha, and holds the result to 0 to 255. The
   arm64 recompiler took the alpha lane of TMU1's colour combine instead, which runs on that lane too,
   or a stale register without a colour combine; and it held a negative alpha to 255. */
static void
test_tmu1_alpha_combine_takes_texel_alpha(voodoo_t *voodoo)
{
    const uint32_t  alpha = (1 << 1) | (TCA_MSELECT_ALOCAL << 2) | (1 << 6); /*sub_clocal, add_clocal*/
    const uint32_t  color = (1 << 1) | (TC_MSELECT_CLOCAL << 2) | (1 << 6);
    voodoo_params_t params;

    for (int tmu = 0; tmu < 2; tmu++)
        for (int i = 0; i < TEX_WORDS; i++)
            voodoo->texture_cache[tmu][0].data[i] = 0x60c0a080;
    params_triangle(&params);
    params.fbzColorPath   = CC_LOCALSELECT_TEX | (1 << 2) | FBZCP_TEXTURE_ENABLED; /*cc_aselect: texture alpha*/
    params.fbzMode        = FBZ_RGB_WMASK | FBZ_DEPTH_WMASK | FBZ_ALPHA_ENABLE;
    params.textureMode[0] = 1 | (TMU_PASS_OTHER << 12); /*perspective*/
    params.textureMode[1] = 1 | (color << 12) | (alpha << 21);
    CHECK(recompiled_mismatches(voodoo, &params) == 0);
    params.textureMode[1] = 1 | (TMU_TEXEL << 12) | (alpha << 21);
    CHECK(recompiled_mismatches(voodoo, &params) == 0);
    params.textureMode[1] = 1 | (TMU_TEXEL << 12) | ((1 << 1) << 21); /*0 - alpha*/
    CHECK(recompiled_mismatches(voodoo, &params) == 0);
    for (int tmu = 0; tmu < 2; tmu++)
        memset(voodoo->texture_cache[tmu][0].data, 0, TEX_WORDS * 4);
}

/* The tmu's white texel less itself weighed by the complement of its detail factor, the TMUs' LOD calculated as lod
   (4.2) from S and T gradients of 2^lod texels a pixel, under a clamp of LOD 0 to 8 and no bias: the colour and the
   aux alpha grow with the factor. TMU0 passes TMU1's on, the colour by a combine that is not a pass-through (its
   alocal is 255), so that TMU1 combines at all, and the alpha as it is. */
static void
params_detail(voodoo_params_t *params, int tmu, int bias, int scale, int max, int lod)
{
    const int64_t gradient = (int64_t) ldexp(1.0, 32 + lod / 4) * pow(2.0, (lod & 3) / 4.0); /*32 fraction bits*/

    params_triangle(params);
    params->fbzColorPath = CC_LOCALSELECT_TEX | (1 << 2) | FBZCP_TEXTURE_ENABLED; /*cc_aselect: texture alpha*/
    params->fbzMode      = FBZ_RGB_WMASK | FBZ_DEPTH_WMASK | FBZ_ALPHA_ENABLE;
    for (int t = 0; t < 2; t++) {
        const uint32_t blend = (t == tmu) ? TMU_DETAIL_BLEND : ((t == 0) ? TMU_PASS_OTHER : 0);

        params->textureMode[t]  = 1 | (blend << 12) | ((t == tmu) ? (blend << 21) : 0); /*perspective*/
        params->tLOD[t]         = (uint32_t) (32 << 6);                                 /*LOD 0 to 8.0*/
        params->tmu[t].dSdX     = gradient;
        params->tmu[t].dTdX     = 0;
        params->tmu[t].dSdY     = 0;
        params->tmu[t].dTdY     = params->tmu[t].dSdX;
        params->detail_bias[t]  = bias;
        params->detail_scale[t] = scale;
        params->detail_max[t]   = max;
    }
}

/* The detail factor runs from the detail bias, a signed LOD, down to the LOD the TMU calculates, before its bias and
   its clamp (Glide's references at grTexDetailControl: "the calculated LOD before grTexLodBiasValue is added"; tLOD
   adds the bias and then clamps), in all its 8.8 precision, shifted by the detail scale and held to the detail max;
   from the bias on it is 0, as MAME has it. Both pipelines took the LOD's integer part and the bias unsigned, and went
   negative past the bias, blending by garbage; then they took the biased and clamped LOD, as MAME does, so a magnified
   detail map faded by its smallest level's LOD. */
static void
test_detail_factor(voodoo_t *voodoo)
{
    static const struct {
        int bias, scale, lod; /*lod in 4.2*/
        int as_bias, as_scale, as_lod;
        int max;
    } same[] = {
        { 4,    7, 14, 4, 6, 12, 0xff }, /*LOD 3.5 at scale 7 is LOD 3 at scale 6: 64*/
        { 2,    2, 16, 2, 2, 8,  0xff }, /*past the bias as at it: 0*/
        { 0x3e, 0, 0,  0, 0, 0,  0xff }, /*a bias of -2 at LOD 0: 0*/
        { 8,    7, 0,  8, 6, 0,  0x90 }, /*held to the max*/
        { 6,    4, 8,  7, 4, 12, 0xff }, /*a level nearer the bias as a level further from it, at LOD 2 and 3: 64*/
    };
    voodoo_params_t a;
    voodoo_params_t b;

    for (int tmu = 0; tmu < 2; tmu++)
        for (int i = 0; i < TEX_WORDS; i++)
            voodoo->texture_cache[tmu][0].data[i] = 0xffffffff;
    for (int tmu = 0; tmu < 2; tmu++)
        for (int recompiled = 0; recompiled < 2; recompiled++) {
            for (size_t c = 0; c < sizeof(same) / sizeof(same[0]); c++) {
                params_detail(&a, tmu, same[c].bias, same[c].scale, same[c].max, same[c].lod);
                params_detail(&b, tmu, same[c].as_bias, same[c].as_scale, same[c].max, same[c].as_lod);
                CHECK(drawn_differently(voodoo, &a, &b, recompiled) == 0);
                CHECK(recompiled_mismatches(voodoo, &a) == 0);
            }
            /*the factor shows: 128 is not 64*/
            params_detail(&a, tmu, 4, 7, 0xff, 12);
            params_detail(&b, tmu, 4, 6, 0xff, 12);
            CHECK(drawn_differently(voodoo, &a, &b, recompiled) != 0);
            /*neither the clamp (here to LOD 5) nor the LOD bias (+2) moves it, at LOD 2: 64*/
            params_detail(&a, tmu, 6, 4, 0xff, 8);
            params_detail(&b, tmu, 6, 4, 0xff, 8);
            b.tLOD[tmu] = 20 | (20 << 6);
            CHECK(drawn_differently(voodoo, &a, &b, recompiled) == 0);
            CHECK(recompiled_mismatches(voodoo, &b) == 0);
            params_detail(&b, tmu, 6, 4, 0xff, 8);
            b.tLOD[tmu] |= 8 << 12;
            CHECK(drawn_differently(voodoo, &a, &b, recompiled) == 0);
            CHECK(recompiled_mismatches(voodoo, &b) == 0);
        }
    for (int tmu = 0; tmu < 2; tmu++)
        memset(voodoo->texture_cache[tmu][0].data, 0, TEX_WORDS * 4);
}

/* TREXINIT1_SEND_CONFIG, which Glide sets while it probes a board, sends the TMU configuration in place of a texel, a
   byte to a channel, blue lowest. The interpreter put the whole word in blue, so that a Voodoo2's 8D1h read as a blue
   of FFh. */
/* Whether a pixel's centre (x + 1/2, y + 1/2) is right of an edge from p to q, q below p, or on it; all in 16ths. */
static int
right_of(const int p[2], const int q[2], int x, int y)
{
    return (int64_t) (x * 16 + 8 - p[0]) * (q[1] - p[1]) >= (int64_t) (y * 16 + 8 - p[1]) * (q[0] - p[0]);
}

/* Whether Glide's rule draws a pixel of a triangle whose vertices, in 16ths, run down from v[0] to v[2]: its centre in
   the triangle, left edges and the top in, right edges and the bottom out (Glide Programming Guide, chapter 4). */
static int
centre_drawn(const int v[3][2], int x, int y)
{
    const int  centre = y * 16 + 8;
    const int *p      = (centre < v[1][1]) ? v[0] : v[1];
    const int *q      = (centre < v[1][1]) ? v[1] : v[2];
    const int  b_left = (int64_t) (v[1][0] - v[0][0]) * (v[2][1] - v[0][1]) < (int64_t) (v[1][1] - v[0][1]) * (v[2][0] - v[0][0]);

    if ((centre < v[0][1]) || (centre >= v[2][1]))
        return 0;
    if (b_left)
        return right_of(p, q, x, y) && !right_of(v[0], v[2], x, y);
    return right_of(v[0], v[2], x, y) && !right_of(p, q, x, y);
}

/* Spans hold the pixels whose centres the triangle covers. They took a pixel 7/16 left of the edge, rounding the
   edges' 16.16 x as if it had the 4 fractional bits of y: an edge 1/16 past a centre missed or took a pixel. */
static void
test_spans_cover_pixel_centres(voodoo_t *voodoo)
{
    static const int tris[][3][2] = {
        { { 69 * 16, 67 * 16 }, { 124 * 16, 84 * 16 }, { 86 * 16, 125 * 16 } }, /* B right of AC */
        { { 69 * 16, 67 * 16 }, { 14 * 16, 84 * 16 },  { 52 * 16, 125 * 16 } }, /* mirrored */
        { { 53, 41 },           { 652, 279 },          { 193, 815 }          }, /* corners off the pixel grid */
        { { 700, 41 },          { 101, 279 },          { 560, 815 }          }
    };
    voodoo_params_t params;

    params_triangle(&params);
    params.fbzColorPath = CC_LOCALSELECT_COLOR1;
    params.color1       = 0xffffffff;
    for (int t = 0; t < (int) (sizeof(tris) / sizeof(tris[0])); t++)
        for (int recompiled = 0; recompiled < 2; recompiled++) {
            const int(*v)[2] = tris[t];
            int wrong        = 0;

            params.vertexAx = v[0][0], params.vertexAy = v[0][1];
            params.vertexBx = v[1][0], params.vertexBy = v[1][1];
            params.vertexCx = v[2][0], params.vertexCy = v[2][1];
            params.sign = (int64_t) (v[1][0] - v[0][0]) * (v[2][1] - v[0][1]) < (int64_t) (v[1][1] - v[0][1]) * (v[2][0] - v[0][0]);
            draw(voodoo, &params, recompiled);
            for (int y = 0; y < 136; y++)
                for (int x = 0; x < 136; x++)
                    if ((pixel(voodoo, x, y) != 0xaaaa) != centre_drawn(v, x, y)) {
                        if (!wrong)
                            fprintf(stderr, "triangle %d%s: pixel %d,%d %s\n", t, recompiled ? " recompiled" : "", x, y,
                                    centre_drawn(v, x, y) ? "missed" : "drawn");
                        wrong++;
                    }
            CHECK(wrong == 0);
        }
}

static void
test_tmu_config_takes_the_texel(voodoo_t *voodoo)
{
    voodoo_params_t params;

    voodoo->trexInit1[0] = TREXINIT1_SEND_CONFIG;
    voodoo->tmuConfig    = 0x8d1;
    params_triangle(&params);
    params.fbzColorPath = CC_LOCALSELECT_TEX;
    for (int recompiled = 0; recompiled < 2; recompiled++) {
        draw(voodoo, &params, recompiled);
        CHECK(pixel(voodoo, 0, TRI_HEIGHT - 1) == (((0x08 >> 2) << 5) | (0xd1 >> 3)));
    }
    voodoo->trexInit1[0] = 0;
    voodoo->tmuConfig    = 0;
}

/* One channel of a TMU's combine, from its nine textureMode bits (colour at 12, alpha at 21), as the Voodoo2 spec
   gives it: ((zero_other ? 0 : other) - (sub_clocal ? local : 0)) * (factor + 1) >> 8, the factor complemented
   unless reverse_blend, plus local or local alpha, clamped, then inverted. Only the factors that need no LOD. */
static int
tmu_combined(uint32_t bits, int other, int local, int other_a, int local_a)
{
    const int mselect = (bits >> 2) & 7;
    int       factor  = (mselect == TC_MSELECT_CLOCAL) ? local : ((mselect == TC_MSELECT_AOTHER) ? other_a : ((mselect == TC_MSELECT_ALOCAL) ? local_a : 0));
    int       v       = (bits & 1) ? 0 : other;

    if (bits & (1 << 1))
        v -= local;
    if (!(bits & (1 << 5)))
        factor ^= 0xff;
    v = (v * (factor + 1)) >> 8;
    if (bits & (1 << 6))
        v += local;
    else if (bits & (1 << 7))
        v += local_a;
    v = (v < 0) ? 0 : ((v > 255) ? 255 : v);
    return (bits & (1 << 8)) ? (v ^ 0xff) : v;
}

/* A TMU's combine over its texel (local) and the unit upstream (other), as ARGB. */
static uint32_t
tmu_combined_texel(uint32_t mode, uint32_t other, uint32_t local)
{
    const uint32_t rgb   = (mode >> 12) & 0x1ff;
    const uint32_t alpha = (mode >> 21) & 0x1ff;
    const int      oa    = (int) (other >> 24);
    const int      la    = (int) (local >> 24);
    uint32_t       out   = (uint32_t) tmu_combined(alpha, oa, la, oa, la) << 24;

    for (int shift = 0; shift < 24; shift += 8)
        out |= (uint32_t) tmu_combined(rgb, (int) ((other >> shift) & 0xff), (int) ((local >> shift) & 0xff), oa, la) << shift;
    return out;
}

/* Every TMU combines its texel with the unit upstream, 0 for the last one, by all nine bits of its colour and alpha
   combine, whichever TMUs a triangle samples: TMU0 on a one-TMU board, TMU1 through a TMU0 that passes it on, TMU0
   over a TMU1 that passes its texel, and TMU1 under a TMU0 that inverts it. Each pattern of the bits but the LOD
   factors, the same for colour and alpha; the texture colour and alpha written as they are. The interpreter combined
   TMU1 only where it subtracts its texel and never inverted it, and a TMU that sampled alone not at all; the
   recompilers drew the same. Both adds at once is left out. */
static void
test_tmu_combine(voodoo_t *voodoo)
{
    static const uint32_t texel[2] = { 0xa0306090, 0x60c0a080 };
    static const uint32_t invert   = 1 << 8;
    voodoo_params_t       params;

    for (int tmu = 0; tmu < 2; tmu++)
        for (int i = 0; i < TEX_WORDS; i++)
            voodoo->texture_cache[tmu][0].data[i] = texel[tmu];
    params_triangle(&params);
    params.fbzColorPath = CC_LOCALSELECT_TEX | (1 << 2) | FBZCP_TEXTURE_ENABLED; /*texture colour and alpha*/
    params.fbzMode      = FBZ_RGB_WMASK | FBZ_DEPTH_WMASK | FBZ_ALPHA_ENABLE;
    for (int arrangement = 0; arrangement < 4; arrangement++)
        for (uint32_t bits = 0; bits < 0x200; bits++) {
            const uint32_t mode = 1 | (bits << 12) | (bits << 21); /*perspective*/
            uint32_t       want;

            if (((bits >> 2) & 7) > TC_MSELECT_ALOCAL || (bits & 0xc0) == 0xc0)
                continue;
            voodoo->dual_tmus = arrangement != 0;
            switch (arrangement) {
                case 0: /*TMU0 on a one-TMU board*/
                    params.textureMode[0] = mode;
                    params.textureMode[1] = 0;
                    want                  = tmu_combined_texel(mode, 0, texel[0]);
                    break;
                case 1: /*TMU1 through a pass-through TMU0*/
                    params.textureMode[0] = 1;
                    params.textureMode[1] = mode;
                    want                  = tmu_combined_texel(mode, 0, texel[1]);
                    break;
                case 2: /*TMU0 over a TMU1 that passes its texel*/
                    params.textureMode[0] = mode;
                    params.textureMode[1] = 1 | (TMU_TEXEL << 12) | (TMU_TEXEL << 21);
                    want                  = tmu_combined_texel(mode, texel[1], texel[0]);
                    break;
                default: /*TMU1 under a TMU0 that inverts it*/
                    params.textureMode[0] = 1 | (invert << 12) | (invert << 21);
                    params.textureMode[1] = mode;
                    want                  = tmu_combined_texel(mode, 0, texel[1]) ^ 0xffffffff;
                    break;
            }
            for (int recompiled = 0; recompiled < 2; recompiled++) {
                const uint16_t colour = (uint16_t) ((((want >> 19) & 0x1f) << 11) | (((want >> 10) & 0x3f) << 5) | ((want >> 3) & 0x1f));

                draw(voodoo, &params, recompiled);
                if (pixel(voodoo, 0, TRI_HEIGHT - 1) != colour || (aux_pixel(voodoo, 0, TRI_HEIGHT - 1) & 0xff) != (want >> 24)) {
                    fprintf(stderr, "TMU combine %d, bits %03x%s: %04x alpha %02x, want %04x alpha %02x\n", arrangement,
                            bits, recompiled ? ", recompiled" : "", pixel(voodoo, 0, TRI_HEIGHT - 1),
                            aux_pixel(voodoo, 0, TRI_HEIGHT - 1) & 0xff, colour, want >> 24);
                    failures++;
                }
            }
        }
    voodoo->dual_tmus = 1;
    for (int tmu = 0; tmu < 2; tmu++)
        memset(voodoo->texture_cache[tmu][0].data, 0, TEX_WORDS * 4);
}

/* TMU0 alone, point sampled without perspective, one texel a pixel along x (LOD 0) biased by bias quarter levels,
   between levels 0 and 8, each level of its texture one colour of its own; with the LOD dither or without. */
static void
params_lod_dither(voodoo_params_t *params, int bias, int dithered)
{
    params_triangle(params);
    params->fbzColorPath   = CC_LOCALSELECT_TEX | FBZCP_TEXTURE_ENABLED;
    params->textureMode[0] = TEXTUREMODE_LOCAL | (dithered ? TEXTUREMODE_LOD_DITHER : 0);
    params->tLOD[0]        = (uint32_t) ((32 << 6) | (bias << 12));
    params->tmu[0].dSdX    = 1LL << 32;
    params->tmu[0].dTdX    = 0;
}

/* textureMode bit 4 adds to a pixel's LOD, before the clamp, a quarter level for each step of the top two bits of
   the 4x4 ordered dither at the colour dither's place: 0 to 3/4, the SST-1 spec's 3/8 on average, in MAME's pattern.
   Each pixel of a dithered triangle is the undithered one's at its bias plus its own dither. Neither pipeline
   dithered the LOD. */
static void
test_lod_dither(voodoo_t *voodoo)
{
    static const uint8_t matrix[4][4] = {
        { 0,  8,  2,  10 },
        { 12, 4,  14, 6  },
        { 3,  11, 1,  9  },
        { 15, 7,  13, 5  }
    };
    static uint16_t undithered[4][TRI_HEIGHT][TRI_WIDTH];
    voodoo_params_t params;

    for (int lod = 0; lod <= LOD_MAX; lod++)
        for (uint32_t i = texture_offset[lod]; i < texture_offset[lod + 1]; i++)
            voodoo->texture_cache[0][0].data[i] = 0xff000000 | (uint32_t) (lod * 0x1d3b59);
    for (int bias = 4; bias < 8; bias++) /* LOD 1 to 1 3/4 */
        for (int recompiled = 0; recompiled < 2; recompiled++) {
            int mismatches = 0;

            for (int step = 0; step < 4; step++) {
                params_lod_dither(&params, bias + step, 0);
                draw(voodoo, &params, 0);
                for (int y = 0; y < TRI_HEIGHT; y++)
                    for (int x = 0; x < TRI_WIDTH; x++)
                        undithered[step][y][x] = pixel(voodoo, x, y);
            }
            params_lod_dither(&params, bias, 1);
            draw(voodoo, &params, recompiled);
            for (int y = 0; y < TRI_HEIGHT; y++)
                for (int x = 0; x < TRI_WIDTH; x++)
                    mismatches += pixel(voodoo, x, y) != undithered[matrix[y & 3][x & 3] >> 2][y][x];
            if (mismatches) {
                fprintf(stderr, "LOD dither at bias %d/4%s: %d pixels not the undithered ones at their dither\n", bias,
                        recompiled ? ", recompiled" : "", mismatches);
                failures++;
            }
        }
    memset(voodoo->texture_cache[0][0].data, 0, TEX_WORDS * 4);
}

/* A point-sampled, perspective-corrected coordinate picks the texel it lies in: S/W and T/W truncated, as MAME has them
   and as the renderer takes them without perspective. One just short of a texel edge stays on its texel, and one that
   lies exactly on an edge, through a W whose reciprocal is inexact, is on the next. Both pipelines rounded the
   quotient to the nearest 1/16, which took a coordinate up to 1/32 short of an edge onto the next texel. */
static void
test_perspective_coordinates_truncate(voodoo_t *voodoo)
{
    static const struct {
        double coord, w;
        int    texel;
    } cases[] = {
        { 2.97,  1.0, 2  },
        { 2.97,  3.0, 2  },
        { 3.0,   3.0, 3  },
        { 5.0,   5.0, 5  },
        { -2.97, 3.0, -3 },
        { -3.0,  3.0, -3 },
    };
    voodoo_params_t params;

    for (int t = 0; t < 256; t++)
        for (int s = 0; s < 256; s++)
            voodoo->texture_cache[0][0].data[s + t * 256] = 0xff000000 | ((uint32_t) (s & 31) << 19) | ((uint32_t) (t & 63) << 10);
    params_triangle(&params);
    params.fbzColorPath     = CC_LOCALSELECT_TEX | FBZCP_TEXTURE_ENABLED;
    params.textureMode[0]   = 1 | (TMU_TEXEL << 12) | (TMU_TEXEL << 21); /*perspective, point sampled*/
    params.tLOD[0]          = 0;                                         /*level 0 only*/
    params.tex_w_mask[0][0] = 255;
    params.tex_h_mask[0][0] = 255;
    params.tex_shift[0][0]  = 8;
    params.tmu[0].dSdX      = 0;
    params.tmu[0].dTdX      = 0;
    CHECK(voodoo_recompiles(voodoo, &params));
    for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        const int      texel = cases[c].texel & 255;
        const uint16_t want  = (uint16_t) (((texel & 31) << 11) | ((texel & 63) << 5));

        params.tmu[0].startS = (int64_t) (cases[c].coord * cases[c].w * 4294967296.0);
        params.tmu[0].startT = params.tmu[0].startS;
        params.tmu[0].startW = (int64_t) (cases[c].w * 4294967296.0);
        for (int recompiled = 0; recompiled < 2; recompiled++) {
            draw(voodoo, &params, recompiled);
            if (pixel(voodoo, 0, TRI_HEIGHT - 1) != want) {
                fprintf(stderr, "S, T %g over W %g%s: %04x, want texel %d (%04x)\n", cases[c].coord, cases[c].w,
                        recompiled ? ", recompiled" : "", pixel(voodoo, 0, TRI_HEIGHT - 1), cases[c].texel, want);
                failures++;
            }
        }
    }
    memset(voodoo->texture_cache[0][0].data, 0, TEX_WORDS * 4);
}

/* The pixel counters a triangle leaves, in the order fbiPixelsIn, fbiChromaFail, fbiZFuncFail, fbiAFuncFail,
   fbiPixelsOut. */
static void
counted(voodoo_t *voodoo, const voodoo_params_t *params, int recompiled, uint32_t counts[5])
{
    memset(voodoo->pixel_counters, 0, sizeof(voodoo->pixel_counters));
    draw(voodoo, params, recompiled);
    for (int c = 0; c < VOODOO_PIXEL_COUNTERS; c++)
        counts[c] = voodoo_pixel_counter(voodoo, c);
}

/* A recompiled triangle counts its pixels as the interpreter does: those written, and those the chroma key, the
   depth test and the alpha test drop (SST-1 spec 5.32 to 5.35). The recompilers counted only the pixels in. */
static void
test_recompiled_pixel_counters(voodoo_t *voodoo)
{
    static const char *const names[5] = { "in", "chroma fail", "z fail", "a fail", "out" };
    static const int         drops[4] = { 4, 2, 3, 1 }; /* the counter each triangle's test feeds */
    voodoo_params_t          params[4];

    for (int i = 0; i < 4; i++)
        params_triangle(&params[i]);
    /* the depth falls from above the aux buffer's aaaah to below it along each row */
    params[1].fbzMode |= FBZ_DEPTH_ENABLE | (DEPTHOP_LESSTHAN << 5);
    params[1].startZ = 0xffff << 12;
    params[1].dZdX   = -(0x800 << 12);
    /* the alpha rises through 80h along each row */
    params[2].alphaMode = 1 | (AFUNC_GREATERTHAN << 1) | (0x80u << 24);
    params[2].startA    = 0;
    params[2].dAdX      = 8 << 12;
    /* the key's colour in the top rows, red a step up from it below */
    params[3].fbzMode |= FBZ_CHROMAKEY;
    params[3].dRdX        = 0;
    params[3].dRdY        = 0x200;
    params[3].chromaKey   = 0x8f4f2f;
    params[3].chromaKey_r = 0x8f;
    params[3].chromaKey_g = 0x4f;
    params[3].chromaKey_b = 0x2f;

    for (int i = 0; i < 4; i++) {
        uint32_t want[5];
        uint32_t got[5];

        counted(voodoo, &params[i], 0, want);
        counted(voodoo, &params[i], 1, got);
        CHECK(want[4] > 0 && want[drops[i]] > 0);
        for (int c = 0; c < 5; c++)
            if (got[c] != want[c]) {
                fprintf(stderr, "triangle %d: recompiled %s %u, interpreted %u\n", i, names[c], got[c], want[c]);
                failures++;
            }
    }
}

/* A pixel the alpha mask drops counts in fbiAFuncFail (SST-1 spec 5.34), interpreted and recompiled: every pixel in
   is either written or dropped there. The renderers dropped it uncounted. */
static void
test_alpha_mask_counts_as_alpha_fail(voodoo_t *voodoo)
{
    voodoo_params_t params;

    params_triangle(&params);
    params.fbzColorPath = CC_LOCALSELECT_ITER_RGB;
    params.fbzMode      = FBZ_RGB_WMASK | FBZ_ALPHA_MASK;
    params.startA       = 0x80 << 12; /* a_other odd and even by turns along each row */
    params.dAdX         = 1 << 12;
    for (int recompiled = 0; recompiled < 2; recompiled++) {
        uint32_t counts[5];

        counted(voodoo, &params, recompiled, counts);
        if (!counts[VOODOO_A_FAIL] || !counts[VOODOO_PIXELS_OUT]
            || counts[VOODOO_PIXELS_IN] != counts[VOODOO_A_FAIL] + counts[VOODOO_PIXELS_OUT]) {
            fprintf(stderr, "%s alpha mask: in %u, a fail %u, out %u\n", recompiled ? "recompiled" : "interpreted",
                    counts[VOODOO_PIXELS_IN], counts[VOODOO_A_FAIL], counts[VOODOO_PIXELS_OUT]);
            failures++;
        }
    }
}

#ifndef _WIN32
/* One render thread's lines of a triangle, drawn over and over. */
typedef struct render_lines_t {
    voodoo_t              *voodoo;
    const voodoo_params_t *params;
    int                    odd_even;
} render_lines_t;

#    define RENDER_LINES_TIMES 2000

static void *
render_lines(void *arg)
{
    const render_lines_t *job = arg;

    for (int i = 0; i < RENDER_LINES_TIMES; i++) {
        voodoo_params_t copy = *job->params;

        voodoo_triangle(job->voodoo, &copy, job->odd_even);
    }
    return NULL;
}

/* Two render threads draw the even and the odd lines at once, and the pixel counters take every pixel of both, as
   they do one thread after the other. The threads added to the counters unlocked, and lost counts. */
static void
test_render_threads_count_every_pixel(voodoo_t *voodoo)
{
    static const char *const names[5] = { "in", "chroma fail", "z fail", "a fail", "out" };
    voodoo_params_t          params;

    params_triangle(&params);
    params.fbzMode |= FBZ_DEPTH_ENABLE | (DEPTHOP_LESSTHAN << 5);
    params.startZ          = 0xffff << 12;
    params.dZdX            = -(0x800 << 12);
    voodoo->render_threads = 2;
    voodoo->odd_even_mask  = 1;
    for (int recompiled = 0; recompiled < 2; recompiled++) {
        render_lines_t jobs[2] = {
            { voodoo, &params, 0 },
            { voodoo, &params, 1 }
        };
        pthread_t threads[2];
        uint32_t  want[5];
        uint32_t  got[5];

        voodoo->use_recompiler = recompiled;
        memset(voodoo->fb_mem, 0xaa, FB_SIZE);
        memset(voodoo->pixel_counters, 0, sizeof(voodoo->pixel_counters));
        render_lines(&jobs[0]);
        render_lines(&jobs[1]);
        for (int c = 0; c < VOODOO_PIXEL_COUNTERS; c++)
            want[c] = voodoo_pixel_counter(voodoo, c);
        memset(voodoo->pixel_counters, 0, sizeof(voodoo->pixel_counters));
        for (int t = 0; t < 2; t++)
            pthread_create(&threads[t], NULL, render_lines, &jobs[t]);
        for (int t = 0; t < 2; t++)
            pthread_join(threads[t], NULL);
        for (int c = 0; c < VOODOO_PIXEL_COUNTERS; c++)
            got[c] = voodoo_pixel_counter(voodoo, c);
        CHECK(want[VOODOO_Z_FAIL] > 0 && want[VOODOO_PIXELS_OUT] > 0);
        for (int c = 0; c < VOODOO_PIXEL_COUNTERS; c++)
            if (got[c] != want[c]) {
                fprintf(stderr, "%s, two render threads: %s %u, one after the other %u\n",
                        recompiled ? "recompiled" : "interpreted", names[c], got[c], want[c]);
                failures++;
            }
    }
    voodoo->render_threads = 1;
    voodoo->odd_even_mask  = 0;
}
#endif

int
main(void)
{
#ifndef HAVE_RECOMPILER
    printf("no Voodoo recompiler on this host\n");
    return 0;
#else
    voodoo_t *voodoo;

    for (int c = 0; c < 0x10000; c++) {
        rgb565[c].r = ((c >> 8) & 0xf8) | (((c >> 8) & 0xf8) >> 5);
        rgb565[c].g = ((c >> 3) & 0xfc) | (((c >> 3) & 0xfc) >> 6);
        rgb565[c].b = ((c << 3) & 0xf8) | (((c << 3) & 0xf8) >> 5);
        rgb565[c].a = 0xff;
    }
    voodoo_lod_table_init();
    voodoo = voodoo_create();

    test_untextured_texture_colour_is_black(voodoo);
    test_dest_alpha_is_low_byte_of_aux(voodoo);
    test_alpha_planes_without_alpha_test_or_blend(voodoo);
    test_alpha_planes_hold_a_sum_to_255(voodoo);
    test_alpha_mask_without_alpha_test_or_blend(voodoo);
    test_colour_factor_aother_is_a_other(voodoo);
    test_dither_matches_interpreter(voodoo);
    test_reserved_texture_factor_is_zero(voodoo);
    test_untextured_texture_alpha_is_zero(voodoo);
    test_depth_source_tests_za_color(voodoo);
    test_tmu1_alpha_combine_takes_texel_alpha(voodoo);
    test_detail_factor(voodoo);
    test_tmu_config_takes_the_texel(voodoo);
    test_tmu_combine(voodoo);
    test_lod_dither(voodoo);
    test_perspective_coordinates_truncate(voodoo);
    test_spans_cover_pixel_centres(voodoo);
    test_recompiled_pixel_counters(voodoo);
    test_alpha_mask_counts_as_alpha_fail(voodoo);
#    ifndef _WIN32
    test_render_threads_count_every_pixel(voodoo);
#    endif

    if (failures) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    return 0;
#endif
}
