#ifndef VIDEO_VOODOO_RENDER_H
#define VIDEO_VOODOO_RENDER_H

#include <86box/vid_voodoo_gfx3d.h>
#include <86box/vid_voodoo_fifo.h>

#if !(defined __amd64__ || defined _M_X64 || defined __aarch64__ || defined _M_ARM64)
#    define NO_CODEGEN
#endif

#ifndef NO_CODEGEN
void voodoo_codegen_init(voodoo_t *voodoo);
void voodoo_codegen_close(voodoo_t *voodoo);
#endif

void voodoo_lod_table_init(void);

/* The depth test: on a fail counts in fails and skips the pixel. */
#define DEPTH_TEST(comp_depth, fails)               \
    do {                                            \
        switch (depth_op) {                         \
            case DEPTHOP_NEVER:                     \
                fails++;                            \
                goto skip_pixel;                    \
            case DEPTHOP_LESSTHAN:                  \
                if (!((comp_depth) < old_depth)) {  \
                    fails++;                        \
                    goto skip_pixel;                \
                }                                   \
                break;                              \
            case DEPTHOP_EQUAL:                     \
                if (!((comp_depth) == old_depth)) { \
                    fails++;                        \
                    goto skip_pixel;                \
                }                                   \
                break;                              \
            case DEPTHOP_LESSTHANEQUAL:             \
                if (!((comp_depth) <= old_depth)) { \
                    fails++;                        \
                    goto skip_pixel;                \
                }                                   \
                break;                              \
            case DEPTHOP_GREATERTHAN:               \
                if (!((comp_depth) > old_depth)) {  \
                    fails++;                        \
                    goto skip_pixel;                \
                }                                   \
                break;                              \
            case DEPTHOP_NOTEQUAL:                  \
                if (!((comp_depth) != old_depth)) { \
                    fails++;                        \
                    goto skip_pixel;                \
                }                                   \
                break;                              \
            case DEPTHOP_GREATERTHANEQUAL:          \
                if (!((comp_depth) >= old_depth)) { \
                    fails++;                        \
                    goto skip_pixel;                \
                }                                   \
                break;                              \
            case DEPTHOP_ALWAYS:                    \
                break;                              \
        }                                           \
    } while (0)

/* The fog fogMode takes, before APPLY_FOG steps it up by one: the fog table's entry at W's float and its delta's
   step to the next, bits 27 to 20 of Z (20.12), the iterated alpha (20.12) or W's integer part (16.32). */
static inline int
voodoo_fog_alpha(const voodoo_params_t *params, int32_t z, int32_t ia, int64_t w, int32_t w_depth)
{
    switch (params->fogMode & (FOG_Z | FOG_ALPHA)) {
        case FOG_Z:
            return (z >> 20) & 0xff;
        case FOG_ALPHA:
            return CLAMP(ia >> 12);
        case FOG_W:
            return CLAMP((w >> 32) & 0xff);
        default:
            {
                const int i = (w_depth >> 10) & 0x3f;

                return params->fogTable[i].fog + ((params->fogTable[i].dfog * ((w_depth >> 2) & 0xff)) >> 10);
            }
    }
}

#define APPLY_FOG(src_r, src_g, src_b, z, ia, w)                     \
    do {                                                             \
        if (params->fogMode & FOG_CONSTANT) {                        \
            src_r += params->fogColor.r;                             \
            src_g += params->fogColor.g;                             \
            src_b += params->fogColor.b;                             \
        } else {                                                     \
            int fog_r, fog_g, fog_b, fog_a;                          \
                                                                     \
            if (!(params->fogMode & FOG_ADD)) {                      \
                fog_r = params->fogColor.r;                          \
                fog_g = params->fogColor.g;                          \
                fog_b = params->fogColor.b;                          \
            } else                                                   \
                fog_r = fog_g = fog_b = 0;                           \
                                                                     \
            if (!(params->fogMode & FOG_MULT)) {                     \
                fog_r -= src_r;                                      \
                fog_g -= src_g;                                      \
                fog_b -= src_b;                                      \
            }                                                        \
                                                                     \
            fog_a = voodoo_fog_alpha(params, z, ia, w, w_depth) + 1; \
                                                                     \
            fog_r = (fog_r * fog_a) >> 8;                            \
            fog_g = (fog_g * fog_a) >> 8;                            \
            fog_b = (fog_b * fog_a) >> 8;                            \
                                                                     \
            if (params->fogMode & FOG_MULT) {                        \
                src_r = fog_r;                                       \
                src_g = fog_g;                                       \
                src_b = fog_b;                                       \
            } else {                                                 \
                src_r += fog_r;                                      \
                src_g += fog_g;                                      \
                src_b += fog_b;                                      \
            }                                                        \
        }                                                            \
                                                                     \
        src_r = CLAMP(src_r);                                        \
        src_g = CLAMP(src_g);                                        \
        src_b = CLAMP(src_b);                                        \
    } while (0)

/* The alpha test: on a fail counts in fails and skips the pixel. */
#define ALPHA_TEST(src_a, fails)         \
    do {                                 \
        switch (alpha_func) {            \
            case AFUNC_NEVER:            \
                fails++;                 \
                goto skip_pixel;         \
            case AFUNC_LESSTHAN:         \
                if (!(src_a < a_ref)) {  \
                    fails++;             \
                    goto skip_pixel;     \
                }                        \
                break;                   \
            case AFUNC_EQUAL:            \
                if (!(src_a == a_ref)) { \
                    fails++;             \
                    goto skip_pixel;     \
                }                        \
                break;                   \
            case AFUNC_LESSTHANEQUAL:    \
                if (!(src_a <= a_ref)) { \
                    fails++;             \
                    goto skip_pixel;     \
                }                        \
                break;                   \
            case AFUNC_GREATERTHAN:      \
                if (!(src_a > a_ref)) {  \
                    fails++;             \
                    goto skip_pixel;     \
                }                        \
                break;                   \
            case AFUNC_NOTEQUAL:         \
                if (!(src_a != a_ref)) { \
                    fails++;             \
                    goto skip_pixel;     \
                }                        \
                break;                   \
            case AFUNC_GREATERTHANEQUAL: \
                if (!(src_a >= a_ref)) { \
                    fails++;             \
                    goto skip_pixel;     \
                }                        \
                break;                   \
            case AFUNC_ALWAYS:           \
                break;                   \
        }                                \
    } while (0)

#define ALPHA_BLEND(src_r, src_g, src_b, src_a)              \
    do {                                                     \
        int _a;                                              \
        int newdest_r = 0, newdest_g = 0, newdest_b = 0;     \
                                                             \
        switch (dest_afunc) {                                \
            case AFUNC_AZERO:                                \
                newdest_r = newdest_g = newdest_b = 0;       \
                break;                                       \
            case AFUNC_ASRC_ALPHA:                           \
                newdest_r = (dest_r * src_a) / 255;          \
                newdest_g = (dest_g * src_a) / 255;          \
                newdest_b = (dest_b * src_a) / 255;          \
                break;                                       \
            case AFUNC_A_COLOR:                              \
                newdest_r = (dest_r * src_r) / 255;          \
                newdest_g = (dest_g * src_g) / 255;          \
                newdest_b = (dest_b * src_b) / 255;          \
                break;                                       \
            case AFUNC_ADST_ALPHA:                           \
                newdest_r = (dest_r * dest_a) / 255;         \
                newdest_g = (dest_g * dest_a) / 255;         \
                newdest_b = (dest_b * dest_a) / 255;         \
                break;                                       \
            case AFUNC_AONE:                                 \
                newdest_r = dest_r;                          \
                newdest_g = dest_g;                          \
                newdest_b = dest_b;                          \
                break;                                       \
            case AFUNC_AOMSRC_ALPHA:                         \
                newdest_r = (dest_r * (255 - src_a)) / 255;  \
                newdest_g = (dest_g * (255 - src_a)) / 255;  \
                newdest_b = (dest_b * (255 - src_a)) / 255;  \
                break;                                       \
            case AFUNC_AOM_COLOR:                            \
                newdest_r = (dest_r * (255 - src_r)) / 255;  \
                newdest_g = (dest_g * (255 - src_g)) / 255;  \
                newdest_b = (dest_b * (255 - src_b)) / 255;  \
                break;                                       \
            case AFUNC_AOMDST_ALPHA:                         \
                newdest_r = (dest_r * (255 - dest_a)) / 255; \
                newdest_g = (dest_g * (255 - dest_a)) / 255; \
                newdest_b = (dest_b * (255 - dest_a)) / 255; \
                break;                                       \
            case AFUNC_ACOLORBEFOREFOG:                      \
                newdest_r = (dest_r * colbfog_r) / 255;      \
                newdest_g = (dest_g * colbfog_g) / 255;      \
                newdest_b = (dest_b * colbfog_b) / 255;      \
                break;                                       \
        }                                                    \
                                                             \
        switch (src_afunc) {                                 \
            case AFUNC_AZERO:                                \
                src_r = src_g = src_b = 0;                   \
                break;                                       \
            case AFUNC_ASRC_ALPHA:                           \
                src_r = (src_r * src_a) / 255;               \
                src_g = (src_g * src_a) / 255;               \
                src_b = (src_b * src_a) / 255;               \
                break;                                       \
            case AFUNC_A_COLOR:                              \
                src_r = (src_r * dest_r) / 255;              \
                src_g = (src_g * dest_g) / 255;              \
                src_b = (src_b * dest_b) / 255;              \
                break;                                       \
            case AFUNC_ADST_ALPHA:                           \
                src_r = (src_r * dest_a) / 255;              \
                src_g = (src_g * dest_a) / 255;              \
                src_b = (src_b * dest_a) / 255;              \
                break;                                       \
            case AFUNC_AONE:                                 \
                break;                                       \
            case AFUNC_AOMSRC_ALPHA:                         \
                src_r = (src_r * (255 - src_a)) / 255;       \
                src_g = (src_g * (255 - src_a)) / 255;       \
                src_b = (src_b * (255 - src_a)) / 255;       \
                break;                                       \
            case AFUNC_AOM_COLOR:                            \
                src_r = (src_r * (255 - dest_r)) / 255;      \
                src_g = (src_g * (255 - dest_g)) / 255;      \
                src_b = (src_b * (255 - dest_b)) / 255;      \
                break;                                       \
            case AFUNC_AOMDST_ALPHA:                         \
                src_r = (src_r * (255 - dest_a)) / 255;      \
                src_g = (src_g * (255 - dest_a)) / 255;      \
                src_b = (src_b * (255 - dest_a)) / 255;      \
                break;                                       \
            case AFUNC_ASATURATE:                            \
                _a        = MIN(src_a, 255 - dest_a);        \
                src_r     = (src_r * _a) / 255;              \
                src_g     = (src_g * _a) / 255;              \
                src_b     = (src_b * _a) / 255;              \
                break;                                       \
        }                                                    \
                                                             \
        src_r += newdest_r;                                  \
        src_g += newdest_g;                                  \
        src_b += newdest_b;                                  \
                                                             \
        src_r = CLAMP(src_r);                                \
        src_g = CLAMP(src_g);                                \
        src_b = CLAMP(src_b);                                \
    } while (0)

/* The pixel pipeline's stages that a triangle's pixel and a linear frame buffer write through the pipeline share
   (SST-1 spec 5.19 fbzMode, 5.20 lfbMode). */

/* The leading zeros of a 16-bit value. */
static inline int
voodoo_fls(uint16_t val)
{
    int num = 0;

    if (!(val & 0xff00)) {
        num += 8;
        val <<= 8;
    }
    if (!(val & 0xf000)) {
        num += 4;
        val <<= 4;
    }
    if (!(val & 0xc000)) {
        num += 2;
        val <<= 2;
    }
    if (!(val & 0x8000))
        num += 1;
    return num;
}

/* W as the depth buffer holds it: from the 16.32 W, a float with a 4-bit exponent (the leading zeros of the
   fraction's top 16 bits) and a 12-bit mantissa (5.19). */
static inline int32_t
voodoo_w_depth(int64_t w)
{
    int32_t depth;
    int     exp;

    if (w & 0xffff00000000LL)
        return 0;
    if (!(w & 0xffff0000))
        return 0xf001;
    exp   = voodoo_fls((uint16_t) ((uint32_t) w >> 16));
    depth = (exp << 12) + ((~(uint32_t) w >> (19 - exp)) & 0xfff) + 1;
    return depth > 0xffff ? 0xffff : depth;
}

/* The depth a pixel carries: W's (w_depth) with W buffering, else Z's (20.12); then zaColor's bias. */
static inline int32_t
voodoo_pixel_depth(const voodoo_params_t *params, int32_t z, int32_t w_depth)
{
    int32_t depth = (params->fbzMode & FBZ_W_BUFFER) ? w_depth : CLAMP16(z >> 12);

    if (params->fbzMode & FBZ_DEPTH_BIAS)
        depth = CLAMP16(depth + (int16_t) params->zaColor);
    return depth;
}

/* What the depth test holds against the buffer: the pixel's depth, or zaColor's. */
static inline uint16_t
voodoo_depth_compared(const voodoo_params_t *params, int32_t depth)
{
    return (params->fbzMode & FBZ_DEPTH_SOURCE) ? (params->zaColor & 0xffff) : (uint16_t) depth;
}

/* The destination alpha a blend reads: the alpha planes' (the auxiliary buffer), else 255. */
static inline uint8_t
voodoo_dest_alpha(const voodoo_params_t *params, uint16_t aux)
{
    return (params->fbzMode & FBZ_ALPHA_ENABLE) ? (uint8_t) aux : 0xff;
}

/* The alpha a blend leaves: the source's, the destination's or their sum held to 255, as alphaMode's alpha factors
   are one or zero (every Glide sends only those). */
static inline int
voodoo_blend_alpha(const voodoo_params_t *params, int src_a, int dest_a)
{
    const int a = ((dest_aafunc == AFUNC_AONE) ? dest_a : 0) + ((src_aafunc == AFUNC_AONE) ? src_a : 0);

    return (a > 0xff) ? 0xff : a;
}

/* What a drawn pixel leaves in the auxiliary buffer, under its write mask: its alpha with the alpha planes on, else
   its depth with depth buffering on. */
enum {
    VOODOO_AUX_KEEP,
    VOODOO_AUX_ALPHA,
    VOODOO_AUX_DEPTH
};

static inline int
voodoo_aux_write(const voodoo_params_t *params)
{
    if (!(params->fbzMode & FBZ_DEPTH_WMASK))
        return VOODOO_AUX_KEEP;
    if (params->fbzMode & FBZ_ALPHA_ENABLE)
        return VOODOO_AUX_ALPHA;
    return (params->fbzMode & FBZ_DEPTH_ENABLE) ? VOODOO_AUX_DEPTH : VOODOO_AUX_KEEP;
}

void voodoo_render_thread_1(void *param);
void voodoo_render_thread_2(void *param);
void voodoo_render_thread_3(void *param);
void voodoo_render_thread_4(void *param);
void voodoo_queue_triangle(voodoo_t *voodoo, voodoo_params_t *params);

/* The clocks the engine runs a triangle: a pixel a clock, or its setup if that is longer, as setup is pipelined with
   the previous triangle's pixels (SST-1 r1.61 fbzColorPath bit 26: 7 clocks, 16 with subpixel correction). With SLI
   each board draws every other line. */
static inline uint32_t
voodoo_triangle_clocks(const voodoo_t *voodoo)
{
    const voodoo_params_t *params  = &voodoo->params;
    const int32_t          x[3]    = { (int16_t) params->vertexAx, (int16_t) params->vertexBx, (int16_t) params->vertexCx };
    const int32_t          y[3]    = { (int16_t) params->vertexAy, (int16_t) params->vertexBy, (int16_t) params->vertexCy };
    const int32_t          clip[4] = { params->clipLeft, params->clipRight, params->clipLowY, params->clipHighY };
    const uint32_t         setup   = (params->fbzColorPath & FBZ_PARAM_ADJUST) ? VOODOO_CLOCKS_SETUP_SUBPIXEL : VOODOO_CLOCKS_SETUP;
    uint32_t               pixels  = voodoo_timing_triangle_pixels(x, y, (params->fbzMode & 1) ? clip : NULL);

    if (SLI_ENABLED)
        pixels /= 2;
    return (pixels > setup) ? pixels : setup;
}

/* Hands the triangle the parameters hold to the walker, with the NCC tables it decodes through up to date, and counts
   it in fbiTrianglesOut: what a triangle command, or the setup unit's for a triangle it does not cull, starts. */
static inline void
voodoo_walk_triangle(voodoo_t *voodoo)
{
    for (int tmu = 0; tmu < 2; tmu++) {
        if (voodoo->ncc_dirty[tmu])
            voodoo_update_ncc(voodoo, tmu);
        voodoo->ncc_dirty[tmu] = 0;
    }
    voodoo->triangles_out++;
    voodoo_chip_charge(voodoo, voodoo_triangle_clocks(voodoo));
    voodoo_queue_triangle(voodoo, &voodoo->params);
}

extern int voodoo_recomp;
extern int tris;

static __inline void
voodoo_wake_render_thread(voodoo_t *voodoo)
{
    thread_set_event(voodoo->wake_render_thread[0]); /*Wake up render thread if moving from idle*/
    if (voodoo->render_threads >= 2)
        thread_set_event(voodoo->wake_render_thread[1]); /*Wake up render thread if moving from idle*/
    if (voodoo->render_threads == 4) {
        thread_set_event(voodoo->wake_render_thread[2]); /*Wake up render thread if moving from idle*/
        thread_set_event(voodoo->wake_render_thread[3]); /*Wake up render thread if moving from idle*/
    }
}

/* Whether a render thread has triangles: queued in its ring or one under way. Its busy flag alone rises only once
   the woken thread runs, so a triangle just queued would read as idle. */
static __inline int
voodoo_render_busy(voodoo_t *voodoo)
{
    for (int i = 0; i < voodoo->render_threads; i++)
        if (!PARAM_EMPTY(i) || RENDER_VOODOO_BUSY(voodoo, i))
            return 1;
    return 0;
}

static __inline void
voodoo_wait_for_render_thread_idle(voodoo_t *voodoo)
{
    while (voodoo_render_busy(voodoo)) {
        /*The events can stay set from the last time a render thread went idle. Where they are manual-reset, the waits below would then return at once and this loop would spin*/
        thread_reset_event(voodoo->render_not_full_event[0]);
        if (voodoo->render_threads >= 2)
            thread_reset_event(voodoo->render_not_full_event[1]);
        if (voodoo->render_threads == 4) {
            thread_reset_event(voodoo->render_not_full_event[2]);
            thread_reset_event(voodoo->render_not_full_event[3]);
        }
        voodoo_wake_render_thread(voodoo);
        if (!PARAM_EMPTY(0) || RENDER_VOODOO_BUSY(voodoo, 0))
            thread_wait_event(voodoo->render_not_full_event[0], 1);
        if (voodoo->render_threads >= 2 && (!PARAM_EMPTY(1) || RENDER_VOODOO_BUSY(voodoo, 1)))
            thread_wait_event(voodoo->render_not_full_event[1], 1);
        if (voodoo->render_threads == 4 && (!PARAM_EMPTY(2) || RENDER_VOODOO_BUSY(voodoo, 2)))
            thread_wait_event(voodoo->render_not_full_event[2], 1);
        if (voodoo->render_threads == 4 && (!PARAM_EMPTY(3) || RENDER_VOODOO_BUSY(voodoo, 3)))
            thread_wait_event(voodoo->render_not_full_event[3], 1);
    }
}

/* At a retrace: what was drawn into the shown buffer since the last one goes to video memory, to be shown; what
   voodoo_gfx3d_retrace() returns. */
static __inline int
voodoo_retrace_drawing(voodoo_t *voodoo)
{
    const int state = voodoo->gfx3d ? voodoo_gfx3d_retrace(voodoo->gfx3d, voodoo) : 0;

    if (state & VOODOO_GFX3D_LANDED)
        memset(voodoo->dirty_line, 1, sizeof(voodoo->dirty_line));
    return state;
}

/* Shows the buffer at offset from the next retrace. */
static __inline void
voodoo_flip_at_retrace(voodoo_t *voodoo, uint32_t offset)
{
    thread_wait_mutex(voodoo->swap_mutex);
    voodoo->flip_offset  = offset;
    voodoo->flip_pending = 1;
    thread_release_mutex(voodoo->swap_mutex);
}

/* At a retrace, after its drawing landed: whether a buffer waits to be shown, and where it is. */
static __inline int
voodoo_flip_due(voodoo_t *voodoo, uint32_t *offset)
{
    int due;

    thread_wait_mutex(voodoo->swap_mutex);
    due                  = voodoo->flip_pending;
    *offset              = voodoo->flip_offset;
    voodoo->flip_pending = 0;
    thread_release_mutex(voodoo->swap_mutex);
    return due;
}

/* Waits for the render threads, then puts every pixel drawn into video memory, which the CPU may then read and change
   anywhere. */
static __inline void
voodoo_wait_for_video_memory(voodoo_t *voodoo)
{
    voodoo_wait_for_render_thread_idle(voodoo);
    if (voodoo->gfx3d) {
        voodoo_gfx3d_synchronize(voodoo->gfx3d);
        memset(voodoo->dirty_line, 1, sizeof(voodoo->dirty_line));
    }
}

#endif /*VIDEO_VOODOO_RENDER_H*/
