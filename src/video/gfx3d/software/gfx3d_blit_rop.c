/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the 2D blitter's raster operation rows,
 *          apart from gfx3d_blit.c so that their loops stay out of its
 *          paths: runs of pixels whose every outcome works bit by bit on
 *          P, S and D, a machine word at a time without keys and a pixel
 *          at a time through them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <string.h>
#include <86box/gfx3d.h>
#include "gfx3d_internal.h"

int
gfx3d_blit_rop_store(const gfx3d_blit_t *op, const gfx3d_blit_outcome_t *outcome, uint32_t ones, gfx3d_rop_store_t *store)
{
    int keeps = 1;

    store->stores = 0;
    if (outcome->action == GFX3D_BLIT_STORE_NOTHING)
        return 1;
    if (outcome->action == GFX3D_BLIT_STORE_AVERAGE) /* its sums carry from bit to bit */
        return 0;
    /* every step works bit by bit, so P, S and D of all clear and all set bits tell each bit's eight cases: the
       result's over all 32 bits, as the result key sees the bits of P and S past the pixel's own */
    for (unsigned int i = 0; i < 8; i++) {
        const uint32_t p = (i & 4) ? UINT32_MAX : 0;
        const uint32_t s = (i & 2) ? UINT32_MAX : 0;
        const uint32_t d = (i & 1) ? UINT32_MAX : 0;
        uint32_t       r = (outcome->action == GFX3D_BLIT_STORE_KEY_XOR) ? (s ^ op->xor_value)
                                                                         : gfx3d_rop3(outcome->rop, p, s, d);

        store->result[i] = r;
        r                = (r & ~op->result_clear) | op->result_set;
        store->table[i]  = ((r & op->write_mask) | (d & ~op->write_mask)) & ones;
        keeps            = keeps && (store->table[i] == (d & ones));
    }
    store->stores = !keeps; /* one that leaves D as it is stores nothing */
    return 1;
}

/* The bits of a format's pixel that hold each of its channels, alpha first, for the formats whose every channel
   is one run of bits that unpacks in its order; 0 for a channel the format does not hold. */
static const uint32_t *
channel_fields(gfx3d_format_t format)
{
    static const uint32_t rgb332[4]      = { 0, 0xe0, 0x1c, 0x03 };
    static const uint32_t argb1555[4]    = { 0x8000, 0x7c00, 0x03e0, 0x001f };
    static const uint32_t xrgb1555[4]    = { 0, 0x7c00, 0x03e0, 0x001f };
    static const uint32_t rgb565[4]      = { 0, 0xf800, 0x07e0, 0x001f };
    static const uint32_t argb4444[4]    = { 0xf000, 0x0f00, 0x00f0, 0x000f };
    static const uint32_t rgb888[4]      = { 0, 0xff0000, 0x00ff00, 0x0000ff };
    static const uint32_t argb8888[4]    = { 0xff000000, 0xff0000, 0x00ff00, 0x0000ff };
    static const uint32_t argb2101010[4] = { 0xc0000000, 0x3fc00000, 0x000ff000, 0x000003fc }; /* the top 8 of 10 */
    static const uint32_t byte[4]        = { 0, 0xff, 0, 0 };

    switch (format) {
        case GFX3D_FMT_RGB332:
            return rgb332;
        case GFX3D_FMT_ARGB1555:
            return argb1555;
        case GFX3D_FMT_XRGB1555:
            return xrgb1555;
        case GFX3D_FMT_RGB565:
            return rgb565;
        case GFX3D_FMT_ARGB4444:
            return argb4444;
        case GFX3D_FMT_RGB888:
        case GFX3D_FMT_XRGB8888:
        case GFX3D_FMT_XRGB8888_LOW2:
            return rgb888;
        case GFX3D_FMT_ARGB8888:
            return argb8888;
        case GFX3D_FMT_ARGB2101010:
            return argb2101010;
        case GFX3D_FMT_CI8:
        case GFX3D_FMT_Y8:
            return byte;
        default:
            return NULL;
    }
}

void
gfx3d_blit_rop_key(const gfx3d_color_key_t *key, gfx3d_rop_key_t *out)
{
    const uint32_t *fields = (key->mode == GFX3D_KEY_RANGE) ? channel_fields(key->format) : NULL;

    out->on      = key->mode != GFX3D_KEY_OFF;
    out->mask    = ((key->mode == GFX3D_KEY_EQUAL) || (key->mode == GFX3D_KEY_NOT_EQUAL)) ? key->mask : 0;
    out->key     = key->key;
    out->differs = key->mode != GFX3D_KEY_EQUAL; /* as a key that is off: nothing differs under no mask */
    out->fields  = 0;
    out->whole   = ((key->mode == GFX3D_KEY_RANGE) && !fields) ? key : NULL;
    for (unsigned int c = 0; fields && (c < 4); c++)
        if (fields[c]) {
            out->field[out->fields] = fields[c];
            out->low[out->fields]   = key->low & fields[c];
            out->high[out->fields]  = key->high & fields[c];
            out->fields++;
        }
}

/* Whether a key matches v: as gfx3d_color_key_matches, a range by the channels' bits as the pixel stores them, which
   order as the channels they unpack to. */
static inline int
key_matches(const gfx3d_rop_key_t *key, uint32_t v)
{
    if (key->whole)
        return gfx3d_color_key_matches(key->whole, v);
    if (!key->fields)
        return (((v ^ key->key) & key->mask) == 0) != key->differs;
    for (unsigned int f = 0; f < key->fields; f++)
        if (((v & key->field[f]) < key->low[f]) || ((v & key->field[f]) > key->high[f]))
            return 0;
    return 1;
}

/* A pixel's value in every pixel of a word of memory. */
static uint64_t
word_of(uint32_t v, unsigned int bytes)
{
    switch (bytes) {
        case 1:
            return (v & 0xff) * UINT64_C(0x0101010101010101);
        case 2:
            return (v & 0xffff) * UINT64_C(0x0001000100010001);
        default:
            return (uint64_t) v | ((uint64_t) v << 32);
    }
}

/* A store's table with P's bits taken: the four cases of S and D that are left. */
static inline void
fold_p(const uint32_t table[8], uint32_t p, uint32_t out[4])
{
    for (unsigned int i = 0; i < 4; i++)
        out[i] = (p & table[4 + i]) | (~p & table[i]);
}

static inline uint32_t
stored(const uint32_t t[4], uint32_t s, uint32_t d)
{
    return (s & ((d & t[3]) | (~d & t[2]))) | (~s & ((d & t[1]) | (~d & t[0])));
}

static inline uint64_t
load_word(const uint8_t *p)
{
    uint64_t v;

    memcpy(&v, p, 8);
    return v;
}

/* The bytes of a run, from at on, as a word: len of them, those past them 0. */
static inline uint64_t
load_part(const uint8_t *p, size_t len)
{
    uint64_t v = 0;

    memcpy(&v, p, len);
    return v;
}

/* P's word at byte at of a run: the pattern's row from where the run starts, its period a power of two there, or
   the solid P's. */
static inline uint64_t
pattern_word(const gfx3d_rop_run_t *run, uint64_t solid, size_t at)
{
    return run->p ? load_word(run->p + ((run->p_at + at) & (run->p_period - 1))) : solid;
}

/* A word of a run without keys: len bytes at at, of whole pixels. */
static inline void
store_word(const gfx3d_rop_run_t *run, const uint64_t t[8], uint64_t solid_p, uint64_t solid_s, size_t at, size_t len)
{
    const uint64_t p  = pattern_word(run, solid_p, at);
    const uint64_t s  = run->s ? load_part(run->s + at, len) : solid_s;
    const uint64_t d  = load_part(run->d + at, len);
    const uint64_t hi = (s & ((d & t[7]) | (~d & t[6]))) | (~s & ((d & t[5]) | (~d & t[4])));
    const uint64_t lo = (s & ((d & t[3]) | (~d & t[2]))) | (~s & ((d & t[1]) | (~d & t[0])));
    const uint64_t r  = (p & hi) | (~p & lo);

    memcpy(run->d + at, &r, len);
}

/* A run without keys a word at a time, forward or from its end: what a pixel at a time in walk order leaves, where
   the source's bytes are not the run's own, or each word reads them before a word has written over them. */
static void
run_words(const gfx3d_rop_store_t *store, const gfx3d_rop_run_t *run, unsigned int bytes, int backward)
{
    const size_t   len     = (size_t) run->n * bytes;
    const size_t   whole   = len & ~(size_t) 7;
    const uint64_t solid_p = word_of(run->p_value, bytes);
    const uint64_t solid_s = word_of(run->s_value, bytes);
    uint64_t       t[8];

    for (unsigned int i = 0; i < 8; i++)
        t[i] = word_of(store->table[i], bytes);
    if (backward) {
        if (len > whole)
            store_word(run, t, solid_p, solid_s, whole, len - whole);
        for (size_t at = whole; at; at -= 8)
            store_word(run, t, solid_p, solid_s, at - 8, 8);
        return;
    }
    for (size_t at = 0; at < whole; at += 8)
        store_word(run, t, solid_p, solid_s, at, 8);
    if (len > whole)
        store_word(run, t, solid_p, solid_s, whole, len - whole);
}

/* P of the pixel at byte at of a run. */
static inline uint32_t
pattern_pixel(const gfx3d_rop_run_t *run, size_t at, unsigned int bytes)
{
    return run->p ? gfx3d_load_le(run->p + ((run->p_at + at) % run->p_period), bytes) : run->p_value;
}

/* An outcome's tables with a solid P's bits taken: what it stores, and what the result key compares. */
typedef struct folded_t {
    uint32_t table[4];
    uint32_t result[4];
} folded_t;

/* A run a pixel at a time in walk order, each through the keys to its outcome, bytes a constant at each call. A
   solid P is taken out of the outcomes once for the run. */
static inline void
run_pixels(const gfx3d_rop_t *rop, const gfx3d_rop_run_t *run, unsigned int bytes)
{
    const int by_result = rop->result_key.on;
    folded_t  solid[4];

    for (unsigned int k = 0; (k < 4) && !run->p; k++) {
        fold_p(rop->outcome[k].table, run->p_value, solid[k].table);
        fold_p(rop->outcome[k].result, run->p_value, solid[k].result);
    }
    for (int i = 0; i < run->n; i++) {
        const size_t       at = (size_t) (run->reverse ? (run->n - 1 - i) : i) * bytes;
        const uint32_t     s  = run->s ? gfx3d_load_le(run->s + at, bytes) : run->s_value;
        const uint32_t     d  = gfx3d_load_le(run->d + at, bytes);
        const unsigned int k  = (unsigned int) key_matches(&rop->source_key, s) * 2 + (unsigned int) key_matches(&rop->dest_key, d);
        const folded_t    *f  = &solid[k];
        folded_t           at_p;

        if (!rop->outcome[k].stores)
            continue;
        if (run->p) {
            fold_p(rop->outcome[k].table, pattern_pixel(run, at, bytes), at_p.table);
            fold_p(rop->outcome[k].result, pattern_pixel(run, at, bytes), at_p.result);
            f = &at_p;
        }
        if (!by_result || !key_matches(&rop->result_key, stored(f->result, s, d)))
            gfx3d_store_le(run->d + at, bytes, stored(f->table, s, d));
    }
}

void
gfx3d_blit_rop_run(const gfx3d_rop_t *rop, const gfx3d_rop_run_t *run)
{
    const size_t    len   = (size_t) run->n * rop->bytes;
    const uintptr_t d     = (uintptr_t) run->d;
    const uintptr_t s     = (uintptr_t) run->s;
    const int       apart = !run->s || ((d + len) <= s) || ((s + len) <= d);

    /* a word at a time where a word holds whole pixels and reads no texel a word before it wrote */
    if (!rop->keyed && (rop->bytes != 3) && (apart || (run->reverse ? (d >= s) : (d <= s)))) {
        if (rop->outcome[0].stores)
            run_words(&rop->outcome[0], run, rop->bytes, !apart && run->reverse);
        return;
    }
    switch (rop->bytes) {
        case 1:
            run_pixels(rop, run, 1);
            break;
        case 2:
            run_pixels(rop, run, 2);
            break;
        case 3:
            run_pixels(rop, run, 3);
            break;
        default:
            run_pixels(rop, run, 4);
            break;
    }
}
