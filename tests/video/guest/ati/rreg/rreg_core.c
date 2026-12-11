/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          rreg's core: formatting, the case framework, video memory, the
 *          engines' idle and reset, the command processor's ring in video
 *          memory, and image checks against CPU references. The sequences
 *          follow Linux's radeon driver (r100.c: r100_cp_init,
 *          r100_cp_load_microcode, r100_ring_ib_execute,
 *          r100_gui_wait_for_idle) and the M6 Register Reference Guide;
 *          the formatting is nvreg's (tests/video/guest/nvreg).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "rreg.h"
#include "rreg_regs.h"

#include <stdarg.h>

/* ---- formatting ---- */

static char *
put_num(char *o, char *end, u32 v, unsigned base, int upper, int width, int zero, int negative)
{
    char digits[12];
    int  n = 0;
    do {
        u32 d       = v % base;
        digits[n++] = (char) (d < 10 ? '0' + d : (upper ? 'A' : 'a') + d - 10);
        v /= base;
    } while (v);
    if (negative)
        digits[n++] = '-';
    while (width-- > n && o < end)
        *o++ = zero ? '0' : ' ';
    while (n && o < end)
        *o++ = digits[--n];
    return o;
}

static int
vformat(char *buf, int size, const char *fmt, va_list ap)
{
    char *o = buf, *end = buf + size - 1;
    for (const char *f = fmt; *f && o < end; f++) {
        if (*f != '%') {
            *o++ = *f;
            continue;
        }
        f++;
        int zero = 0, width = 0;
        if (*f == '0') {
            zero = 1;
            f++;
        }
        while (*f >= '0' && *f <= '9')
            width = width * 10 + (*f++ - '0');
        switch (*f) {
            case 's':
                {
                    const char *s = va_arg(ap, const char *);
                    while (s && *s && o < end)
                        *o++ = *s++;
                    break;
                }
            case 'c':
                *o++ = (char) va_arg(ap, int);
                break;
            case 'd':
                {
                    int v = va_arg(ap, int);
                    o     = put_num(o, end, (u32) (v < 0 ? -v : v), 10, 0, width, zero, v < 0);
                    break;
                }
            case 'u':
                o = put_num(o, end, va_arg(ap, u32), 10, 0, width, zero, 0);
                break;
            case 'x':
                o = put_num(o, end, va_arg(ap, u32), 16, 0, width, zero, 0);
                break;
            case 'X':
                o = put_num(o, end, va_arg(ap, u32), 16, 1, width, zero, 0);
                break;
            default:
                *o++ = *f;
                break;
        }
    }
    *o = 0;
    return (int) (o - buf);
}

int
rr_sprintf(char *buf, int size, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vformat(buf, size, fmt, ap);
    va_end(ap);
    return n;
}

void
rr_logf(const char *fmt, ...)
{
    char    line[512];
    va_list ap;
    va_start(ap, fmt);
    vformat(line, sizeof(line), fmt, ap);
    va_end(ap);
    plat_log(line);
}

/* ---- register and memory access ---- */

#define PLL_WR_EN 0x80

u32
rr_pll_rd(rr *r, u32 index)
{
    wr8(r, CLOCK_CNTL_INDEX, (u8) (index & 0x3f));
    return rd(r, CLOCK_CNTL_DATA);
}

void
rr_pll_wr(rr *r, u32 index, u32 v)
{
    wr8(r, CLOCK_CNTL_INDEX, (u8) ((index & 0x3f) | PLL_WR_EN));
    wr(r, CLOCK_CNTL_DATA, v);
    wr8(r, CLOCK_CNTL_INDEX, (u8) (index & 0x3f));
}

void
rr_vfill32(rr *r, u32 off, u32 bytes, u32 v)
{
    for (u32 i = 0; i < bytes; i += 4)
        vwr32(r, off + i, v);
}

static const u32 posted_regs[4] = { 0x1644, 0x164c, 0x16f0, 0x16e8 };

void
rr_posted_read(rr *r)
{
    for (u32 i = 0; i < 4; i++)
        r->posted[i] = rd(r, posted_regs[i]);
}

u32
rr_posted(const rr *r, u32 off)
{
    for (u32 i = 0; i < 4; i++)
        if (posted_regs[i] == off)
            return r->posted[i];
    return 0xffffffffu;
}

u32
rr_tile_micro(u32 p, u32 xb, u32 y)
{
    return (y >> 1) * 2 * p + (xb >> 4) * 32 + (y & 1) * 16 + (xb & 15);
}

u32
rr_tile_macro(u32 p, u32 xb, u32 y)
{
    u32 tiles = p >> 8, tile = (xb >> 8) + tiles * (y >> 3);

    if (!(tiles & 1) && (y & 8))
        tile ^= 1;
    return (tile << 11) + (xb & 255) + (y & 7) * 256;
}

u32
rr_tile_macro_micro(u32 p, u32 xb, u32 y)
{
    return rr_tile_macro(2 * p, (xb & 15) | ((xb & ~15u) << 1) | ((y & 1) << 4), y >> 1);
}

u32
rr_alloc(rr *r, u32 bytes, u32 align)
{
    u32 off = (r->heap + align - 1) & ~(align - 1);
    if (off + bytes > r->vram_size) {
        rr_logf("FATAL video memory heap exhausted in %s (%x + %x)", r->case_id ? r->case_id : "-", off, bytes);
        return r->heap_base;
    }
    r->heap = off + bytes;
    return off;
}

#define SYS_POOL (4u << 20)

volatile u8 *
rr_sys_alloc(rr *r, u32 bytes)
{
    if (!r->sys) {
        r->sys = plat_sysmem(SYS_POOL, r->sys_bus, SYS_POOL >> 12);
        if (!r->sys) {
            rr_logf("FATAL no locked system memory");
            return 0;
        }
    }
    u32 off = (r->sys_used + 4095) & ~4095u;
    if (off + bytes > SYS_POOL) {
        rr_logf("FATAL system memory pool exhausted in %s", r->case_id ? r->case_id : "-");
        return 0;
    }
    r->sys_used = off + bytes;
    for (u32 i = 0; i < bytes; i++)
        r->sys[off + i] = 0;
    return r->sys + off;
}

u32
rr_sys_bus(rr *r, const volatile void *p)
{
    u32 off = (u32) ((const volatile u8 *) p - r->sys);
    return r->sys_bus[off >> 12] + (off & 4095);
}

/* ---- cases and results ---- */

static int
starts_with(const char *s, const char *prefix)
{
    while (*prefix && *s == *prefix)
        s++, prefix++;
    return !*prefix;
}

int
rr_case(rr *r, const char *id, const char *source)
{
    if (r->only && !starts_with(id, r->only))
        return 0;
    if (r->cp_on)
        rr_cp_wait(r, 2000); /* the last case's packets read before its memory goes back */
    r->heap     = r->heap_base;
    r->sys_used = 0;
    r->case_id  = id;
    r->case_no++;
    r->case_failed = 0;
    wr(r, BIOS_7_SCRATCH, 0x52520000u | (r->case_no & 0xffff));
    rr_logf("CASE %s %u %s", id, r->case_no, source);
    return 1;
}

static void
result(rr *r, const char *verdict, const char *what, u32 expected, u32 got)
{
    rr_logf("RESULT %s %s %s %08x %08x", r->case_id, verdict, what, expected, got);
}

int
rr_check_mask(rr *r, const char *what, u32 mask, u32 expected, u32 got)
{
    int ok = ((expected ^ got) & mask) == 0;
    result(r, ok ? "PASS" : "FAIL", what, expected & mask, got & mask);
    if (ok)
        r->pass++;
    else {
        r->fail++;
        r->case_failed = 1;
    }
    return ok;
}

int
rr_check(rr *r, const char *what, u32 expected, u32 got)
{
    return rr_check_mask(r, what, 0xffffffffu, expected, got);
}

void
rr_info(rr *r, const char *what, u32 value)
{
    rr_logf("RESULT %s INFO %s %08x", r->case_id, what, value);
    r->info++;
}

void
rr_skip(rr *r, const char *why)
{
    rr_logf("RESULT %s SKIP %s", r->case_id, why);
    r->skip++;
}

void
rr_stuck(rr *r, const char *what)
{
    rr_logf("RESULT %s STUCK %s RBBM_STATUS %08x CP_STAT %08x RPTR %x WPTR %x", r->case_id ? r->case_id : "-", what,
            rd(r, RBBM_STATUS), rd(r, CP_STAT), rd(r, CP_RB_RPTR), r->wptr);
    r->stuck++;
    r->case_failed = 1;
}

void
rr_note(rr *r, const char *fmt, ...)
{
    char    line[480];
    va_list ap;
    (void) r;
    va_start(ap, fmt);
    vformat(line, sizeof(line), fmt, ap);
    va_end(ap);
    rr_logf("  %s", line);
}

int
rr_vga_retraces(u32 n, u32 ms)
{
    u32 t0  = plat_ms();
    int was = !!(plat_inb(0x3da) & 8);
    while (n) {
        int now = !!(plat_inb(0x3da) & 8);
        if (now && !was)
            n--;
        was = now;
        if (plat_ms() - t0 > ms)
            return 0;
    }
    return 1;
}

/* ---- engines ---- */

int
rr_idle(rr *r, u32 ms)
{
    u32 t0 = plat_ms();
    while (rd(r, RBBM_STATUS) & GUI_ACTIVE)
        if (plat_ms() - t0 > ms) {
            rr_stuck(r, "idle");
            return 0;
        }
    return 1;
}

#define DC_FLUSH_ALL 0x0000000f /* RB2D_DC_FLUSH_ALL, RB3D_DC_FLUSH_ALL (Linux radeon_reg.h) */
#define DC_BUSY      0x80000000

int
rr_flush_idle(rr *r)
{
    u32 t0 = plat_ms();
    wr(r, RB2D_DSTCACHE_CTLSTAT, DC_FLUSH_ALL);
    wr(r, RB3D_DSTCACHE_CTLSTAT, DC_FLUSH_ALL);
    while ((rd(r, RB2D_DSTCACHE_CTLSTAT) | rd(r, RB3D_DSTCACHE_CTLSTAT)) & DC_BUSY)
        if (plat_ms() - t0 > 2000) {
            rr_stuck(r, "cache flush");
            return 0;
        }
    return rr_idle(r, 2000);
}

void
rr_engine_reset(rr *r)
{
    u32 bits = SOFT_RESET_CP | SOFT_RESET_HI | SOFT_RESET_SE | SOFT_RESET_RE | SOFT_RESET_PP | SOFT_RESET_E2
        | SOFT_RESET_RB | SOFT_RESET_HDP;
    wr(r, RBBM_SOFT_RESET, bits);
    (void) rd(r, RBBM_SOFT_RESET);
    wr(r, RBBM_SOFT_RESET, 0);
    (void) rd(r, RBBM_SOFT_RESET);
    r->cp_on = 0;
}

/* ---- command processor ---- */

#define RING_MAX  (64u << 10)               /* the largest ring rr_cp_start places */
#define RING_OFF  (RR_HEAP_OFF - RING_MAX) /* just below the heap, above any screen the cases set */
#define FW_DWORDS 512

static u32
be32(const u8 *p)
{
    return ((u32) p[0] << 24) | ((u32) p[1] << 16) | ((u32) p[2] << 8) | p[3];
}

static int
load_microcode(rr *r)
{
    static u8 fw[FW_DWORDS * 4];
    long      n = plat_read_fw(r->fw, fw, sizeof(fw));
    if (n != (long) sizeof(fw)) {
        rr_logf("CP microcode %s: read %d bytes, want %d", r->fw, (int) n, (int) sizeof(fw));
        return 0;
    }
    wr(r, CP_ME_RAM_ADDR, 0);
    for (u32 i = 0; i < FW_DWORDS; i += 2) {
        wr(r, CP_ME_RAM_DATAH, be32(fw + 4 * i));
        wr(r, CP_ME_RAM_DATAL, be32(fw + 4 * i + 4));
    }
    return 1;
}

static u32
log2_of(u32 v)
{
    u32 n = 0;
    while ((1u << n) < v)
        n++;
    return n;
}

int
rr_cp_start(rr *r, u32 ring_dw)
{
    if (r->cp_on)
        return 1;
    wr(r, CP_CSQ_CNTL, 0);
    if (r->fw && !load_microcode(r))
        return 0;
    if (ring_dw * 4 > RING_MAX) {
        rr_logf("FATAL ring of %x dwords is over %x bytes", ring_dw, RING_MAX);
        return 0;
    }
    r->ring_off = RING_OFF;
    r->ring_dw  = ring_dw;
    rr_vfill32(r, r->ring_off, ring_dw * 4, RR_PKT2);
    /* r100_cp_init: RB_BUFSZ log2 of the ring in qwords, RB_BLKSZ 9 (4 KB), MAX_FETCH 1, no read pointer copy */
    u32 cntl = (log2_of(ring_dw / 2) & 0x3f) | (9u << 8) | (1u << 18) | RB_NO_UPDATE;
    wr(r, CP_RB_CNTL, cntl | 0x80000000u); /* RB_RPTR_WR_ENA */
    wr(r, CP_RB_BASE, rr_mc(r, r->ring_off));
    wr(r, CP_RB_RPTR_WR, 0);
    r->wptr = 0;
    wr(r, CP_RB_WPTR, 0);
    wr(r, CP_RB_CNTL, cntl);
    wr(r, SCRATCH_UMSK, 0);
    wr(r, CP_RB_WPTR_DELAY, 0);
    wr(r, CP_ME_CNTL, ME_MODE);
    wr(r, CP_CSQ_CNTL, CSQ_PRIBM_INDBM);
    r->cp_on = 1;
    rr_logf("CP ring %x dwords at %08x, CP_RB_CNTL %08x, RPTR %x", ring_dw, rr_mc(r, r->ring_off), cntl,
            rd(r, CP_RB_RPTR));
    return 1;
}

void
rr_cp_stop(rr *r)
{
    if (!r->cp_on)
        return;
    rr_cp_wait(r, 2000);
    wr(r, CP_CSQ_CNTL, 0);
    r->cp_on = 0;
}

static u32
ring_free(rr *r)
{
    u32 rptr = rd(r, CP_RB_RPTR) & (r->ring_dw - 1);
    return (rptr - r->wptr - 1) & (r->ring_dw - 1);
}

void
rr_emit(rr *r, u32 dw)
{
    if (ring_free(r) < 2) {
        rr_cp_kick(r);
        u32 t0 = plat_ms();
        while (ring_free(r) < r->ring_dw / 2)
            if (plat_ms() - t0 > 2000) {
                rr_stuck(r, "ring full");
                break;
            }
    }
    vwr32(r, r->ring_off + 4 * r->wptr, dw);
    r->wptr = (r->wptr + 1) & (r->ring_dw - 1);
}

void
rr_pkt0(rr *r, u32 reg, u32 count, const u32 *values)
{
    rr_emit(r, RR_PKT0(reg, count));
    for (u32 i = 0; i < count; i++)
        rr_emit(r, values[i]);
}

void
rr_pkt0_one(rr *r, u32 reg, u32 value)
{
    rr_pkt0(r, reg, 1, &value);
}

void
rr_pkt0_same(rr *r, u32 reg, u32 count, const u32 *values)
{
    rr_emit(r, RR_PKT0_ONE(reg, count));
    for (u32 i = 0; i < count; i++)
        rr_emit(r, values[i]);
}

void
rr_pkt1(rr *r, u32 reg0, u32 v0, u32 reg1, u32 v1)
{
    rr_emit(r, RR_PKT1(reg0, reg1));
    rr_emit(r, v0);
    rr_emit(r, v1);
}

void
rr_pkt2(rr *r)
{
    rr_emit(r, RR_PKT2);
}

void
rr_pkt3(rr *r, u32 opcode, u32 count, const u32 *body)
{
    rr_emit(r, RR_PKT3(opcode, count));
    for (u32 i = 0; i < count; i++)
        rr_emit(r, body[i]);
}

void
rr_cp_kick(rr *r)
{
    wr(r, CP_RB_WPTR, r->wptr);
    (void) rd(r, CP_RB_WPTR);
}

int
rr_cp_wait(rr *r, u32 ms)
{
    rr_cp_kick(r);
    u32 t0 = plat_ms();
    while ((rd(r, CP_RB_RPTR) & (r->ring_dw - 1)) != r->wptr)
        if (plat_ms() - t0 > ms) {
            rr_stuck(r, "ring not read");
            return 0;
        }
    return rr_idle(r, ms);
}

void
rr_ib(rr *r, const u32 *dw, u32 n)
{
    u32 off = rr_alloc(r, n * 4, 16);
    for (u32 i = 0; i < n; i++)
        vwr32(r, off + 4 * i, dw[i]);
    rr_emit(r, RR_PKT0(CP_IB_BASE, 2));
    rr_emit(r, rr_mc(r, off));
    rr_emit(r, n);
}

/* ---- surfaces and image checks ---- */

rr_surf
rr_surface(rr *r, u32 w, u32 h, u32 bpp, u32 align)
{
    rr_surf s;
    s.w     = w;
    s.h     = h;
    s.bpp   = bpp;
    s.pitch = (w * bpp + align - 1) & ~(align - 1);
    s.off   = rr_alloc(r, s.pitch * h, 4096);
    return s;
}

u32
rr_px(rr *r, const rr_surf *s, u32 x, u32 y)
{
    u32 a = s->off + y * s->pitch + x * s->bpp;
    return s->bpp == 4 ? vrd32(r, a) : s->bpp == 2 ? vrd16(r, a)
                                                   : vrd8(r, a);
}

void
rr_put(rr *r, const rr_surf *s, u32 x, u32 y, u32 v)
{
    u32 a = s->off + y * s->pitch + x * s->bpp;
    if (s->bpp == 4)
        vwr32(r, a, v);
    else if (s->bpp == 2)
        vwr16(r, a, (u16) v);
    else
        vwr8(r, a, (u8) v);
}

void
rr_clear(rr *r, const rr_surf *s, u32 v)
{
    for (u32 y = 0; y < s->h; y++)
        for (u32 x = 0; x < s->w; x++)
            rr_put(r, s, x, y, v);
}

#define REF_MAX (1024u * 1024u)

u32 *
rr_ref_buffer(u32 n)
{
    static u32 ref[REF_MAX];
    return n <= REF_MAX ? ref : 0;
}

u8 *
rr_mask_buffer(u32 n)
{
    static u8 mask[REF_MAX];
    return n <= REF_MAX ? mask : 0;
}

/* A pixel as 8-bit R, G, B for the BMPs: 4 bytes ARGB8888, 2 bytes RGB565, 1 byte grey. */
static void
rgb_of(u32 v, u32 bpp, u8 *bgr)
{
    if (bpp == 4) {
        bgr[0] = (u8) v;
        bgr[1] = (u8) (v >> 8);
        bgr[2] = (u8) (v >> 16);
    } else if (bpp == 2) {
        bgr[0] = (u8) ((v & 0x1f) * 255 / 31);
        bgr[1] = (u8) (((v >> 5) & 0x3f) * 255 / 63);
        bgr[2] = (u8) (((v >> 11) & 0x1f) * 255 / 31);
    } else
        bgr[0] = bgr[1] = bgr[2] = (u8) v;
}

static void
put_le(u8 *p, u32 v, int n)
{
    for (int i = 0; i < n; i++)
        p[i] = (u8) (v >> (8 * i));
}

/* A 24-bit BMP of w x h pixels, pixel(x, y) from get. */
static void
write_bmp(rr *r, const char *path, u32 w, u32 h, u32 bpp, u32 (*get)(rr *, const void *, u32, u32),
          const void *src)
{
    static u8 file[54 + 3 * REF_MAX + 4 * 1024];
    u32       row  = (3 * w + 3) & ~3u;
    u32       size = 54 + row * h;
    if (size > sizeof(file))
        return;
    memset(file, 0, 54);
    file[0] = 'B';
    file[1] = 'M';
    put_le(file + 2, size, 4);
    put_le(file + 10, 54, 4);
    put_le(file + 14, 40, 4);
    put_le(file + 18, w, 4);
    put_le(file + 22, h, 4);
    put_le(file + 26, 1, 2);
    put_le(file + 28, 24, 2);
    put_le(file + 34, row * h, 4);
    for (u32 y = 0; y < h; y++) {
        u8 *o = file + 54 + (h - 1 - y) * row;
        for (u32 x = 0; x < w; x++)
            rgb_of(get(r, src, x, y), bpp, o + 3 * x);
    }
    if (plat_write_file(path, file, size))
        rr_note(r, "cannot write %s", path);
}

static u32
get_surface(rr *r, const void *src, u32 x, u32 y)
{
    return rr_px(r, (const rr_surf *) src, x, y);
}

static const rr_surf *ref_shape; /* the reference's size, for get_ref */

static u32
get_ref(rr *r, const void *src, u32 x, u32 y)
{
    (void) r;
    return ((const u32 *) src)[y * ref_shape->w + x];
}

int
rr_compare(rr *r, const char *what, const rr_surf *s, const u32 *ref, const u8 *mask)
{
    u32 bits   = s->bpp == 4 ? 0xffffffffu : s->bpp == 2 ? 0xffffu
                                                         : 0xffu;
    u32 differ = 0;
    for (u32 y = 0; y < s->h; y++)
        for (u32 x = 0; x < s->w; x++) {
            u32 i = y * s->w + x;
            if (mask && !mask[i])
                continue;
            u32 got = rr_px(r, s, x, y), want = ref[i] & bits;
            if (got != want) {
                if (differ < 4)
                    rr_note(r, "%s (%u,%u) got %x want %x", what, x, y, got, want);
                differ++;
            }
        }
    rr_logf("RESULT %s %s %s pixels-differ 0 %u", r->case_id, differ ? "FAIL" : "PASS", what, differ);
    if (!differ) {
        r->pass++;
        return 1;
    }
    r->fail++;
    r->case_failed = 1;
    if (r->dump) {
        char path[256];
        rr_sprintf(path, sizeof(path), "%s/%s-%s-got.bmp", r->dump, r->case_id, what);
        write_bmp(r, path, s->w, s->h, s->bpp, get_surface, s);
        ref_shape = s;
        rr_sprintf(path, sizeof(path), "%s/%s-%s-ref.bmp", r->dump, r->case_id, what);
        write_bmp(r, path, s->w, s->h, s->bpp, get_ref, ref);
    }
    return 0;
}
