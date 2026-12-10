/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the cache of spans compiled per draw state,
 *          their executable memory, and the check of a compiled span
 *          against the interpreter.
 *
 *          The cache has a fixed number of blocks, each a slot of
 *          executable memory and the state it was compiled for. A lookup
 *          tries the block used last, then compares a hash of the state
 *          and the state itself, both over the bytes that decide its draws
 *          (gfx3d_states_alike): the texture stages it does not read are
 *          left out. A miss compiles into a free block or the one used
 *          longest ago. A state the compiler refuses is cached too, so it
 *          is not tried again while it stays.
 *
 *          A span handed out may run after later lookups, from a batch
 *          not drawn yet. Before a block whose span the cache handed out
 *          since it last did so is compiled over, the holder runs the
 *          spans it holds (gfx3d_jit_set_holder): otherwise a held span
 *          would run code compiled for another state, or jump into the
 *          middle of an instruction of it. Once a turn of the cache at
 *          most, and only when it turns.
 *
 *          On Apple arm64 a thread may write or run its JIT pages, never
 *          both: writes happen between pthread_jit_write_protect_np(0) and
 *          (1). arm64 also needs the instruction cache flushed over new
 *          code; x86-64 keeps it coherent.
 *
 *          Based on the ATI Rage 128's span JIT driver
 *          (src/video/vid_ati_rage128_jit.c),
 *          written by skiretic; refactored into gfx3d by Ali Mosavian.
 *
 * Authors: skiretic,
 *          Ali Mosavian
 *
 *          Copyright 2026 skiretic.
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__APPLE__) && defined(__aarch64__)
#    include <pthread.h>
#endif
#ifdef _WIN32
#    include <windows.h>
#endif
#define HAVE_STDARG_H
#include <86box/86box.h>
#include <86box/plat.h>
#include "software/jit/gfx3d_jit.h"

#define JIT_BLOCK_SIZE   (32 * 1024)
#define VERIFY_LOG_LIMIT 16 /* mismatches logged, of all verified rows */

typedef struct block_t {
    gfx3d_state_t key;
    uint64_t      hash;
    uint64_t      last_used;
    gfx3d_span_fn fn; /* NULL: the compiler refused the state */
    int           valid;
} block_t;

struct gfx3d_jit_t {
    gfx3d_jit_compile_t  compile;
    uint8_t             *arena; /* GFX3D_JIT_BLOCKS slots of JIT_BLOCK_SIZE bytes */
    block_t             *blocks;
    unsigned int         mru;
    uint64_t             generation;
    gfx3d_jit_run_held_t run_held; /* NULL: every span runs before the next lookup */
    void                *holder;
    uint64_t             ran; /* the generation when the holder last ran its spans: a block used since may be held */
};

static unsigned int verify_mismatches;

/* FNV-1a of size bytes, from the hash h of those before them. */
static uint64_t
fnv1a(uint64_t h, const void *data, size_t size)
{
    const uint8_t *p = (const uint8_t *) data;

    for (size_t i = 0; i < size; i++)
        h = (h ^ p[i]) * 0x100000001b3ull;
    return h;
}

/* The hash of the bytes that decide a state's draws (gfx3d_states_alike), those the blocks are keyed by. */
static uint64_t
state_hash(const gfx3d_state_t *st)
{
    const uint64_t head = fnv1a(0xcbf29ce484222325ull, st, gfx3d_state_head(st));

    return fnv1a(head, (const uint8_t *) st + GFX3D_STATE_TAIL, sizeof(*st) - GFX3D_STATE_TAIL);
}

gfx3d_jit_t *
gfx3d_jit_create(gfx3d_jit_compile_t compile)
{
    gfx3d_jit_t *jit;

    if (!compile)
        return NULL;
    jit = (gfx3d_jit_t *) calloc(1, sizeof(gfx3d_jit_t));
    if (!jit)
        return NULL;
    jit->compile = compile;
    jit->blocks  = (block_t *) calloc(GFX3D_JIT_BLOCKS, sizeof(block_t));
    jit->arena   = (uint8_t *) plat_mmap((size_t) GFX3D_JIT_BLOCKS * JIT_BLOCK_SIZE, 1, NULL);
    if (!jit->blocks || !jit->arena) {
        gfx3d_jit_close(jit);
        return NULL;
    }
    return jit;
}

void
gfx3d_jit_close(gfx3d_jit_t *jit)
{
    if (!jit)
        return;
    if (jit->arena)
        plat_munmap(jit->arena, (size_t) GFX3D_JIT_BLOCKS * JIT_BLOCK_SIZE);
    free(jit->blocks);
    free(jit);
}

void
gfx3d_jit_set_holder(gfx3d_jit_t *jit, gfx3d_jit_run_held_t run_held, void *priv)
{
    jit->run_held = run_held;
    jit->holder   = priv;
    jit->ran      = jit->generation;
}

/* Compiles the state into the block's slot of executable memory. */
static gfx3d_span_fn
compile_block(gfx3d_jit_t *jit, unsigned int slot, const gfx3d_state_t *st)
{
    uint8_t      *code = jit->arena + (size_t) slot * JIT_BLOCK_SIZE;
    size_t        used = 0;
    gfx3d_span_fn fn;

#if defined(__APPLE__) && defined(__aarch64__)
    if (__builtin_available(macOS 11.0, *))
        pthread_jit_write_protect_np(0);
#endif
    fn = jit->compile(code, JIT_BLOCK_SIZE, &used, st);
#if defined(__APPLE__) && defined(__aarch64__)
    if (__builtin_available(macOS 11.0, *))
        pthread_jit_write_protect_np(1);
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
    if (used) {
#    ifdef _WIN32
        FlushInstructionCache(GetCurrentProcess(), code, (SIZE_T) used);
#    else
        __builtin___clear_cache((char *) code, (char *) code + used);
#    endif
    }
#endif
    return fn;
}

gfx3d_span_fn
gfx3d_jit_span(gfx3d_jit_t *jit, const gfx3d_state_t *st)
{
    block_t     *b = &jit->blocks[jit->mru];
    uint64_t     hash;
    unsigned int slot = 0;

    if (b->valid && gfx3d_states_alike(&b->key, st)) {
        b->last_used = ++jit->generation;
        return b->fn;
    }
    hash = state_hash(st);
    for (unsigned int i = 0; i < GFX3D_JIT_BLOCKS; i++) {
        b = &jit->blocks[i];
        if (b->valid && (b->hash == hash) && gfx3d_states_alike(&b->key, st)) {
            b->last_used = ++jit->generation;
            jit->mru     = i;
            return b->fn;
        }
    }

    /* a free block, else the one used longest ago */
    for (unsigned int i = 0; i < GFX3D_JIT_BLOCKS; i++) {
        if (!jit->blocks[i].valid) {
            slot = i;
            break;
        }
        if (jit->blocks[i].last_used < jit->blocks[slot].last_used)
            slot = i;
    }
    b = &jit->blocks[slot];
    if (b->fn && (b->last_used > jit->ran) && jit->run_held) {
        jit->run_held(jit->holder);
        jit->ran = jit->generation;
    }
    b->key       = *st;
    b->hash      = hash;
    b->valid     = 1;
    b->last_used = ++jit->generation;
    b->fn        = compile_block(jit, slot, st);
    jit->mru     = slot;
    return b->fn;
}

gfx3d_jit_mode_t
gfx3d_jit_mode(gfx3d_jit_mode_t asked)
{
    const char *env = getenv("GFX3D_JIT");

    if (!env)
        return asked;
    if (!strcmp(env, "0"))
        return GFX3D_JIT_OFF;
    if (!strcmp(env, "1"))
        return GFX3D_JIT_ON;
    if (!strcmp(env, "verify"))
        return GFX3D_JIT_VERIFY;
    return asked;
}

/* The bytes of the row's pixels in a buffer, count pixels of bytes each, copied to or from save. */
static void
row_bytes(const gfx3d_memory_t *mem, const gfx3d_buffer_t *b, int y, int xs, int xe, unsigned int bytes,
          uint8_t *save, int restore)
{
    for (int x = xs; x < xe; x++, save += bytes) {
        const uint32_t addr = gfx3d_address(b, x, y, bytes);

        if ((addr >= mem->size) || ((mem->size - addr) < bytes))
            continue;
        if (restore)
            memcpy(gfx3d_memory_ptr(mem, addr), save, bytes);
        else
            memcpy(save, gfx3d_memory_ptr(mem, addr), bytes);
    }
}

/* The row's colour and depth bytes, copied to or from save. */
static void
span_bytes(const gfx3d_memory_t *mem, const gfx3d_state_t *st, int y, int xs, int xe, uint8_t *save, int restore)
{
    const unsigned int cbytes = gfx3d_bytes_per_pixel(st->color_format);
    const unsigned int zbytes = gfx3d_depth_bytes(st);

    row_bytes(mem, &st->color_buffer, y, xs, xe, cbytes, save, restore);
    row_bytes(mem, &st->depth_buffer, y, xs, xe, zbytes, save + (size_t) (xe - xs) * cbytes, restore);
}

int
gfx3d_jit_verify_row(gfx3d_span_fn fn, const gfx3d_span_memory_t *span, const gfx3d_state_t *st, int y, int x0, int x1,
                     const gfx3d_attr_t *start, const gfx3d_attr_t *dx, const gfx3d_attr_t *dy)
{
    const gfx3d_memory_t *mem  = &span->mem;
    const int    xs   = (x0 > st->clip_left) ? x0 : st->clip_left;
    const int    xe   = (x1 < st->clip_right) ? x1 : st->clip_right;
    const size_t size = (xe > xs) ? (size_t) (xe - xs) * 8 : 0; /* colour and depth, 4 bytes each at most */
    uint8_t     *buf  = size ? (uint8_t *) calloc(3, size) : NULL;
    int          same = 1;

    if (!buf) {
        gfx3d_shade_span(mem, st, y, x0, x1, start, dx, dy);
        return 1;
    }
    span_bytes(mem, st, y, xs, xe, buf, 0);
    fn(span, st, y, x0, x1, start, dx, dy);
    span_bytes(mem, st, y, xs, xe, buf + size, 0);
    span_bytes(mem, st, y, xs, xe, buf, 1);
    gfx3d_shade_span(mem, st, y, x0, x1, start, dx, dy);
    span_bytes(mem, st, y, xs, xe, buf + size * 2, 0);
    if (memcmp(buf + size, buf + size * 2, size)) {
        same = 0;
        if (++verify_mismatches <= VERIFY_LOG_LIMIT)
            pclog("gfx3d: compiled row y=%d x=%d..%d differs from the interpreter\n", y, xs, xe);
    }
    free(buf);
    return same;
}

#if !defined(GFX3D_JIT_X86_64) && !defined(GFX3D_JIT_ARM64)
const gfx3d_jit_compile_t gfx3d_jit_host_compile = NULL;
#endif
