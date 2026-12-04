/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the 2D blitter's stretch rows, which draw
 *          a row of a same-format stretch in 16.16 steps, nearest or
 *          linear, RGB 565 filtered channel by channel or four bytes
 *          filtered byte by byte, with the bytes of gfx3d_blit_memory's
 *          generic path.
 *
 *          A linear row's leading columns run on the host's vector
 *          instructions where it has them: Advanced SIMD on little-
 *          endian 64-bit Arm, where it is part of the base instruction
 *          set, and SSE2 on x86-64, where it is too, so neither needs a
 *          run-time test. A build that defines GFX3D_BLIT_NOVEC, and any
 *          other host, has only the one-pixel loop.
 *
 * Authors: skiretic,
 *          Ali Mosavian
 *
 *          Copyright 2026 skiretic.
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <string.h>
#include "gfx3d_internal.h"

#if !defined(GFX3D_BLIT_NOVEC) && (defined(__aarch64__) || defined(_M_ARM64)) && !defined(__AARCH64EB__)
#    include <arm_neon.h>
#    define GFX3D_BLIT_VEC 1
#elif !defined(GFX3D_BLIT_NOVEC) && (defined(__x86_64__) || defined(_M_X64))
#    include <emmintrin.h>
#    define GFX3D_BLIT_VEC 2
#else
#    define GFX3D_BLIT_VEC 0
#endif

/* The one-pixel loop blends a pixel's four channels side by side in one 64-bit word, each in the low byte of its
   own 16-bit lane: byte 0 (blue) in bits 7:0, byte 2 (red) in 23:16, byte 1 (green) in 39:32 and byte 3 (alpha) in
   55:48. */
static inline uint64_t
lanes(uint32_t argb)
{
    return (uint64_t) (argb & 0x00ff00ffu) | ((uint64_t) (argb & 0xff00ff00u) << 24);
}

static inline uint32_t
unlanes(uint64_t x)
{
    return (uint32_t) (x & 0x00ff00ffu) | (uint32_t) ((x >> 24) & 0xff00ff00u);
}

/* Each lane (x0 * (256 - w) + x1 * w) >> 8, as gfx3d_lerp_argb weighs a channel: a lane's sum is at most
   255 * 256, so one 64-bit multiply carries no lane into the next, and the mask clears what the shift brings down
   from the lane above. */
static inline uint64_t
lerp_lanes(uint64_t x0, uint64_t x1, uint32_t w)
{
    return ((x0 * (uint64_t) (256 - w) + x1 * (uint64_t) w) >> 8) & 0x00ff00ff00ff00ffull;
}

/* An RGB 565 pixel unpacked as gfx3d_unpack_color unpacks it, in lanes, as the OR of one entry for its low byte
   and one for its high byte: every bit of the unpacked colour comes from one byte alone. Green's six bits are the
   high byte's 2:0 over the low byte's 7:5, its top two repeated at the bottom being the high byte's 2:1. */
#define LANES565_LO(l) \
    ((uint64_t) ((((l) & 31) << 3) | (((l) & 31) >> 2)) | ((uint64_t) (((l) >> 5) << 2) << 32))
#define LANES565_HI(h)                                                             \
    (((uint64_t) 0xff << 48) | ((uint64_t) ((((h) >> 3) << 3) | ((h) >> 5)) << 16) \
     | ((uint64_t) ((((h) & 7) << 5) | (((h) & 7) >> 1)) << 32))
#define TAB4(f, n)  f(n), f((n) + 1), f((n) + 2), f((n) + 3)
#define TAB16(f, n) TAB4(f, n), TAB4(f, (n) + 4), TAB4(f, (n) + 8), TAB4(f, (n) + 12)
#define TAB64(f, n) TAB16(f, n), TAB16(f, (n) + 16), TAB16(f, (n) + 32), TAB16(f, (n) + 48)
#define TAB256(f)   TAB64(f, 0), TAB64(f, 64), TAB64(f, 128), TAB64(f, 192)
static const uint64_t lanes565[2][256] = {
    { TAB256(LANES565_LO) },
    { TAB256(LANES565_HI) }
};
#undef TAB256
#undef TAB64
#undef TAB16
#undef TAB4
#undef LANES565_HI
#undef LANES565_LO

/* ARGB8888 packed to RGB 565 as gfx3d_pack_color packs it. */
static inline uint32_t
pack565(uint32_t c)
{
    return ((c >> 8) & 0xf800) | ((c >> 5) & 0x07e0) | ((c >> 3) & 0x001f);
}

/* The one-pixel loop over w columns from d: column col reads texel sx = sx0 + (acc >> 16), acc = xph + (xskip +
   col) * xinc, its neighbour the next texel below sxlim and itself from there. A linear pixel's four texels go into
   lanes (through the tables for RGB 565), are blended along x on both rows and then between them, and are packed;
   a nearest one is its texel's bytes. Every texel of a pixel is read before the pixel is stored, as the generic
   path does. four and linear are constants at each call, which lets the compiler drop their tests. */
static inline void
stretch_row(uint8_t *d, const uint8_t *s0, const uint8_t *s1, int four, int linear, int w, uint32_t xskip, int sx0,
            uint32_t xph, uint32_t xinc, uint32_t wy, int sxlim)
{
    const unsigned int bytes = four ? 4 : 2;

#define LANES(p) (four ? lanes(gfx3d_load_le(p, 4)) : (lanes565[0][(p)[0]] | lanes565[1][(p)[1]]))
    for (int col = 0; col < w; col++) {
        const uint32_t acc = xph + (xskip + (uint32_t) col) * xinc;
        const size_t   sx  = (size_t) (sx0 + (int) (acc >> 16));
        uint8_t       *dp  = d + (size_t) col * bytes;

        if (linear) {
            const size_t   sxb = ((int) sx < sxlim) ? (sx + 1) : sx;
            const uint32_t wx  = (acc & 0xffff) >> 8;
            const uint64_t top = lerp_lanes(LANES(s0 + sx * bytes), LANES(s0 + sxb * bytes), wx);
            const uint64_t bot = lerp_lanes(LANES(s1 + sx * bytes), LANES(s1 + sxb * bytes), wx);
            const uint32_t c   = unlanes(lerp_lanes(top, bot, wy));

            gfx3d_store_le(dp, bytes, four ? c : pack565(c));
        } else
            gfx3d_store_le(dp, bytes, gfx3d_load_le(s0 + sx * bytes, bytes));
    }
#undef LANES
}

#if GFX3D_BLIT_VEC
/* Of w columns, the leading ones whose neighbour texel lies below sxlim: the texel index never falls along a row
   (acc does not wrap), so they are those with acc below (sxlim - sx0) << 16. */
static int
unclamped(int w, uint32_t xskip, int sx0, uint32_t xph, uint32_t xinc, int sxlim)
{
    const int64_t k = (int64_t) sxlim - (int64_t) sx0;
    uint64_t      t;
    uint64_t      j;

    if (k <= 0)
        return 0;
    t = (uint64_t) k << 16;
    if ((uint64_t) xph >= t)
        return 0;
    if (!xinc)
        return w;
    j = (t - xph + xinc - 1) / xinc;
    if (j <= (uint64_t) xskip)
        return 0;
    j -= (uint64_t) xskip;
    return (j < (uint64_t) w) ? (int) j : w;
}

/* Whether the an bytes at a and the bn bytes at b share none. */
static inline int
disjoint(const uint8_t *a, size_t an, const uint8_t *b, size_t bn)
{
    const uintptr_t ua = (uintptr_t) a;
    const uintptr_t ub = (uintptr_t) b;

    return ((ua + an) <= ub) || ((ub + bn) <= ua);
}
#endif

/* The vector loops draw n columns of a linear row, n a multiple of their step, each column's neighbour below
   sxlim. They read a texel and its neighbour with one small load, the bytes the one-pixel loop reads, and store
   whole steps, so they touch nothing past the runs the caller holds; nothing needs alignment. A step reads all its
   texels before it stores any pixel, so the caller keeps them to rows whose destination is clear of the source.
   A blend is t = (c0 << 8) + c1 * w - c0 * w in 16 bits: its exact value c0 * (256 - w) + c1 * w lies in 0 to 65280,
   so the wrapping sum is exact and t >> 8 is the channel gfx3d_lerp_argb gives. The position is kept twice: as the
   16.16 accumulator the texel indexes come from, and as its low 16 bits in one lane per pixel, stepped by a
   wrapping 16-bit add, whose high byte is the weight. */
#if GFX3D_BLIT_VEC == 1
static inline uint8x8_t
vlerp(uint8x8_t c0, uint8x8_t c1, uint8x8_t w)
{
    uint16x8_t t = vshll_n_u8(c0, 8);

    t = vmlal_u8(t, c1, w);
    t = vmlsl_u8(t, c0, w);
    return vshrn_n_u16(t, 8);
}

static inline uint8x16_t
vlerp16(uint8x16_t c0, uint8x16_t c1, uint8x16_t w)
{
    uint16x8_t lo = vshll_n_u8(vget_low_u8(c0), 8);
    uint16x8_t hi = vshll_high_n_u8(c0, 8);

    lo = vmlal_u8(lo, vget_low_u8(c1), vget_low_u8(w));
    lo = vmlsl_u8(lo, vget_low_u8(c0), vget_low_u8(w));
    hi = vmlal_high_u8(hi, c1, w);
    hi = vmlsl_high_u8(hi, c0, w);
    return vshrn_high_n_u16(vshrn_n_u16(lo, 8), hi, 8);
}

/* Eight RGB 565 texels unpacked to three vectors of channels: each channel's byte with its top bits inserted
   below it, as gfx3d_unpack_color repeats them. Alpha is FFh on every texel, so its blend is FFh, which the pack
   drops. */
static inline void
vexpand565(uint16x8_t v, uint8x8_t *r, uint8x8_t *g, uint8x8_t *b)
{
    uint8x8_t r5 = vshrn_n_u16(v, 8);
    uint8x8_t g6 = vshrn_n_u16(v, 3);
    uint8x8_t b5 = vshl_n_u8(vmovn_u16(v), 3);

    *r = vsri_n_u8(r5, r5, 5);
    *g = vsri_n_u8(g6, g6, 6);
    *b = vsri_n_u8(b5, b5, 5);
}

/* Eight pixels of channels packed to RGB 565: red's byte high, green's inserted 5 below, blue's 11 below. */
static inline uint16x8_t
vpack565(uint8x8_t r, uint8x8_t g, uint8x8_t b)
{
    uint16x8_t t = vshll_n_u8(r, 8);

    t = vsriq_n_u16(t, vshll_n_u8(g, 8), 5);
    return vsriq_n_u16(t, vshll_n_u8(b, 8), 11);
}

/* Two RGB 565 texel pairs (a texel and its neighbour each), the first in the low half. */
static inline uint64_t
pair565(const uint8_t *p0, const uint8_t *p1)
{
    uint32_t a;
    uint32_t b;

    memcpy(&a, p0, 4);
    memcpy(&b, p1, 4);
    return (uint64_t) a | ((uint64_t) b << 32);
}

/* n columns of a linear RGB 565 row, 8 a step. */
static void
stretch_row_v565(uint8_t *d, const uint8_t *s0, const uint8_t *s1, int n, uint32_t xskip, int sx0, uint32_t xph,
                 uint32_t xinc, uint32_t wy)
{
    uint32_t         xa = xph + xskip * xinc;
    uint16_t         f[8];
    uint16x8_t       xf;
    const uint16x8_t xstep = vdupq_n_u16((uint16_t) (xinc * 8u));
    const uint8x8_t  wyv   = vdup_n_u8((uint8_t) wy);

    for (int i = 0; i < 8; i++)
        f[i] = (uint16_t) (xa + (uint32_t) i * xinc);
    xf = vld1q_u16(f);
    for (int col = 0; col < n; col += 8, d += 16) {
        uint64_t   p[4];
        uint64_t   q[4];
        uint16x8_t a0;
        uint16x8_t a1;
        uint16x8_t b0;
        uint16x8_t b1;
        uint8x8_t  tlr, tlg, tlb, trr, trg, trb, blr, blg, blb, brr, brg, brb;
        uint8x8_t  wx;

        for (int i = 0; i < 4; i++) {
            size_t o0;
            size_t o1;

            o0 = (size_t) (sx0 + (int) (xa >> 16)) * 2;
            xa += xinc;
            o1 = (size_t) (sx0 + (int) (xa >> 16)) * 2;
            xa += xinc;
            p[i] = pair565(s0 + o0, s0 + o1);
            q[i] = pair565(s1 + o0, s1 + o1);
        }
        /* lanes left 0, right 0, left 1, right 1, ...; the unzips part the eight left texels from the right */
        a0 = vreinterpretq_u16_u64(vcombine_u64(vcreate_u64(p[0]), vcreate_u64(p[1])));
        a1 = vreinterpretq_u16_u64(vcombine_u64(vcreate_u64(p[2]), vcreate_u64(p[3])));
        b0 = vreinterpretq_u16_u64(vcombine_u64(vcreate_u64(q[0]), vcreate_u64(q[1])));
        b1 = vreinterpretq_u16_u64(vcombine_u64(vcreate_u64(q[2]), vcreate_u64(q[3])));
        vexpand565(vuzp1q_u16(a0, a1), &tlr, &tlg, &tlb);
        vexpand565(vuzp2q_u16(a0, a1), &trr, &trg, &trb);
        vexpand565(vuzp1q_u16(b0, b1), &blr, &blg, &blb);
        vexpand565(vuzp2q_u16(b0, b1), &brr, &brg, &brb);
        wx  = vshrn_n_u16(xf, 8);
        xf  = vaddq_u16(xf, xstep);
        tlr = vlerp(vlerp(tlr, trr, wx), vlerp(blr, brr, wx), wyv);
        tlg = vlerp(vlerp(tlg, trg, wx), vlerp(blg, brg, wx), wyv);
        tlb = vlerp(vlerp(tlb, trb, wx), vlerp(blb, brb, wx), wyv);
        vst1q_u8(d, vreinterpretq_u8_u16(vpack565(tlr, tlg, tlb)));
    }
}

/* n columns of a linear row of four bytes, 4 a step: the sixteen bytes of four pixels blend in place. */
static void
stretch_row_v8888(uint8_t *d, const uint8_t *s0, const uint8_t *s1, int n, uint32_t xskip, int sx0, uint32_t xph,
                  uint32_t xinc, uint32_t wy)
{
    /* the high byte of each pixel's position lane, on that pixel's four bytes */
    static const uint8_t wsel[16] = { 1, 1, 1, 1, 3, 3, 3, 3, 5, 5, 5, 5, 7, 7, 7, 7 };
    uint32_t             xa       = xph + xskip * xinc;
    uint16_t             f[8];
    uint16x8_t           xf;
    const uint16x8_t     xstep = vdupq_n_u16((uint16_t) (xinc * 4u));
    const uint8x16_t     wyv   = vdupq_n_u8((uint8_t) wy);
    const uint8x16_t     sel   = vld1q_u8(wsel);

    for (int i = 0; i < 8; i++)
        f[i] = (uint16_t) (xa + (uint32_t) (i & 3) * xinc);
    xf = vld1q_u16(f);
    for (int col = 0; col < n; col += 4, d += 16) {
        uint8x8_t  p[4];
        uint8x8_t  q[4];
        uint32x4_t a0;
        uint32x4_t a1;
        uint32x4_t b0;
        uint32x4_t b1;
        uint8x16_t wx;
        uint8x16_t top;
        uint8x16_t bot;

        for (int i = 0; i < 4; i++) {
            const size_t o = (size_t) (sx0 + (int) (xa >> 16)) * 4;

            xa += xinc;
            p[i] = vld1_u8(s0 + o);
            q[i] = vld1_u8(s1 + o);
        }
        /* lanes left 0, right 0, left 1, right 1; the unzips part the four left texels from the right */
        a0  = vreinterpretq_u32_u8(vcombine_u8(p[0], p[1]));
        a1  = vreinterpretq_u32_u8(vcombine_u8(p[2], p[3]));
        b0  = vreinterpretq_u32_u8(vcombine_u8(q[0], q[1]));
        b1  = vreinterpretq_u32_u8(vcombine_u8(q[2], q[3]));
        wx  = vqtbl1q_u8(vreinterpretq_u8_u16(xf), sel);
        xf  = vaddq_u16(xf, xstep);
        top = vlerp16(vreinterpretq_u8_u32(vuzp1q_u32(a0, a1)), vreinterpretq_u8_u32(vuzp2q_u32(a0, a1)), wx);
        bot = vlerp16(vreinterpretq_u8_u32(vuzp1q_u32(b0, b1)), vreinterpretq_u8_u32(vuzp2q_u32(b0, b1)), wx);
        vst1q_u8(d, vlerp16(top, bot, wyv));
    }
}
#endif

#if GFX3D_BLIT_VEC == 2
/* SSE2 only: every channel in the low byte of a 16-bit lane. A blend's subtraction, multiply and add keep the low
   16 bits, which is exact as above, and the logical shift leaves the channel. */
static inline __m128i
vlerp(__m128i c0, __m128i c1, __m128i w)
{
    const __m128i t = _mm_mullo_epi16(_mm_sub_epi16(c1, c0), w);

    return _mm_srli_epi16(_mm_add_epi16(_mm_slli_epi16(c0, 8), t), 8);
}

/* Eight RGB 565 texels unpacked to three vectors of channels, each with its top bits repeated below it. */
static inline void
vexpand565(__m128i v, __m128i *r, __m128i *g, __m128i *b)
{
    *r = _mm_or_si128(_mm_and_si128(_mm_srli_epi16(v, 8), _mm_set1_epi16(0xf8)), _mm_srli_epi16(v, 13));
    *g = _mm_or_si128(_mm_and_si128(_mm_srli_epi16(v, 3), _mm_set1_epi16(0xfc)),
                      _mm_and_si128(_mm_srli_epi16(v, 9), _mm_set1_epi16(0x03)));
    *b = _mm_or_si128(_mm_and_si128(_mm_slli_epi16(v, 3), _mm_set1_epi16(0xf8)),
                      _mm_and_si128(_mm_srli_epi16(v, 2), _mm_set1_epi16(0x07)));
}

/* Eight pixels of channels packed to RGB 565, each channel's top bits. */
static inline __m128i
vpack565(__m128i r, __m128i g, __m128i b)
{
    const __m128i hi  = _mm_slli_epi16(_mm_and_si128(r, _mm_set1_epi16(0xf8)), 8);
    const __m128i mid = _mm_slli_epi16(_mm_and_si128(g, _mm_set1_epi16(0xfc)), 3);

    return _mm_or_si128(_mm_or_si128(hi, mid), _mm_srli_epi16(b, 3));
}

/* Four RGB 565 texel pairs (a texel and its neighbour each) at byte offsets o[0..3] of row s, as 16-bit lanes
   left 0, right 0, left 1, right 1, ... */
static inline __m128i
quad565(const uint8_t *s, const size_t *o)
{
    int32_t v[4];

    for (int i = 0; i < 4; i++)
        memcpy(&v[i], s + o[i], 4);
    return _mm_unpacklo_epi64(_mm_unpacklo_epi32(_mm_cvtsi32_si128(v[0]), _mm_cvtsi32_si128(v[1])),
                              _mm_unpacklo_epi32(_mm_cvtsi32_si128(v[2]), _mm_cvtsi32_si128(v[3])));
}

/* The sixteen 16-bit lanes of a0 then a1, parted into the eight even ones and the eight odd ones, in order. */
static inline void
vunzip16(__m128i a0, __m128i a1, __m128i *even, __m128i *odd)
{
    const __m128i t0 = _mm_unpacklo_epi16(a0, a1); /* 0 8 1 9 2 10 3 11 */
    const __m128i t1 = _mm_unpackhi_epi16(a0, a1); /* 4 12 5 13 6 14 7 15 */
    const __m128i u0 = _mm_unpacklo_epi16(t0, t1); /* 0 4 8 12 1 5 9 13 */
    const __m128i u1 = _mm_unpackhi_epi16(t0, t1); /* 2 6 10 14 3 7 11 15 */

    *even = _mm_unpacklo_epi16(u0, u1);
    *odd  = _mm_unpackhi_epi16(u0, u1);
}

/* The eight 32-bit lanes of a0 then a1, parted likewise. */
static inline void
vunzip32(__m128i a0, __m128i a1, __m128i *even, __m128i *odd)
{
    const __m128i t0 = _mm_unpacklo_epi32(a0, a1); /* 0 4 1 5 */
    const __m128i t1 = _mm_unpackhi_epi32(a0, a1); /* 2 6 3 7 */

    *even = _mm_unpacklo_epi32(t0, t1);
    *odd  = _mm_unpackhi_epi32(t0, t1);
}

/* n columns of a linear RGB 565 row, 8 a step. */
static void
stretch_row_v565(uint8_t *d, const uint8_t *s0, const uint8_t *s1, int n, uint32_t xskip, int sx0, uint32_t xph,
                 uint32_t xinc, uint32_t wy)
{
    uint32_t      xa = xph + xskip * xinc;
    uint16_t      pos[8];
    __m128i       xf;
    const __m128i xstep = _mm_set1_epi16((short) (uint16_t) (xinc * 8u));
    const __m128i wyv   = _mm_set1_epi16((short) wy);

    for (int i = 0; i < 8; i++)
        pos[i] = (uint16_t) (xa + (uint32_t) i * xinc);
    xf = _mm_loadu_si128((const __m128i *) pos);
    for (int col = 0; col < n; col += 8, d += 16) {
        size_t  o[8];
        __m128i tl, tr, bl, br, wx;
        __m128i tlr, tlg, tlb, trr, trg, trb, blr, blg, blb, brr, brg, brb;

        for (int i = 0; i < 8; i++) {
            o[i] = (size_t) (sx0 + (int) (xa >> 16)) * 2;
            xa += xinc;
        }
        vunzip16(quad565(s0, o), quad565(s0, o + 4), &tl, &tr);
        vunzip16(quad565(s1, o), quad565(s1, o + 4), &bl, &br);
        vexpand565(tl, &tlr, &tlg, &tlb);
        vexpand565(tr, &trr, &trg, &trb);
        vexpand565(bl, &blr, &blg, &blb);
        vexpand565(br, &brr, &brg, &brb);
        wx  = _mm_srli_epi16(xf, 8);
        xf  = _mm_add_epi16(xf, xstep);
        tlr = vlerp(vlerp(tlr, trr, wx), vlerp(blr, brr, wx), wyv);
        tlg = vlerp(vlerp(tlg, trg, wx), vlerp(blg, brg, wx), wyv);
        tlb = vlerp(vlerp(tlb, trb, wx), vlerp(blb, brb, wx), wyv);
        _mm_storeu_si128((__m128i *) d, vpack565(tlr, tlg, tlb));
    }
}

/* n columns of a linear row of four bytes, 4 a step: the bytes widened to 16-bit lanes against zero, blended and
   narrowed by the saturating pack, which never saturates on 0 to 255. Each pixel's position sits on the lanes of
   its four bytes. */
static void
stretch_row_v8888(uint8_t *d, const uint8_t *s0, const uint8_t *s1, int n, uint32_t xskip, int sx0, uint32_t xph,
                  uint32_t xinc, uint32_t wy)
{
    uint32_t      xa = xph + xskip * xinc;
    uint16_t      pos[16];
    __m128i       xlo;
    __m128i       xhi;
    const __m128i xstep = _mm_set1_epi16((short) (uint16_t) (xinc * 4u));
    const __m128i wyv   = _mm_set1_epi16((short) wy);
    const __m128i zero  = _mm_setzero_si128();

    for (int i = 0; i < 16; i++)
        pos[i] = (uint16_t) (xa + (uint32_t) (i >> 2) * xinc);
    xlo = _mm_loadu_si128((const __m128i *) pos);
    xhi = _mm_loadu_si128((const __m128i *) (pos + 8));
    for (int col = 0; col < n; col += 4, d += 16) {
        __m128i p[4];
        __m128i q[4];
        __m128i tl, tr, bl, br, wlo, whi, lo, hi;

        for (int i = 0; i < 4; i++) {
            const size_t o = (size_t) (sx0 + (int) (xa >> 16)) * 4;

            xa += xinc;
            p[i] = _mm_loadl_epi64((const __m128i *) (s0 + o));
            q[i] = _mm_loadl_epi64((const __m128i *) (s1 + o));
        }
        /* 32-bit lanes left 0, right 0, left 1, right 1 in each */
        vunzip32(_mm_unpacklo_epi64(p[0], p[1]), _mm_unpacklo_epi64(p[2], p[3]), &tl, &tr);
        vunzip32(_mm_unpacklo_epi64(q[0], q[1]), _mm_unpacklo_epi64(q[2], q[3]), &bl, &br);
        wlo = _mm_srli_epi16(xlo, 8);
        whi = _mm_srli_epi16(xhi, 8);
        xlo = _mm_add_epi16(xlo, xstep);
        xhi = _mm_add_epi16(xhi, xstep);
        lo  = vlerp(vlerp(_mm_unpacklo_epi8(tl, zero), _mm_unpacklo_epi8(tr, zero), wlo),
                    vlerp(_mm_unpacklo_epi8(bl, zero), _mm_unpacklo_epi8(br, zero), wlo), wyv);
        hi  = vlerp(vlerp(_mm_unpackhi_epi8(tl, zero), _mm_unpackhi_epi8(tr, zero), whi),
                    vlerp(_mm_unpackhi_epi8(bl, zero), _mm_unpackhi_epi8(br, zero), whi), wyv);
        _mm_storeu_si128((__m128i *) d, _mm_packus_epi16(lo, hi));
    }
}
#endif

void
gfx3d_blit_stretch_row(const gfx3d_stretch_row_t *row, int vector)
{
    const unsigned int bytes = row->four ? 4 : 2;
    int                nv    = 0; /* columns the vector loop drew */

#if GFX3D_BLIT_VEC
    /* the leading columns with a neighbour, in whole steps, when the destination is clear of both source rows */
    if (vector && row->linear) {
        const size_t dn = (size_t) row->w * bytes;

        nv = unclamped(row->w, row->xskip, row->sx0, row->xph, row->xinc, row->sxlim) & (row->four ? ~3 : ~7);
        if (nv && disjoint(row->d, dn, row->s0, row->span) && disjoint(row->d, dn, row->s1, row->span)) {
            if (row->four)
                stretch_row_v8888(row->d, row->s0, row->s1, nv, row->xskip, row->sx0, row->xph, row->xinc, row->wy);
            else
                stretch_row_v565(row->d, row->s0, row->s1, nv, row->xskip, row->sx0, row->xph, row->xinc, row->wy);
        } else
            nv = 0;
    }
#else
    (void) vector;
#endif
    /* the rest, each combination its own copy of the loop */
    if (row->four && row->linear)
        stretch_row(row->d + (size_t) nv * bytes, row->s0, row->s1, 1, 1, row->w - nv, row->xskip + (uint32_t) nv,
                    row->sx0, row->xph, row->xinc, row->wy, row->sxlim);
    else if (row->four)
        stretch_row(row->d, row->s0, row->s1, 1, 0, row->w, row->xskip, row->sx0, row->xph, row->xinc, row->wy,
                    row->sxlim);
    else if (row->linear)
        stretch_row(row->d + (size_t) nv * bytes, row->s0, row->s1, 0, 1, row->w - nv, row->xskip + (uint32_t) nv,
                    row->sx0, row->xph, row->xinc, row->wy, row->sxlim);
    else
        stretch_row(row->d, row->s0, row->s1, 0, 0, row->w, row->xskip, row->sx0, row->xph, row->xinc, row->wy,
                    row->sxlim);
}

/* n pixels of bytes each from texels at s on, as gfx3d_blit_stepped_row says. Inlined for each size of pixel. */
__attribute__((always_inline)) static inline void
stepped_pixels(uint8_t *d, const uint8_t *s, const size_t bytes, int n, uint64_t gone, const size_t whole, const uint32_t part,
               const uint32_t denominator)
{
    for (; n > 0; n--) {
        memcpy(d, s, bytes);
        d += bytes;
        s += whole * bytes;
        gone += part;
        if (gone >= denominator) {
            gone -= denominator;
            s += bytes;
        }
    }
}

void
gfx3d_blit_stepped_row(uint8_t *d, const uint8_t *s, unsigned int bytes, int n, uint64_t gone, size_t whole, uint32_t part,
                       uint32_t denominator)
{
    switch (bytes) {
        case 1:
            stepped_pixels(d, s, 1, n, gone, whole, part, denominator);
            break;
        case 2:
            stepped_pixels(d, s, 2, n, gone, whole, part, denominator);
            break;
        case 3:
            stepped_pixels(d, s, 3, n, gone, whole, part, denominator);
            break;
        default:
            stepped_pixels(d, s, 4, n, gone, whole, part, denominator);
            break;
    }
}

int
gfx3d_blit_stretch_vector(void)
{
    return GFX3D_BLIT_VEC;
}
