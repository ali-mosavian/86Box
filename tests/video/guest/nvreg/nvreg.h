/* SPDX-License-Identifier: GPL-2.0-or-later */
/* nvreg: register-level guest cases for NVIDIA's RIVA 128 to GeForce2 GTS, for the gaps no class object reaches
   (PMC, PFB, PBUS, CRTC and PGRAPH registers driven directly). The platform layer (nvreg_linux.c) maps BAR0 and
   BAR1 and gives port access; the cases (nvreg.c) use only what this header declares. */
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

void plat_log(const char *text);            /* one line: the log file, stdout and port E9 */
u32  plat_ms(void);                          /* a monotonic millisecond count */
void plat_cli(void);                         /* the CPU's interrupt flag, for the few cycles INTA is driven */
void plat_sti(void);
u8   plat_inb(u16 port);
void plat_outb(u16 port, u8 value);

/* ---- formatting ---- */

/* printf with %s %c %d %u %x %X and a width with an optional 0 flag (%08x). */
void nvr_logf(const char *fmt, ...);

/* ---- register access ---- */

static inline u32 rd32(nvr *n, u32 off) { return *(volatile u32 *) (n->bar0 + off); }
static inline void wr32(nvr *n, u32 off, u32 v) { *(volatile u32 *) (n->bar0 + off) = v; }
static inline u8 rd8(nvr *n, u32 off) { return n->bar0[off]; }
static inline void wr8(nvr *n, u32 off, u8 v) { n->bar0[off] = v; }
static inline void wr16(nvr *n, u32 off, u16 v) { *(volatile u16 *) (n->bar0 + off) = v; }
static inline u32 vrd32(nvr *n, u32 off) { return *(volatile u32 *) (n->bar1 + off); }
static inline void vwr32(nvr *n, u32 off, u32 v) { *(volatile u32 *) (n->bar1 + off) = v; }
static inline u16 vrd16(nvr *n, u32 off) { return *(volatile u16 *) (n->bar1 + off); }
static inline void vwr16(nvr *n, u32 off, u16 v) { *(volatile u16 *) (n->bar1 + off) = v; }

#define NV_PRAMIN 0x700000u

static inline u32 ramin_rd(nvr *n, u32 off) { return rd32(n, NV_PRAMIN + off); }
static inline void ramin_wr(nvr *n, u32 off, u32 v) { wr32(n, NV_PRAMIN + off, v); }

/* ---- cases (nvreg.c) ---- */

void nvr_run_registers(nvr *n);   /* every register-level case for the chip */
void nvr_cursor(nvr *n, int on);  /* V2 over a mode the fbdev driver set: show a test image or hide it */

#endif
