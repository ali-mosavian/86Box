/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the textures a host backend keeps decoded.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "gfx3d_internal.h"
#include "gfx3d_texcache.h"

unsigned int
gfx3d_level_count(const gfx3d_texture_t *tex)
{
    if (tex->levels < 1)
        return 1;
    return (tex->levels > GFX3D_MAX_LEVELS) ? GFX3D_MAX_LEVELS : tex->levels;
}

static uint64_t
level_size(unsigned int log2_size, unsigned int level)
{
    return (uint64_t) 1 << ((log2_size > level) ? (log2_size - level) : 0);
}

unsigned int
gfx3d_texture_spans(const gfx3d_texture_t *tex, gfx3d_range_t *spans)
{
    const int          by_rows = !tex->layout || (tex->format == GFX3D_FMT_CI4);
    const unsigned int n       = gfx3d_level_count(tex);

    for (unsigned int level = 0; level < n; level++) {
        const uint64_t w     = level_size(tex->log2_width, level);
        const uint64_t h     = level_size(tex->log2_height, level);
        const uint64_t pitch = (by_rows && tex->level_pitch[level]) ? tex->level_pitch[level] : w;
        const uint64_t last  = (h - 1) * pitch + (w - 1); /* highest texel index */

        spans[level].begin = tex->level_offset[level];
        spans[level].end   = spans[level].begin
            + ((tex->format == GFX3D_FMT_CI4) ? ((last >> 1) + 1) : ((last + 1) * gfx3d_bytes_per_pixel(tex->format)));
    }
    return n;
}

int
gfx3d_texture_paletted(const gfx3d_texture_t *tex)
{
    return ((tex->format == GFX3D_FMT_CI4) || (tex->format == GFX3D_FMT_CI8)) && tex->palette;
}

/* What the decoded texels depend on, but for the texel memory and the palette. */
static void
key_of(const gfx3d_memory_t *tmem, const gfx3d_texture_t *tex, uint64_t *key)
{
    memset(key, 0, GFX3D_KEY_WORDS * sizeof(uint64_t));
    key[0] = (uint64_t) (uintptr_t) tmem->base;
    key[1] = tmem->size;
    key[2] = (uint64_t) tex->format | ((uint64_t) (tex->signed_chroma != 0) << 8) | ((uint64_t) tex->index_shift << 16)
        | ((uint64_t) tex->index_mask << 24) | ((uint64_t) tex->index_base << 32) | ((uint64_t) (tex->zero_extend != 0) << 40);
    /* texels past the clamp extent decode clamped, and an odd 4:2:2 texel at the edge takes chroma from the one its
       wrap leads to */
    key[3] = tex->log2_width | ((uint64_t) tex->clamp_width << 8) | ((uint64_t) tex->wrap_s << 48);
    key[4] = tex->log2_height | ((uint64_t) tex->clamp_height << 8) | ((uint64_t) tex->wrap_t << 48);
    key[5] = gfx3d_level_count(tex);
    key[6] = ((uint64_t) tex->key_func << 32) | (tex->key & tex->key_mask);
    key[7] = ((uint64_t) tex->key_mask << 32) | (uint64_t) gfx3d_texture_paletted(tex);
    key[8] = (uint64_t) (uintptr_t) tex->layout;
    key[9] = tex->memory ? tex->memory_id : 0;
    for (unsigned int level = 0; level < gfx3d_level_count(tex); level++) {
        key[10 + 2 * level] = tex->level_offset[level];
        key[11 + 2 * level] = tex->level_pitch[level];
    }
}

static uint64_t
hash_of(const uint64_t *key)
{
    uint64_t h = 0xcbf29ce484222325ull;

    for (int i = 0; i < GFX3D_KEY_WORDS; i++)
        h = (h ^ key[i]) * 0x100000001b3ull;
    return h;
}

static gfx3d_cached_t **
bucket_of(gfx3d_texcache_t *cache, uint64_t hash)
{
    return &cache->buckets[hash & (GFX3D_CACHE_BUCKETS - 1)];
}

gfx3d_cached_t *
gfx3d_texcache_find(const gfx3d_texcache_t *cache, const gfx3d_memory_t *tmem, const gfx3d_texture_t *tex)
{
    uint64_t key[GFX3D_KEY_WORDS];
    uint64_t hash;

    key_of(tmem, tex, key);
    hash = hash_of(key);
    for (gfx3d_cached_t *e = cache->buckets[hash & (GFX3D_CACHE_BUCKETS - 1)]; e; e = e->next)
        if ((e->hash == hash) && !memcmp(e->key, key, sizeof(e->key)))
            return e;
    return NULL;
}

static void
unlink_use(gfx3d_texcache_t *cache, gfx3d_cached_t *e)
{
    if (e->newer)
        e->newer->older = e->older;
    else
        cache->newest = e->older;
    if (e->older)
        e->older->newer = e->newer;
    else
        cache->oldest = e->newer;
    e->newer = e->older = NULL;
}

void
gfx3d_texcache_use(gfx3d_texcache_t *cache, gfx3d_cached_t *e)
{
    if (cache->newest == e)
        return;
    if (e->newer || e->older || (cache->oldest == e))
        unlink_use(cache, e);
    e->older = cache->newest;
    if (cache->newest)
        cache->newest->newer = e;
    cache->newest = e;
    if (!cache->oldest)
        cache->oldest = e;
}

void
gfx3d_texcache_add(gfx3d_texcache_t *cache, gfx3d_cached_t *e, const gfx3d_memory_t *tmem, const gfx3d_texture_t *tex)
{
    gfx3d_cached_t **bucket;

    key_of(tmem, tex, e->key);
    e->hash = hash_of(e->key);
    bucket  = bucket_of(cache, e->hash);
    e->next = *bucket;
    *bucket = e;
    gfx3d_texcache_use(cache, e);
}

void
gfx3d_texcache_remove(gfx3d_texcache_t *cache, gfx3d_cached_t *e)
{
    for (gfx3d_cached_t **link = bucket_of(cache, e->hash); *link; link = &(*link)->next)
        if (*link == e) {
            *link = e->next;
            break;
        }
    unlink_use(cache, e);
    free(e->bytes);
    e->bytes = NULL;
    e->size  = 0;
}

/* Takes in the texel memory inside the memory that the texture reads, the rest reading 0; 1 when it changed. */
static int
take_texels(gfx3d_cached_t *e, const gfx3d_memory_t *tmem, const gfx3d_texture_t *tex)
{
    gfx3d_range_t      spans[GFX3D_MAX_LEVELS];
    const unsigned int n       = gfx3d_texture_spans(tex, spans);
    size_t             size    = 0;
    size_t             at      = 0;
    int                differs = 0;
    int                fresh;

    for (unsigned int i = 0; i < n; i++) {
        if (spans[i].end > tmem->size)
            spans[i].end = tmem->size;
        if (spans[i].begin > spans[i].end)
            spans[i].begin = spans[i].end;
        size += (size_t) (spans[i].end - spans[i].begin);
    }
    fresh = !e->taken || (size != e->size);
    if (size != e->size) {
        free(e->bytes);
        e->bytes = (uint8_t *) malloc(size);
        e->size  = e->bytes ? size : 0;
    }
    differs  = fresh;
    e->taken = 1;
    for (unsigned int i = 0; (i < n) && e->bytes; i++) {
        const size_t count = (size_t) (spans[i].end - spans[i].begin);

        if (!count)
            continue;
        if (fresh || memcmp(e->bytes + at, tmem->base + spans[i].begin, count)) {
            memcpy(e->bytes + at, tmem->base + spans[i].begin, count);
            differs = 1;
        }
        at += count;
    }
    return differs;
}

int
gfx3d_texcache_changed(gfx3d_cached_t *e, const gfx3d_memory_t *tmem, const gfx3d_texture_t *tex, unsigned int epoch)
{
    int changed = 0;

    const int mutable_external = tex->memory && !tex->memory_id;

    if (mutable_external || (!tex->memory && (!e->taken || e->validated != epoch))) {
        changed      = take_texels(e, tmem, tex);
        e->validated = epoch;
    }
    if (gfx3d_texture_paletted(tex) && memcmp(e->palette, tex->palette, sizeof(e->palette))) {
        memcpy(e->palette, tex->palette, sizeof(e->palette));
        changed = 1;
    }
    return changed;
}
