/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          nvreg: register-level guest cases for NVIDIA's RIVA 128 to
 *          GeForce2 GTS, for the gaps no class object reaches (PMC, PFB,
 *          PBUS, CRTC and PGRAPH registers driven directly). The platform
 *          layer (nvreg_linux.c) maps BAR0 and BAR1 and gives port
 *          access; the cases (nvreg.c) use only what this header
 *          declares.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef NVREG_H
#define NVREG_H

typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned int   u32;

/* The board as the platform found it. */
typedef struct nvr {
    volatile u8 *bar0;
    volatile u8 *bar1;
    u32          bar1_size; /* bytes mapped */
    volatile u8 *vga;       /* the legacy VGA window A0000h-BFFFFh (RIVA 128 only), or 0 */
    u32          boot0;     /* PMC BOOT_0 */
    u32          chipset;   /* 03h, 04h, 05h, 10h, 15h (nouveau's decoding of BOOT_0) */
    u32          vram;      /* installed VRAM in bytes */
    int          pass, fail, info, skip;
} nvr;

/* ---- platform (nvreg_linux.c) ---- */

void          plat_log(const char *text); /* one line: the log file, stdout and port E9 */
u32           plat_ms(void);              /* a monotonic millisecond count */
void          plat_cli(void);             /* the CPU's interrupt flag, for the few cycles INTA is driven */
void          plat_sti(void);
u8            plat_inb(u16 port);
void          plat_outb(u16 port, u8 value);
u32           plat_inl(u16 port);
void          plat_outl(u16 port, u32 value);
volatile u8  *plat_vga_window(void);               /* the legacy window A0000h-BFFFFh (128 KiB), or 0 */
u32           plat_cfg_rd(u32 off, unsigned size); /* the board's PCI configuration space; FFFFFFFFh when unreadable */
int           plat_cfg_wr(u32 off, u32 value, unsigned size);
volatile u32 *plat_dma_page(u32 *phys); /* a locked page of system memory and its physical address, or 0 */

/* ---- formatting ---- */

/* printf with %s %c %d %u %x %X and a width with an optional 0 flag (%08x). */
void nvr_logf(const char *fmt, ...);

/* ---- register access ---- */

static inline u32
rd32(nvr *n, u32 off)
{
    return *(volatile u32 *) (n->bar0 + off);
}
static inline void
wr32(nvr *n, u32 off, u32 v)
{
    *(volatile u32 *) (n->bar0 + off) = v;
}
static inline u8
rd8(nvr *n, u32 off)
{
    return n->bar0[off];
}
static inline void
wr8(nvr *n, u32 off, u8 v)
{
    n->bar0[off] = v;
}
static inline void
wr16(nvr *n, u32 off, u16 v)
{
    *(volatile u16 *) (n->bar0 + off) = v;
}
static inline u32
vrd32(nvr *n, u32 off)
{
    return *(volatile u32 *) (n->bar1 + off);
}
static inline void
vwr32(nvr *n, u32 off, u32 v)
{
    *(volatile u32 *) (n->bar1 + off) = v;
}
static inline u16
vrd16(nvr *n, u32 off)
{
    return *(volatile u16 *) (n->bar1 + off);
}
static inline void
vwr16(nvr *n, u32 off, u16 v)
{
    *(volatile u16 *) (n->bar1 + off) = v;
}

#define NV_PRAMIN 0x700000u

static inline u32
ramin_rd(nvr *n, u32 off)
{
    return rd32(n, NV_PRAMIN + off);
}
static inline void
ramin_wr(nvr *n, u32 off, u32 v)
{
    wr32(n, NV_PRAMIN + off, v);
}

/* The RIVA 128's instance memory: BAR1 C00000h on (it has no PRAMIN block in BAR0). */
#define NV3_BAR1_RAMIN 0xc00000u
static inline u32
ramin3_rd(nvr *n, u32 off)
{
    return vrd32(n, NV3_BAR1_RAMIN + off);
}
static inline void
ramin3_wr(nvr *n, u32 off, u32 v)
{
    vwr32(n, NV3_BAR1_RAMIN + off, v);
}

/* ---- case helpers (nvreg.c) ---- */

void begin(const char *id, const char *source);                                        /* CASE line and its source */
void verdict(nvr *n, const char *id, int ok, const char *what, u32 expected, u32 got); /* PASS or FAIL */
void skip(nvr *n, const char *id, const char *why);
void info(nvr *n, const char *id, const char *what, u32 got); /* INFO: the source leaves it open */
u8   crtc_rd(u8 index);
void crtc_wr(u8 index, u8 value);
u8   seq_rd(u8 index);
void seq_wr(u8 index, u8 value);
void wait_retraces(unsigned frames);
/* Reads `off` until (value & mask) == want, at most `reads` times; returns the last value read. */
u32 poll32(nvr *n, u32 off, u32 mask, u32 want, u32 reads);
/* Saves `off`, writes `value`, reads it back and puts the old value back; PASS when (read & mask) == expect. */
void rb_check(nvr *n, const char *id, const char *source, u32 off, u32 value, u32 mask, u32 expect);
/* A RESULT line from a condition, with a free-form detail (PASS/FAIL). */
void check(nvr *n, const char *id, int ok, const char *what);

/* ---- a PIO channel for cases that send methods (nvreg.c) ---- */

/* Instance memory 10000h-12FFFh holds RAMHT (4 KiB at 10000h), RAMRO (11200h), RAMFC (11400h) and the objects
   (from 12000h), nouveau's NV04 layout. chan_open saves it with PMC_ENABLE and the PFIFO and PGRAPH registers a
   case changes, resets PFIFO and PGRAPH and makes channel 0 a PIO channel with CACHE1; chan_close puts it all
   back. */
#define RAMHT         0x10000u
#define RAMRO_BASE    0x11200u
#define USER(subc, m) (0x800000u + ((u32) (subc) << 13) + (m))
void chan_open(nvr *n);
void chan_close(nvr *n);
void ramht_put(nvr *n, u32 handle, u32 instance);
void graph_reset(nvr *n);
/* Until CACHE1 is empty and PGRAPH idle (0), or an interrupt is pending (1), or 500 ms pass (2). */
int wait_graph(nvr *n);
/* PGRAPH as nouveau leaves it for a channel: its DEBUG_0-2 defaults, `debug3`, channel 0 current, FIFO access on,
   no interrupt routed, every interrupt cleared. */
void graph_channel(nvr *n, u32 debug3);

/* The chip a row names, by nvr.chipset: 3, 4, 5, 0x10 or 0x15. */
static inline int
is_tnt(const nvr *n)
{
    return n->chipset == 4 || n->chipset == 5;
}
static inline int
is_celsius(const nvr *n)
{
    return n->chipset >= 0x10;
}

/* ---- cases ---- */

void nvr_run_registers(nvr *n);  /* every register-level case for the chip (nvreg.c) */
void nvr_cursor(nvr *n, int on); /* V2 over a mode the fbdev driver set: show a test image or hide it */
void nvr_run_bus(nvr *n);        /* PMC, PBUS, PTIMER, PCI, PROM, PRAMIN windows, straps, PFB (nvreg_bus.c) */
void nvr_run_fifo(nvr *n);       /* PFIFO registers and the USER area (nvreg_fifo.c) */
void nvr_run_graph(nvr *n);      /* PGRAPH registers and DEBUG switches (nvreg_graph.c) */
void nvr_run_display(nvr *n);    /* PCRTC, PVIDEO and overlay interrupts, cursor, VGA (nvreg_display.c) */
void nvr_run_class(nvr *n);      /* 2D classes no RM gives: operation classes, 9Eh, alternative IDs (nvreg_class.c) */

#endif
