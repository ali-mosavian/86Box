/* tdglide_texmem.c: the texels a unit's memory holds, as the board's Glide 2 downloads them, for the model.

   Voodoo Graphics' and Voodoo2's Glide send texels through the texture port with the level, s and t in the address,
   and the chip places them: memory holds the texture as given. Voodoo Banshee's and Voodoo3's Glide place each level
   themselves (grTexDownloadMipMapLevelPartial) and send its rows as packet 5 words of the command FIFO, by a writer
   for the level's width (_grTexDownload_Default_8_1 to _16_WIDES); the chip takes each word at the word its address
   lies in, with the packet's byte enables (Voodoo3 spec 12.1.8; MAME's packet_type_5). The writers for rows of one
   or two bytes, and _16_2's, start a band that begins at a row past 0 off where its rows go, and read whole words
   past its last row: the unit samples what they leave. Their behaviour is taken from the Voodoo3 DOS Glide 2's
   decompile. */

#include <string.h>
#include "tdglide.h"

#define MEM_BYTES 0x2c000 /* a 256x256 16-bit mip map, or its four multibase ranges, and a word past each */

typedef struct word {
    u8 v[4], known[4];
} word;

typedef struct texmem {
    int     filled;
    tdg_tmu key; /* the fields of the texture that shape the bytes */
    u8      byte[MEM_BYTES];
    u8      known[MEM_BYTES]; /* the byte holds what Glide sent, not whatever memory held */
} texmem;

static texmem units[2];
static u8     source[MEM_BYTES]; /* the texture's data as tdglide_glide.c hands it to Glide */
static u32    source_bytes;

/* A level's bytes with each side kept at min_side texels. */
static u32
level_room(const tdg_tmu *u, int lod, int min_side)
{
    int w, h;

    tdg_level_dims(lod, u->aspect, &w, &h);
    w = w < min_side ? min_side : w;
    h = h < min_side ? min_side : h;
    return (u32) w * (u32) h * (u32) (tdg_texel_bits(u->format) / 8);
}

/* Where Glide puts level lod of a texture whose largest level is top, from where it puts top: the levels between,
   and every level under 16 bytes just above lod, whether the texture holds it or not (the part of the place below
   the 16-byte base). A split map counts its own parity's levels, each side at two texels, and the small ones of
   either parity (the partial download's address, decompiled). */
static u32
level_at(const tdg_tmu *u, int top, int lod)
{
    u32 at    = 0;
    int first = lod, l;

    while (first > 0 && level_room(u, first - 1, 1) < 16)
        at += level_room(u, --first, 1);
    for (l = top; l < first; l++)
        if (u->levels == GR_MIPMAPLEVELMASK_BOTH)
            at += level_room(u, l, 1);
        else if ((u->levels >> (l & 1)) & 1)
            at += level_room(u, l, 2);
    return at;
}

/* Where the model keeps the multibase range whose largest level is top: past the largest room of each range above
   it, a word between. */
static u32
range_base(int top)
{
    u32 at = 0;
    int l;

    for (l = GR_LOD_256; l < top; l++)
        at += (u32) tdg_lod_size(l) * (u32) tdg_lod_size(l) * 2 + 16;
    return at;
}

/* Where the chip reads level lod. */
static u32
place_of(const tdg_tmu *u, int lod)
{
    if (u->placement == TDG_PLACE_MULTIBASE)
        return range_base(tdg_range_top(lod)) + level_at(u, tdg_range_top(lod), lod);
    return level_at(u, u->large_lod, lod);
}

/* n bytes of the data from offset o, low first, the rest zero; data past the texture's is unknown. */
static word
data_word(u32 o, int n)
{
    word w;
    int  b;

    for (b = 0; b < 4; b++) {
        w.v[b]     = (b < n && o + (u32) b < source_bytes) ? source[o + b] : 0;
        w.known[b] = b >= n || o + (u32) b < source_bytes;
    }
    return w;
}

/* The chip writes a packet 5 word at the word its address lies in, the bytes disabled left alone. */
static void
store(texmem *m, u32 addr, word w, int disabled)
{
    const u32 at = addr & ~(u32) 3;
    int       b;

    for (b = 0; b < 4; b++)
        if (!((disabled >> b) & 1) && at + (u32) b < MEM_BYTES) {
            m->byte[at + b]  = w.v[b];
            m->known[at + b] = w.known[b];
        }
}

/* A word's bytes moved by n: up (n > 0) or down, the bytes moved in zero. */
static word
moved(word w, int n)
{
    word out;
    int  b;

    for (b = 0; b < 4; b++) {
        const int from = b - n;

        out.v[b]     = (from >= 0 && from < 4) ? w.v[from] : 0;
        out.known[b] = (from >= 0 && from < 4) ? w.known[from] : 1;
    }
    return out;
}

/* _8_1: rows of one byte, four to a word from the band's first row's address, whatever its alignment; the rows short
   of a word last, shifted to the word's place with their enables, the bytes past it sent to the next word from the
   shifted data's byte at the shift on. */
static void
send_bytes(texmem *m, u32 addr, int t, int e, u32 o)
{
    const int end = (e + 1) & ~3;
    u32       at  = addr + (u32) t;
    int       r   = t;

    for (; r < end; r += 4, at += 4)
        store(m, at, data_word(o + (u32) (r - t), 4), 0);
    if (end < e + 1) {
        const int n        = r <= e ? e - r + 1 : 0;
        const int off      = (int) (at & 3);
        const int over     = n - off;
        word      w        = data_word(o + (u32) (r - t), n);
        int       disabled = 15 & ~((1 << n) - 1);

        if (off) {
            const word hi     = moved(w, -off);
            const int  hi_dis = ((disabled >> off) | (15 << over)) & 15;

            disabled = ((15 >> (4 - off)) | (disabled << off)) & 15;
            w        = moved(w, off);
            store(m, at, w, disabled);
            if (over > 0)
                store(m, (at & ~(u32) 3) + 4, hi, hi_dis);
        } else
            store(m, at, w, disabled);
    }
}

/* _8_2 and _16_1: rows of two bytes, two to a word from the band's first row's address; an odd row last, its two
   bytes alone. */
static void
send_pairs(texmem *m, u32 addr, int t, int e, u32 o)
{
    const int end = (e + 1) & ~1;
    u32       at  = addr + 2 * (u32) t;
    int       r   = t;

    for (; r < end; r += 2, at += 4)
        store(m, at, data_word(o + 2 * (u32) (r - t), 4), 0);
    if ((e + 1) & 1)
        store(m, at, data_word(o + 2 * (u32) (r - t), 2), 0xc);
}

/* Rows t to e of level lod, placed at addr, from the data at o, as the writer for the level's width sends them. */
static void
send_rows(texmem *m, const tdg_tmu *u, int lod, u32 addr, int t, int e, u32 o)
{
    const u32 bytes = (u32) (tdg_texel_bits(u->format) / 8);
    int       w, h, r;
    u32       row, i;

    tdg_level_dims(lod, u->aspect, &w, &h);
    row = (u32) w * bytes;
    if (row == 1)
        send_bytes(m, addr, t, e, o);
    else if (row == 2)
        send_pairs(m, addr, t, e, o);
    else if (bytes == 2 && w == 2) {
        /* _16_2: a word a row, from the first row's place taken at 2 bytes a row */
        for (r = t; r <= e; r++)
            store(m, addr + 2 * (u32) t + 4 * (u32) (r - t), data_word(o + 4 * (u32) (r - t), 4), 0);
    } else {
        /* _8_4 and the _WIDES: each row's words from its own place */
        for (r = t; r <= e; r++)
            for (i = 0; i < row; i += 4)
                store(m, addr + row * (u32) r + i, data_word(o + row * (u32) (r - t) + i, 4), 0);
    }
}

/* Glide skips a level the unit does not hold. */
static void
download(texmem *m, const tdg_tmu *u, u32 start, int top, int lod, int t, int e, u32 o)
{
    if (u->levels != GR_MIPMAPLEVELMASK_BOTH && !((u->levels >> (lod & 1)) & 1))
        return;
    send_rows(m, u, lod, start + level_at(u, top, lod), t, e, o);
}

/* Each level as tdglide_glide.c downloads it: whole, in bands of rows from the last up, or into its multibase range. */
static void
fill(texmem *m, const tdg_tmu *u)
{
    u32 o = 0, row;
    int lod, t, w, h;

    memset(m->known, 0, sizeof(m->known));
    source_bytes = tdg_tex_bytes(u);
    tdg_tex_build(u, source);
    for (lod = u->large_lod; lod <= u->small_lod; o += tdg_level_bytes(u, lod), lod++) {
        tdg_level_dims(lod, u->aspect, &w, &h);
        row = tdg_level_bytes(u, lod) / (u32) h;
        if (u->placement == TDG_PLACE_BANDS)
            for (t = ((h - 1) / TDG_BAND_ROWS) * TDG_BAND_ROWS; t >= 0; t -= TDG_BAND_ROWS)
                download(m, u, 0, u->large_lod, lod, t, (t + TDG_BAND_ROWS - 1 < h - 1) ? t + TDG_BAND_ROWS - 1 : h - 1,
                         o + row * (u32) t);
        else if (u->placement == TDG_PLACE_MULTIBASE)
            download(m, u, range_base(tdg_range_top(lod)), tdg_range_top(lod), lod, 0, h - 1, o);
        else
            download(m, u, 0, u->large_lod, lod, 0, h - 1, o);
    }
}

/* The fields of u that shape what memory holds. */
static tdg_tmu
memory_key(const tdg_tmu *u)
{
    tdg_tmu k;

    memset(&k, 0, sizeof(k));
    k.format    = u->format;
    k.large_lod = u->large_lod;
    k.small_lod = u->small_lod;
    k.aspect    = u->aspect;
    k.pattern   = u->pattern;
    k.placement = u->placement;
    k.levels    = u->levels;
    k.solid     = u->solid;
    return k;
}

int
tdg_texmem_texel(const tdg_board *board, int unit, const tdg_tmu *u, int lod, int x, int y, u32 *bits)
{
    texmem       *m   = &units[unit];
    const tdg_tmu key = memory_key(u);
    int           w, h;
    u32           at;

    if (board->glide != TDG_GLIDE_H3) {
        *bits = tdg_texel(u, lod, x, y);
        return 1;
    }
    if (!m->filled || memcmp(&m->key, &key, sizeof(key))) {
        fill(m, u);
        m->key    = key;
        m->filled = 1;
    }
    tdg_level_dims(lod, u->aspect, &w, &h);
    at = place_of(u, lod) + (u32) (y * w + x) * (u32) (tdg_texel_bits(u->format) / 8);
    if (at + 1 >= MEM_BYTES || !m->known[at] || (tdg_texel_bits(u->format) == 16 && !m->known[at + 1]))
        return 0;
    *bits = m->byte[at];
    if (tdg_texel_bits(u->format) == 16)
        *bits |= (u32) m->byte[at + 1] << 8;
    return 1;
}
