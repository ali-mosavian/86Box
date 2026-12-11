/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          rreg: register-level guest cases for ATI's Radeon R100 family
 *          (Radeon 7000 PCI, RV100; Radeon 7200 AGP, R100). The cases
 *          drive the chip with no driver: MMIO writes, PM4 packets on a
 *          ring and indirect buffers in video memory, and read registers
 *          and video memory back against a CPU reference. One RESULT line
 *          per check; each case opens with a marker write (rr_case) so a
 *          BOX_VIDEO_TRACE log splits by case.
 *
 *          The platform layer (rreg_linux.c) maps BAR0 and BAR2; the core
 *          (rreg_core.c) holds the case framework, memory, the CP and
 *          image checks; each block's cases live in their own
 *          rreg_<block>.c and use only what this header and rreg_regs.h
 *          declare. Shape after nvreg (tests/video/guest/nvreg, NVIDIA's
 *          register-level cases).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef RREG_H
#define RREG_H

typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned int   u32;
typedef int            s32;

/* rreg_linux.c's, for the C library's names gcc may call. */
void *memset(void *d, int c, unsigned long n);
void *memcpy(void *d, const void *s, unsigned long n);

/* The board as the platform found it. */
/* The cases keep video memory below this: the screen, then the CP ring just under it. */
#define RR_HEAP_OFF (4u << 20)

typedef struct rr {
    volatile u8 *mmio;      /* BAR2: the register aperture */
    volatile u8 *vram;      /* BAR0: video memory from byte 0 */
    u32          vram_size; /* CONFIG_MEMSIZE, bytes mapped */
    u32          fb_mc;     /* MC address of video memory byte 0 (MC_FB_LOCATION [15:0] << 16) */
    u32          device;    /* PCI device id */
    u32          revision;
    int          tcl;  /* 1 on the R100 (QD..QG), 0 on the RV100 (QY, QZ) */
    const char  *fw;   /* the CP microcode file (R100_cp.bin), or 0 */
    const char  *only; /* run only cases whose id starts with this */
    const char  *dump; /* folder for BMPs of failed image checks, or 0 */

    /* video memory above what the cases keep (RR_HEAP_OFF on), handed out by rr_alloc and reset at each case */
    u32 heap_base, heap;

    /* system memory for bus mastering (rr_sys_alloc) */
    volatile u8 *sys;
    u32          sys_bus[1024];
    u32          sys_used;

    /* the CP's ring in video memory (rr_cp_start) */
    u32 ring_off; /* offset of the ring in video memory */
    u32 ring_dw;  /* its size in dwords */
    u32 wptr;     /* the next dword to write */
    int cp_on;

    /* registers as POST left them (rr_posted) */
    u32 posted[4];

    /* the case in progress and the counts */
    const char *case_id;
    u32         case_no;
    int         case_failed;
    int         pass, fail, info, skip, stuck;
} rr;

/* ---- platform (rreg_linux.c) ---- */

void plat_log(const char *text);  /* one line: the log file, stdout and port E9 ("rreg " first) */
void plat_shot(const char *what); /* "SHOT what" on port E9: the host saves the screen; returns 3 s guest time later */
u32  plat_ms(void);               /* a monotonic millisecond count (the guest's clock) */
u8   plat_inb(u16 port);
void plat_outb(u16 port, u8 value);
/* Writes len bytes to a new file path; 0 on success. */
int plat_write_file(const char *path, const void *data, u32 len);
/* Reads up to size bytes of path into buf; the count, or -1. */
long plat_read_fw(const char *path, u8 *buf, u32 size);
/* bytes of locked system memory (pages = bytes / 4096, at most 1024); bus[i] gets page i's bus address (0 if the
   kernel would not say). */
volatile u8 *plat_sysmem(u32 bytes, u32 *bus, u32 pages);
u32          plat_us(void); /* a microsecond count (the guest's clock; wraps every 71 minutes) */
u16          plat_inw(u16 port);
u32          plat_inl(u16 port);
void         plat_outw(u16 port, u16 value);
void         plat_outl(u16 port, u32 value);

/* The board's PCI configuration space through DEVICE/config (the kernel's own configuration cycles): size 1, 2 or 4
   bytes at an offset aligned to it. A read that fails gives FFFFFFFFh; a write returns 0 on success. */
u32 plat_cfg_read(u32 off, u32 size);
int plat_cfg_write(u32 off, u32 size, u32 value);
/* BAR n (0-5, 6 the expansion ROM) as the kernel placed it, from DEVICE/resource: 0 and its bus address and size,
   or -1. */
int plat_bar(int n, u32 *start, u32 *size);
/* BAR n's first bytes mapped through DEVICE/resource<n>, uncached; 0 on failure. */
volatile u8 *plat_map_bar(int n, u32 bytes);
/* Physical memory from phys (page aligned) through /dev/mem, uncached: the expansion ROM, the VGA window. */
volatile u8 *plat_map_phys(u32 phys, u32 bytes);
void         plat_unmap(volatile u8 *p, u32 bytes);

/* ---- formatting ---- */

/* printf with %s %c %d %u %x %X and a width with an optional 0 flag (%08x). */
void rr_logf(const char *fmt, ...);
/* The same into buf (size bytes, always terminated); returns the length. */
int rr_sprintf(char *buf, int size, const char *fmt, ...);

/* ---- register and memory access ---- */

static inline u32
rd(rr *r, u32 off)
{
    return *(volatile u32 *) (r->mmio + off);
}
static inline void
wr(rr *r, u32 off, u32 v)
{
    *(volatile u32 *) (r->mmio + off) = v;
}
static inline u8
rd8(rr *r, u32 off)
{
    return r->mmio[off];
}
static inline void
wr8(rr *r, u32 off, u8 v)
{
    r->mmio[off] = v;
}
static inline u32
vrd32(rr *r, u32 off)
{
    return *(volatile u32 *) (r->vram + off);
}
static inline void
vwr32(rr *r, u32 off, u32 v)
{
    *(volatile u32 *) (r->vram + off) = v;
}
static inline u16
vrd16(rr *r, u32 off)
{
    return *(volatile u16 *) (r->vram + off);
}
static inline void
vwr16(rr *r, u32 off, u16 v)
{
    *(volatile u16 *) (r->vram + off) = v;
}
static inline u8
vrd8(rr *r, u32 off)
{
    return r->vram[off];
}
static inline void
vwr8(rr *r, u32 off, u8 v)
{
    r->vram[off] = v;
}

u32  rr_pll_rd(rr *r, u32 index);        /* CLOCK_CNTL_INDEX / CLOCK_CNTL_DATA */
void rr_pll_wr(rr *r, u32 index, u32 v); /* with PLL_WR_EN */
void rr_vfill32(rr *r, u32 off, u32 bytes, u32 v);

/* Video memory for the case, aligned to align bytes (a power of two); its offset. Everything allocated goes back
   at the next rr_case. The CPU sees offset o at r->vram + o, the engines at the MC address r->fb_mc + o. */
u32 rr_alloc(rr *r, u32 bytes, u32 align);

/* Byte (xb, y)'s offset in a colour surface of pitch p bytes: in micro tiles of 16 bytes by 2 lines (Mesa commit
   4837ea30, Linux radeon_state.c); in macro tiles of 256 bytes by 8 lines along bands (xf86-video-ati 6.9.0
   legacy_crtc.c), a pair's tiles swapped on odd bands where p / 256 is even; in both, micro tiles in macro tiles of
   128 bytes by 16 lines, laid out as macro tiles of pitch 2p and half the lines (the pairs and both: ATI's
   6.13.3276 atioglxx.dll, decompiled). */
u32 rr_tile_micro(u32 p, u32 xb, u32 y);

/* The registers whose reset values a case checks after other blocks have run, read once before any case: SC_RIGHT,
   SC_BOTTOM, SC_BOTTOM_RIGHT and DEFAULT_SC_BOTTOM_RIGHT. rr_posted gives the one at off as POST left it, or
   FFFFFFFFh for another. */
void rr_posted_read(rr *r);
u32  rr_posted(const rr *r, u32 off);
u32  rr_tile_macro(u32 p, u32 xb, u32 y);
u32  rr_tile_macro_micro(u32 p, u32 xb, u32 y);
static inline u32
rr_mc(rr *r, u32 off)
{
    return r->fb_mc + off;
}

/* System memory the chip reaches as a bus master: a 4 MB pool of locked pages, handed out by rr_sys_alloc (page
   aligned, zeroed) and reset at each rr_case like the heap. Pages are not contiguous on the bus: rr_sys_bus gives
   the bus address of a byte, for the PCI GART's page table or a DMA descriptor per page. */
volatile u8 *rr_sys_alloc(rr *r, u32 bytes);
u32          rr_sys_bus(rr *r, const volatile void *p);

/* ---- cases and results ---- */

/* Opens a case: returns 0 if -only leaves it out. Writes the marker 5252nnnnh (n the case number) to
   BIOS_7_SCRATCH, so the trace splits by case, and logs "CASE id source". */
int rr_case(rr *r, const char *id, const char *source);
/* One check: RESULT case PASS|FAIL what expected got (hex). */
int rr_check(rr *r, const char *what, u32 expected, u32 got);
/* As rr_check, only the bits in mask compared. */
int  rr_check_mask(rr *r, const char *what, u32 mask, u32 expected, u32 got);
void rr_info(rr *r, const char *what, u32 value); /* RESULT case INFO what value: the source leaves it open */
void rr_skip(rr *r, const char *why);             /* RESULT case SKIP why */
void rr_stuck(rr *r, const char *what);           /* RESULT case STUCK what: an engine never went idle */
void rr_note(rr *r, const char *fmt, ...);        /* a detail line under the case */
/* n starts of the VGA core's vertical retrace (input status 1, port 3DAh bit 3) within ms milliseconds; 1 if they
   came. A shot taken after them shows what was set before. */
int rr_vga_retraces(u32 n, u32 ms);

/* ---- engines ---- */

/* Waits until RBBM_STATUS GUI_ACTIVE clears; 0 after ms milliseconds (logs STUCK). */
int rr_idle(rr *r, u32 ms);
/* The 2D and 3D caches flushed and the engines idle, as Linux r100_gui_wait_for_idle and the DDX's
   RADEONEngineFlush do: RB2D_DSTCACHE_CTLSTAT and RB3D_DSTCACHE_CTLSTAT flush, then idle. */
int rr_flush_idle(rr *r);
/* RBBM_SOFT_RESET of the CP, the engines and the HDP, as Linux r100_gpu_reset (radeon r100.c). */
void rr_engine_reset(rr *r);

/* ---- command processor ---- */

/* Loads the microcode (r->fw) if any, puts a ring of ring_dw dwords (a power of two, at least 256) in video memory
   with no read pointer copy, and starts the CP as a bus master on both streams (CSQ_MODE 4), as Linux r100_cp_init.
   0 on failure (logged). The ring stays across cases; rr_cp_stop turns it off. */
int  rr_cp_start(rr *r, u32 ring_dw);
void rr_cp_stop(rr *r);
/* Packets: written to the ring at once; rr_cp_kick moves CP_RB_WPTR, rr_cp_wait kicks and waits for the CP to read
   them all and the engines to go idle (0 on timeout, logged STUCK). */
void rr_emit(rr *r, u32 dw);
void rr_pkt0(rr *r, u32 reg, u32 count, const u32 *values); /* type 0: count registers from reg */
void rr_pkt0_one(rr *r, u32 reg, u32 value);
void rr_pkt0_same(rr *r, u32 reg, u32 count, const u32 *values); /* type 0 with ONE_REG_WR: count writes to reg */
void rr_pkt1(rr *r, u32 reg0, u32 v0, u32 reg1, u32 v1);         /* type 1: two registers (offsets / 4 encoded) */
void rr_pkt2(rr *r);                                             /* type 2: filler */
void rr_pkt3(rr *r, u32 opcode, u32 count, const u32 *body);     /* type 3: opcode, count dwords of body */
void rr_cp_kick(rr *r);
int  rr_cp_wait(rr *r, u32 ms);
/* An indirect buffer of n dwords copied into video memory and started from the ring by a type-0 write of
   CP_IB_BASE and CP_IB_BUFSZ (Linux r100_ring_ib_execute). */
void rr_ib(rr *r, const u32 *dw, u32 n);

/* PM4 headers (M6 RRG; Linux r100d.h PACKET0/PACKET3). */
#define RR_PKT0(reg, n)     ((((n) - 1) << 16) | ((reg) >> 2))
#define RR_PKT0_ONE(reg, n) (RR_PKT0(reg, n) | 0x8000)
#define RR_PKT1(r0, r1)     (0x40000000 | (((r1) >> 2) << 11) | ((r0) >> 2))
#define RR_PKT2             0x80000000
#define RR_PKT3(op, n)      (0xc0000000 | (((n) - 1) << 16) | ((op) << 8))

/* ---- surfaces and image checks ---- */

typedef struct rr_surf {
    u32 off;   /* offset in video memory */
    u32 pitch; /* bytes a row */
    u32 w, h;
    u32 bpp; /* bytes a pixel: 1, 2 or 4 */
} rr_surf;

/* A surface of w x h pixels of bpp bytes, its pitch rounded up to align bytes (64 for the 2D and 3D engines). */
rr_surf rr_surface(rr *r, u32 w, u32 h, u32 bpp, u32 align);
u32     rr_px(rr *r, const rr_surf *s, u32 x, u32 y);
void    rr_put(rr *r, const rr_surf *s, u32 x, u32 y, u32 v);
void    rr_clear(rr *r, const rr_surf *s, u32 v);
/* Compares s with ref (w x h values in the surface's format, row after row); mask, if given, is w x h bytes, 0 =
   not decided. Logs the first differences, writes got and ref BMPs to r->dump on failure, and a RESULT line with the
   count of differing pixels (expected 0). */
int rr_compare(rr *r, const char *what, const rr_surf *s, const u32 *ref, const u8 *mask);
/* A buffer of n u32 for references: static storage, reused by each call. */
u32 *rr_ref_buffer(u32 n);
u8  *rr_mask_buffer(u32 n);

/* ---- cases (one function a block) ---- */

typedef struct rr_block {
    const char *name;
    void (*run)(rr *r);
} rr_block;

extern const rr_block rr_blocks[];

void rr_cases_core(rr *r);   /* rreg_core_cases.c: the board's identity and the core's own checks */
void rr_cases_bus(rr *r);    /* rreg_bus.c: config space, apertures, clocks, MC, GART, surfaces, DMA, interrupts */
void rr_cases_cp(rr *r);     /* rreg_cp.c: the command processor, the RBBM, synchronisation, engine time */
void rr_cases_2d(rr *r);     /* rreg_2d.c: surfaces, coordinates, scissors, datatypes, ROP3, sources, brushes */
void rr_cases_2dpkt(rr *r);  /* rreg_2dpkt.c: host data, compare, CLUT, triggers, lines and the 2D packets */
void rr_cases_3dgeom(rr *r); /* rreg_3dgeom.c: the 3D engine outside the TCL, matrix rows E1-E60, E130-E171 */
void rr_cases_3dtex(rr *r);  /* rreg_3dtex.c: texture units, filters, texel formats, blend stages, colour formats */
void rr_cases_tcl(rr *r);    /* rreg_tcl.c: the R100 TCL: ports, memories, transform, lighting, fog, texgen, clipping */
void rr_cases_mpeg(rr *r);   /* rreg_mpeg.c: the MPEG-2 engine: packet 31h, motion compensation, the IDCT, the port */
void rr_cases_disp(rr *r);   /* rreg_disp.c: CRTC1, DAC, palette, cursor, PPLL, DDC and I2C */
void rr_cases_ovl(rr *r);    /* rreg_ovl.c: the OV0 overlay, OV0_CRTC_SEL and the OV1 window registers */

#endif
