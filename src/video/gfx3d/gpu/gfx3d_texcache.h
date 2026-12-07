/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Triangle pipeline: the textures a host backend keeps decoded,
 *          found by what their texels depend on, kept in the order they
 *          were last used, and checked against the texel memory and
 *          palette they were decoded from.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_GFX3D_TEXCACHE_H
#define VIDEO_GFX3D_TEXCACHE_H

#include <stddef.h>
#include <stdint.h>
#include <86box/gfx3d.h>

#define GFX3D_KEY_YUV       (11 + 2 * GFX3D_TEXEL_KEYS) /* where the YUV matrix's words start, then the levels' */
#define GFX3D_KEY_LEVELS    (GFX3D_KEY_YUV + (sizeof(gfx3d_yuv_matrix_t) + sizeof(uint64_t) - 1) / sizeof(uint64_t))
#define GFX3D_KEY_CHROMA    (GFX3D_KEY_LEVELS + 2 * GFX3D_MAX_LEVELS) /* a planar YUV texture's U and V planes */
#define GFX3D_KEY_WORDS     (GFX3D_KEY_CHROMA + 2)
#define GFX3D_CACHE_BUCKETS 4096 /* a power of two */

/* Bytes [begin, end) of a memory; they may lie beyond it. */
typedef struct gfx3d_range_t {
    uint64_t begin, end;
} gfx3d_range_t;

/* A decoded texture. A backend's own texture begins with one. */
typedef struct gfx3d_cached_t {
    uint64_t               key[GFX3D_KEY_WORDS];
    uint64_t               hash;
    struct gfx3d_cached_t *next;  /* in its bucket */
    struct gfx3d_cached_t *newer; /* in the order of use */
    struct gfx3d_cached_t *older;
    uint8_t               *bytes; /* the texel memory inside the memory when last taken in */
    size_t                 size;
    uint32_t               palette[256];
    int                    taken;     /* the texel memory was taken in */
    unsigned int           validated; /* the epoch it was taken in at */
} gfx3d_cached_t;

typedef struct gfx3d_texcache_t {
    gfx3d_cached_t *buckets[GFX3D_CACHE_BUCKETS];
    gfx3d_cached_t *newest, *oldest;
} gfx3d_texcache_t;

/* The levels a texture has, 1 to GFX3D_MAX_LEVELS. */
extern unsigned int gfx3d_level_count(const gfx3d_texture_t *texture);

/* The bytes of texel memory each level reads, addressed as gfx3d_fetch_texel does; the number of levels. */
extern unsigned int gfx3d_texture_spans(const gfx3d_texture_t *texture, gfx3d_range_t *spans);

/* Whether texels go through a palette the state points at. */
extern int gfx3d_texture_paletted(const gfx3d_texture_t *texture);

/* The entry for a texture in texel memory tmem, or NULL. */
extern gfx3d_cached_t *gfx3d_texcache_find(const gfx3d_texcache_t *cache, const gfx3d_memory_t *tmem,
                                           const gfx3d_texture_t *texture);

/* Puts in an entry the backend allocated zeroed, for a texture in texel memory tmem: the most recently used. */
extern void gfx3d_texcache_add(gfx3d_texcache_t *cache, gfx3d_cached_t *entry, const gfx3d_memory_t *tmem,
                               const gfx3d_texture_t *texture);

/* Makes an entry the most recently used. */
extern void gfx3d_texcache_use(gfx3d_texcache_t *cache, gfx3d_cached_t *entry);

/* Takes an entry out; the backend frees it. */
extern void gfx3d_texcache_remove(gfx3d_texcache_t *cache, gfx3d_cached_t *entry);

/* Whether a texture's texels lie in memory of the chip's own with no memory_id to name them: memory that changes
   without a synchronize or a CPU write telling, read anew by every draw. */
static inline int
gfx3d_texels_unnamed(const gfx3d_texture_t *texture)
{
    return texture->memory && !texture->memory_id;
}

/* Whether the texels or the palette changed since the entry last took them in, taking them in. Video memory is
   compared once per epoch, unnamed texels on every call, and named ones never. */
extern int gfx3d_texcache_changed(gfx3d_cached_t *entry, const gfx3d_memory_t *tmem, const gfx3d_texture_t *texture,
                                  unsigned int epoch);

#endif /*VIDEO_GFX3D_TEXCACHE_H*/
