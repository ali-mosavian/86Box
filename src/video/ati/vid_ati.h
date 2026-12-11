/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The blocks the ATI Mach64, Rage 128 and Radeon share, grouped by the
 *          file each is in.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef VIDEO_ATI_H
#define VIDEO_ATI_H

#include <stdint.h>
#include <stdio.h>
#include <86box/gfx3d.h>
#include <86box/thread.h>

struct svga_t;

/* vid_ati_idct.c: the MPEG-2 IDCT and the DVD decoder's authentication
   port, the Rage XL's and the Rage 128's. */

/* The port's states. STATUS reads 8 in the first two, then 1, 9 and 1Ah,
   and 0 after a wrong answer. */
typedef enum ati_mia_state_t {
    ATI_MIA_RESET,     /* the challenge not yet read */
    ATI_MIA_CHALLENGE, /* the challenge read, its response awaited */
    ATI_MIA_ACK,       /* the response taken, the host's key awaited */
    ATI_MIA_RESPONSE,  /* the key's response ready on DATA */
    ATI_MIA_ARMED,     /* that read back: the session is live */
    ATI_MIA_FAILED
} ati_mia_state_t;

typedef struct ati_mia_t {
    ati_mia_state_t state;
    int             reset_armed; /* 4 written to STATUS: a 0 next resets the port */
    uint32_t        seq;         /* the challenges' counter, 0 at power-on */
    uint32_t        challenge;
    uint32_t        response;      /* the host's response to the challenge */
    uint32_t        host_response; /* H of the host's key */
    uint32_t        key;           /* the running scramble key, 0 until armed */
} ati_mia_t;

extern const uint8_t ati_idct_scan[2][64]; /* zigzag, alternate: raster index of scan position n */

void     ati_idct_init(void);
void     ati_idct(int16_t *block);
uint32_t ati_mia_hash(uint32_t v);
uint32_t ati_mia_step(uint32_t key);
uint32_t ati_mia_status(const ati_mia_t *mia);
void     ati_mia_write_status(ati_mia_t *mia, uint32_t val);
uint32_t ati_mia_read(ati_mia_t *mia);
void     ati_mia_write(ati_mia_t *mia, uint32_t val);
uint32_t ati_mia_descramble(ati_mia_t *mia, uint32_t runs);
/* A run word in the clear under the running key, which it does not step. */
uint32_t ati_mia_unscramble(const ati_mia_t *mia, uint32_t runs);

static inline int
ati_mia_armed(const ati_mia_t *mia)
{
    return mia->state == ATI_MIA_ARMED;
}

/* vid_ati_mpeg.c: the MPEG-2 macroblock engine of the Rage 128 and the
   Radeon R100 family, type-3 packet 31h: the motion-compensation (MC)
   registers, the IDCT of a macroblock's six blocks and the launches that
   add them to their prediction. Its registers sit at the same offsets on
   both chips. */
#define ATI_MPEG_PACKET                0x31
#define ATI_MPEG_SRC1_SLOT(n)          (0x1840 + (n) * 4) /* source 1's slots 0-10 */
#define ATI_MPEG_SEC_SLOT(n)           (0x1880 + (n) * 4) /* source 1's slot 11, then source 2's 0-5 */
#define ATI_MPEG_SECONDARY_SCALE_PITCH 0x1980             /* source 2's base pitch >> 3 */
#define ATI_MPEG_SCALE_PITCH           0x199c             /* source 1's base pitch >> 3 */
#define ATI_MPEG_MC_SRC2_CNTL          0x19d4
#define ATI_MPEG_MC_SRC1_CNTL          0x19d8
#define ATI_MPEG_MC_DST_CNTL           0x19dc
#define ATI_MPEG_MC_START_CNTL         0x19e0
#define ATI_MPEG_AUTH_STATUS           0x1f88
#define ATI_MPEG_AUTH_DATA             0x1f8c

/* One queued launch: the MC registers as the MC_START_CNTL write that
   launched it found them. Launches wait because the residual they add is
   complete only after the macroblock's sixth block. */
typedef struct ati_mpeg_launch_t {
    uint32_t x1, y1; /* source 1's half-pel accumulators */
    uint32_t adj1, idct_en, sec_tex;
    uint32_t x2, y2, adj2; /* source 2, the second reference */
    uint32_t dx, dy, adjd; /* the destination's position */
    uint32_t slot1;        /* the reference slots */
    int32_t  slot2;        /* -1: no second reference */
    uint32_t dst_addr, pred, w, h;
} ati_mpeg_launch_t;

/* What the chip gives the engine. */
typedef struct ati_mpeg_ops_t {
    const char *name;     /* in its log lines */
    const char *dump_env; /* the developer switch that dumps an armed session's packets */
    void (*log)(const char *fmt, ...);
    /* draws what the chip holds back, before a launch; NULL: it holds none */
    void (*flush)(void *chip);
    void (*blit)(void *chip, const gfx3d_blit_t *op);
    /* the destination's base pitch in bytes */
    uint32_t (*dst_pitch)(void *chip);
    /* source src's base pitch in bytes (0: source 1, 1: source 2); NULL:
       SCALE_PITCH and SECONDARY_SCALE_PITCH's */
    uint32_t (*src_pitch)(void *chip, int src);
    /* the video memory offset of engine address addr in *off; 0 outside
       video memory */
    int (*vram)(void *chip, uint32_t addr, uint32_t *off);
} ati_mpeg_ops_t;

typedef struct ati_mpeg_t {
    const ati_mpeg_ops_t *ops;
    void                 *chip;
    FILE                 *dump;
    int                   dump_tried;
    /* The engine, all zero at reset. The MC registers keep their values
       between packets, as a packet is a list of writes to them. */
    struct {
        uint32_t tex_off[11]; /* 1840h-1868h: source 1's slots 0-10 */
        uint32_t sec_off[11]; /* 1880h-18A8h: slot 11, then source 2's 0-5 */
        uint32_t scale_pitch;
        uint32_t sec_scale_pitch;
        uint32_t src1_cntl, src2_cntl, dst_cntl, start_cntl;
        uint32_t x1, y1, adj1, idct_en, sec_tex;
        uint32_t x2, y2, adj2;
        uint32_t dx, dy, adjd;

        int     intra, alt_scan, rowperm, cperm, scrambled; /* the packet's mode */
        int     blk, pos, dirty;                            /* block and scan position */
        int16_t blk_data[6][64];                            /* coefficients, then pixels */
        int16_t resid[32][16];                              /* the assembled residual */

        ati_mpeg_launch_t cmd[6];
        int               ncmd;

        ati_mia_t mia;                /* the authentication port */
        uint32_t  auth_w88, auth_w8c; /* its STATUS and DATA as written, for byte writes */
    } mc;
} ati_mpeg_t;

/* The engine bound to chip through ops, its state zero. */
void ati_mpeg_reset(ati_mpeg_t *m, const ati_mpeg_ops_t *ops, void *chip);
/* 1 when the engine models the register at off. */
int ati_mpeg_read(ati_mpeg_t *m, uint32_t off, uint32_t *val);
int ati_mpeg_write(ati_mpeg_t *m, uint32_t off, uint32_t val, uint32_t mask);
/* 1 when the type-3 packet is the engine's. */
int ati_mpeg_packet3(ati_mpeg_t *m, uint32_t hdr, const uint32_t *pl, uint32_t count);

/* vid_ati_timeline.c: a drawing engine's time line in emulated time, tsc
   << 8: when the work given so far is done, and when each register write
   still waiting in the command FIFO leaves it. */
#define ATI_TIMELINE_FIFO_MAX 64
typedef struct ati_timeline_t {
    uint64_t done;
    uint64_t seen; /* the last time read, to notice a clock set back */
    uint64_t pop[ATI_TIMELINE_FIFO_MAX];
    uint32_t head; /* the oldest waiting write's pop */
    uint32_t n;    /* the writes waiting */
    uint32_t entries;
} ati_timeline_t;

/* Idle now, with a FIFO of entries. */
void ati_timeline_reset(ati_timeline_t *t, uint32_t entries);
/* Emulated time now, the line taken as done when the clock went back. */
uint64_t ati_timeline_now(ati_timeline_t *t);
/* Whether the work given is not done yet. */
int ati_timeline_busy(ati_timeline_t *t);
/* The FIFO entries free now. */
uint32_t ati_timeline_fifo_free(ati_timeline_t *t);
/* A register write to the FIFO: it waits while the engine is busy. */
void ati_timeline_fifo_write(ati_timeline_t *t);
/* An op of clocks engine clocks at hz, from when the engine is free; a
   stopped clock (hz 0) adds no time. */
void ati_timeline_add(ati_timeline_t *t, double clocks, double hz);
/* The time until the work given is done, tsc << 8; 0 when it is. */
uint64_t ati_timeline_due(ati_timeline_t *t);

/* vid_ati_lane.c: the lane the engines draw through gfx3d with. */

/* Whether gfx3d compiles spans on this host (a span compiler for x86-64 and
   arm64), so the 3D boards offer their "recompiler" option on exactly the
   hosts that can act on it. */
#if defined(__aarch64__) || defined(_M_ARM64) || defined(__x86_64__) || defined(_M_X64)
#    define ATI_HAVE_RECOMPILER 1
/* clang-format off */
#    define ATI_RECOMPILER_CONFIG          \
    {                                      \
        .name           = "recompiler",    \
        .description    = "Dynamic recompiler", \
        .type           = CONFIG_BINARY,   \
        .default_string = NULL,            \
        .default_int    = 1,               \
        .file_filter    = NULL,            \
        .spinner        = { 0 },           \
        .selection      = { { 0 } },       \
        .bios           = { { 0 } }        \
    },
/* clang-format on */
#else
#    define ATI_HAVE_RECOMPILER 0
#    define ATI_RECOMPILER_CONFIG
#endif

/* The 3D boards' "render_threads" option: the threads their software
   renderer draws on. With more than one it batches draws, which land in
   video memory at the chip's barriers and at the guarded accesses. */
/* clang-format off */
#define ATI_RENDER_THREADS_CONFIG              \
    {                                          \
        .name           = "render_threads",    \
        .description    = "Render threads",    \
        .type           = CONFIG_SELECTION,    \
        .default_string = NULL,                \
        .default_int    = 2,                   \
        .file_filter    = NULL,                \
        .spinner        = { 0 },               \
        .selection      = {                    \
            { .description = "1", .value = 1 }, \
            { .description = "2", .value = 2 }, \
            { .description = "4", .value = 4 }, \
            { .description = ""              }  \
        },                                     \
        .bios           = { { 0 } }            \
    },
/* clang-format on */

/* A renderer over video memory, and the guard of the CPU's accesses to what
   it holds back. */
typedef struct ati_lane_t {
    gfx3d_memory_t    vram;
    gfx3d_renderer_t *renderer;
    gfx3d_guard_t    *guard;
} ati_lane_t;

/* The span compiler's mode: the VM's "recompiler" option, which the
   environment variable env (0, 1 or "verify"), a developer's switch,
   overrides. */
gfx3d_jit_mode_t ati_lane_jit_mode(const char *env, int recompiler);

/* The backend a lane draws on: the one the environment variable env, a
   developer's switch, names, else auto (gfx3d's order: a host GPU, else
   software). */
gfx3d_backend_t ati_lane_backend(const char *env);

/* Opens the lane over size bytes of vram on backend, drawing on threads with
   jit; the guard tells drawn(priv) the colour bytes drawn. 0 without
   memory. */
int  ati_lane_open(ati_lane_t *lane, uint8_t *vram, uint32_t size, gfx3d_backend_t backend, int threads,
                   gfx3d_jit_mode_t jit, gfx3d_drawn_t drawn, void *priv);
void ati_lane_close(ati_lane_t *lane);

/* Before the CPU reads or writes size bytes at addr of video memory, and
   after it wrote them; before it only reads them, ati_lane_read, which
   waits only for held drawing to them, not for held draws that sample
   them. */
void ati_lane_access(ati_lane_t *lane, uint32_t addr, uint32_t size);
void ati_lane_read(ati_lane_t *lane, uint32_t addr, uint32_t size);
void ati_lane_written(ati_lane_t *lane, uint32_t addr, uint32_t size);

/* vid_ati_stage.c: texels a draw samples from outside video memory, copied
   in at the draw, a copy for each gfx3d texture slot and the bump map,
   kept while the lane may hold a draw that samples it. */
#define ATI_STAGE_SLOTS (GFX3D_MAX_TEXTURES + 1) /* gfx3d's textures, then the bump map */
typedef struct ati_staged_t ati_staged_t;
typedef struct ati_stage_t {
    ati_staged_t  *slot[ATI_STAGE_SLOTS];
    ati_staged_t  *fetch;   /* the buffer the next fetch fills */
    ati_staged_t **retired; /* copies a held draw may still sample */
    unsigned       retired_count;
    unsigned       retired_capacity;
    uint64_t       retired_bytes;
    uint64_t       last_id;
} ati_stage_t;

/* A buffer for the size bytes of a texture, which the caller fills; NULL
   without memory. */
uint8_t *ati_stage_fetch(ati_stage_t *stage, const ati_lane_t *lane, uint32_t size);
/* The size bytes fetched last as slot's texels, and their identity in *id:
   the slot's last copy and its identity again when the bytes are the same. */
const gfx3d_memory_t *ati_stage_keep(ati_stage_t *stage, const ati_lane_t *lane, unsigned slot, uint32_t size,
                                     uint64_t *id);
/* Frees every copy, once the lane holds nothing. */
void ati_stage_close(ati_stage_t *stage);

/* vid_ati_bm.c: a bus master descriptor's bytes between video memory and
   system memory. */
typedef struct ati_bm_t {
    struct svga_t *svga;
    uint32_t       vram_mask;
    void          *priv;
    /* before the bus master reads or writes video memory, and after it wrote
       it */
    void (*access)(void *priv, uint32_t addr, uint32_t size);
    void (*written)(void *priv, uint32_t addr, uint32_t size);
    /* a read of system memory; NULL: dma_bm_read's */
    void (*read)(void *priv, uint32_t addr, uint8_t *buf, uint32_t size);
} ati_bm_t;

/* count bytes at sys of system memory to fb of video memory, or the other
   way, every dword to or from the same four bytes of video memory with
   hold. */
void ati_bm_move(const ati_bm_t *bm, int to_fb, uint32_t fb, uint32_t sys, uint32_t count, int hold);

/* vid_ati_cursor.c: the 2 bpp hardware cursor, a display line of it at a
   time from svga's latch. */
typedef struct ati_cursor_t {
    gfx3d_cursor_kind_t kind;      /* PAIRS (Mach64) or AND_XOR (Rage 128) */
    int                 nibbles;   /* PAIRS: two pixels to a byte */
    uint32_t            row;       /* bytes a row */
    uint32_t            colors[2]; /* XRGB8888 */
    int                 right;     /* nothing shows at or right of this screen pixel */
    unsigned int        x_shift;   /* each pixel shown 2^x_shift times */
    uint32_t            vram_mask;
    int                 fields;  /* interlaced: a field shows every other row */
    int                 hold;    /* the next line shows this row again */
    gfx3d_scanout_t    *scanout; /* composes the line on its workers, over an overlay line queued there; NULL: at once */
} ati_cursor_t;

void ati_cursor_draw(struct svga_t *svga, const ati_cursor_t *cur, int displine);

/* The Rage 128's and the Radeon's cursor registers behind CUR_LOCK, bit
   31 of each. */
#define ATI_CURSOR_LOCK 0x80000000u
typedef enum ati_cursor_reg_t {
    ATI_CURSOR_OFFSET, /* CUR_OFFSET */
    ATI_CURSOR_POSN,   /* CUR_HORZ_VERT_POSN */
    ATI_CURSOR_OFF,    /* CUR_HORZ_VERT_OFF */
    ATI_CURSOR_REGS
} ati_cursor_reg_t;

typedef struct ati_cursor_regs_t {
    uint32_t prog[ATI_CURSOR_REGS]; /* as programmed */
    uint32_t act[ATI_CURSOR_REGS];  /* in effect: the programmed ones while unlocked */
    int      lock;                  /* CUR_LOCK */
} ati_cursor_regs_t;

uint32_t ati_cursor_regs_read(const ati_cursor_regs_t *c, ati_cursor_reg_t reg);
/* A write of val's lanes in mask, the register keeping its writable bits;
   1 when the registers in effect took the programmed ones. */
int ati_cursor_regs_write(ati_cursor_regs_t *c, ati_cursor_reg_t reg, uint32_t val, uint32_t mask, uint32_t writable);

/* vid_ati_i2c.c: the I2C engine's buffer and transfers. All zero: an empty
   buffer and no slave held. */
#define ATI_I2C_BUF_SIZE 16

typedef struct ati_i2c_t {
    uint8_t buf[ATI_I2C_BUF_SIZE];
    uint8_t rptr;    /* where the next byte read or sent comes from */
    uint8_t wptr;    /* where the next byte written or received goes */
    uint8_t slave;   /* the 7-bit address of the slave held */
    void   *held_on; /* the bus it is held on; NULL: none */
} ati_i2c_t;

/* The slave released and the buffer emptied. */
void    ati_i2c_reset(ati_i2c_t *i2c);
void    ati_i2c_push(ati_i2c_t *i2c, uint8_t b);
uint8_t ati_i2c_pop(ati_i2c_t *i2c);
/* A stop to the slave held, if any. */
void ati_i2c_release(ati_i2c_t *i2c);
/* A transfer on bus: naddr address bytes, then ndata data bytes sent or,
   with receive, received; start before, stop after. 1 when it ends done, 0
   when a byte is not acknowledged. */
int ati_i2c_transfer(ati_i2c_t *i2c, void *bus, int start, int stop, int receive, unsigned int naddr,
                     unsigned int ndata);

/* vid_ati_i2c_master.c: the hardware-assisted I2C master behind
   I2C_CNTL_0, I2C_CNTL_1 and I2C_DATA, laid out alike on the Rage 128 and
   the Radeon R100 family. The chip places the three registers and routes
   the interrupt. */
#define ATI_I2C_DONE          (1u << 0)
#define ATI_I2C_NACK          (1u << 1)
#define ATI_I2C_HALT          (1u << 2)
#define ATI_I2C_STATUS        (ATI_I2C_DONE | ATI_I2C_NACK | ATI_I2C_HALT)
#define ATI_I2C_SOFT_RST      (1u << 5)
#define ATI_I2C_START         (1u << 8)
#define ATI_I2C_STOP          (1u << 9)
#define ATI_I2C_RECEIVE       (1u << 10)
#define ATI_I2C_ABORT         (1u << 11)
#define ATI_I2C_GO            (1u << 12)
#define ATI_I2C_CNTL_0_LATCH  0xffff0fc0 /* DRIVE_EN to ABORT, I2C_PRESCALE */
#define ATI_I2C_DATA_COUNT(v) ((v) & 0xf)
#define ATI_I2C_ADDR_COUNT(v) (((v) >> 8) & 0x7)
#define ATI_I2C_EN            (1u << 17)
#define ATI_I2C_CNTL_1_MASK   0xff03070f /* counts, I2C_SEL, I2C_EN, I2C_TIME_LIMIT */

/* The registers in address order, a dword apart. */
typedef enum ati_i2c_reg_t {
    ATI_I2C_CNTL_0,
    ATI_I2C_CNTL_1,
    ATI_I2C_DATA
} ati_i2c_reg_t;

typedef struct ati_i2c_master_t {
    uint32_t  cntl_0;
    uint32_t  cntl_1;
    ati_i2c_t engine; /* the buffer and the slave a transfer left addressed */
    void     *bus;    /* the master's own bus, apart from the DDC pads */
    mutex_t  *mtx;    /* every field changes under it */
} ati_i2c_master_t;

void ati_i2c_master_init(ati_i2c_master_t *m, const char *bus_name);
void ati_i2c_master_close(ati_i2c_master_t *m);
/* Every register to 0 and the buffer emptied. */
void     ati_i2c_master_reset(ati_i2c_master_t *m);
uint32_t ati_i2c_master_read(ati_i2c_master_t *m, ati_i2c_reg_t reg);
/* A write of val's lanes in mask; 1 when it ended a transfer in a way
   that raises I2C_INT. */
int ati_i2c_master_write(ati_i2c_master_t *m, ati_i2c_reg_t reg, uint32_t val, uint32_t mask);

/* vid_ati_pci.c: the PCI capability list, an AGP block followed by a power
   management block. Where each sits is the chip's: the Rage Pro and the
   Rage 128 put AGP at 50h and power management at 5Ch, the Radeon power
   management at 50h and AGP at 58h. The writable registers, AGP_COMMAND
   and PMCSR, are kept in the chip's configuration space. */
#define ATI_PCI_RAGE_AGP_CAP   0x50
#define ATI_PCI_RAGE_PM_CAP    0x5c
#define ATI_PCI_RADEON_PM_CAP  0x50
#define ATI_PCI_RADEON_AGP_CAP 0x58

typedef struct ati_pci_caps_t {
    uint8_t  agp_at;           /* where the AGP block sits */
    uint8_t  pm_at;            /* where the power management block sits */
    uint8_t  agp_rev;          /* the AGP capability's revision byte; 0: none */
    uint8_t  agp_unlinked;     /* the AGP block answers, but the list starts past it */
    uint32_t agp_status;       /* AGP_STATUS */
    uint32_t agp_command;      /* AGP_COMMAND's writable bits */
    uint32_t agp_command_ones; /* and those that read 1 */
    uint16_t pmc;              /* the power management capability's PMC; 0: none */
} ati_pci_caps_t;

/* The configuration header the Rage 128 and the Radeon share: what a board
   fixes, and what software writes. BAR0 is the prefetchable linear
   aperture, BAR1 a 256-byte I/O block, BAR2 the register aperture, and the
   expansion ROM BAR decodes 128 KB. */
typedef struct ati_pci_desc_t {
    uint16_t       device_id;
    uint8_t        status;          /* STATUS bits 7:0: CAP_LIST, PCI_66_EN, FAST_BACK_CAPABLE */
    uint8_t        command_h;       /* the writable bits of COMMAND's high byte */
    uint8_t        adapter_id_w_rd; /* ADAPTER_ID_W at 4Ch reads back */
    uint32_t       lfb_size;        /* the size MEM_BASE decodes */
    uint32_t       reg_size;        /* the size REG_BASE decodes */
    ati_pci_caps_t caps;
} ati_pci_desc_t;

/* The BARs, in order. */
typedef enum ati_pci_bar_t {
    ATI_PCI_LFB,  /* MEM_BASE */
    ATI_PCI_IO,   /* IO_BASE */
    ATI_PCI_REGS, /* REG_BASE */
    ATI_PCI_BARS
} ati_pci_bar_t;

typedef struct ati_pci_t {
    ati_pci_desc_t desc;
    uint8_t        regs[256]; /* the writable bytes as written */
    uint32_t       bar[ATI_PCI_BARS];
    uint32_t       adapter_id;   /* ADAPTER_ID: the subsystem vendor | its id << 16 */
    uint8_t        vga_disabled; /* the VGA_DISABLE strap: "other display controller" */
    uint8_t        has_rom;      /* a flash sits behind the ROM interface */
    uint8_t        status_errs;  /* STATUS [15:8]: the error bits latched, each cleared by writing 1 */
} ati_pci_t;

/* What a configuration write changed, for the chip to follow. */
#define ATI_PCI_DECODE  (1 << 0) /* COMMAND's decode enables or a BAR */
#define ATI_PCI_COMMAND (1 << 1) /* COMMAND, bus mastering among it */
#define ATI_PCI_ROM     (1 << 2) /* the expansion ROM BAR */
#define ATI_PCI_POWER   (1 << 3) /* PMCSR */

/* PMCSR's power states. */
#define ATI_PCI_D0    0
#define ATI_PCI_D3HOT 3

/* COMMAND, the BARs, the ROM BAR and the stored bytes to 0, so the card
   decodes nothing until firmware enables it, and INTERRUPT_LINE to FFh. */
void    ati_pci_reset(ati_pci_t *pci);
uint8_t ati_pci_read(const ati_pci_t *pci, int addr);
int     ati_pci_write(ati_pci_t *pci, int addr, uint8_t val);
/* The expansion ROM's base, 0 while it is not enabled. */
uint32_t ati_pci_rom_base(const ati_pci_t *pci);
/* The power state PMCSR holds; D0 on a board without power management. */
int ati_pci_power_state(const ati_pci_t *pci);
/* Whether the analog DAC is powered down: by its DAC_PDWN, or by itself
   outside D0 (Rage 128 RRG: DAC_CNTL, p. 3-125; M6 RRG: DAC_CNTL,
   p. 2-20). */
static inline int
ati_dac_down(int dac_pdwn, int power_state)
{
    return dac_pdwn || (power_state != ATI_PCI_D0);
}
/* A bus-master cycle of the chip's that no target claimed: STATUS's
   RECEIVED_MASTER_ABORT. */
void ati_pci_master_abort(ati_pci_t *pci);
/* ADAPTER_ID at reset: a board's own strap (vendor | id << 16), else the
   four ROM bytes at strap_at, else ATI and the device id. */
void ati_pci_subsys_straps(ati_pci_t *pci, uint32_t board_strap, const uint8_t *rom, uint32_t rom_size,
                           uint32_t strap_at);

/* CAPABILITIES_PTR. */
uint8_t ati_pci_caps_ptr(const ati_pci_caps_t *caps);
/* A configuration read or write of addr: 1 when the capabilities answer
   it. */
int ati_pci_caps_read(const ati_pci_caps_t *caps, const uint8_t *regs, int addr, uint8_t *val);
int ati_pci_caps_write(const ati_pci_caps_t *caps, uint8_t *regs, int addr, uint8_t val);

/* vid_ati_trace.c: the bus trace under BOX_VIDEO_TRACE, a line for each
   access with the guest's CS:EIP. A loop of up to ATI_TRACE_LOOP accesses
   that repeats is shown twice, then counted. */
typedef enum ati_trace_path_t {
    ATI_TRACE_MMIO,   /* the register aperture */
    ATI_TRACE_IO,     /* the I/O BAR */
    ATI_TRACE_INDEX,  /* a register through MM_INDEX and MM_DATA */
    ATI_TRACE_PLL,    /* a PLL register through CLOCK_CNTL_INDEX and _DATA */
    ATI_TRACE_VGA,    /* the legacy VGA ports */
    ATI_TRACE_FB,     /* video memory */
    ATI_TRACE_ENGINE, /* a register reached by the chip's own engines */
    ATI_TRACE_CP,     /* a dword the command processor fetched */
    ATI_TRACE_PATHS
} ati_trace_path_t;

#define ATI_TRACE_LOOP 16 /* the longest loop counted */
#define ATI_TRACE_RING (2 * ATI_TRACE_LOOP)

typedef struct ati_trace_access_t {
    uint32_t pc;
    uint32_t addr;
    uint32_t val;
    uint16_t code_seg; /* CS */
    uint8_t  path;
    uint8_t  write;
    uint8_t  size;
} ati_trace_access_t;

typedef struct ati_trace_t {
    const char        *chip; /* each line's prefix */
    int                on;
    ati_trace_access_t ring[ATI_TRACE_RING]; /* the latest accesses */
    unsigned           head;                 /* where the next goes */
    unsigned           count;                /* how many the ring holds */
    unsigned           period;               /* the loop being counted, its length; 0: none */
    uint64_t           matched;              /* its accesses since it was shown */
} ati_trace_t;

/* An access of size bytes at addr on path, val in its low bytes;
   unclaimed: the first to an address the chip does not model. */
void ati_trace_access(ati_trace_t *t, ati_trace_path_t path, int write, uint32_t addr, unsigned size, uint32_t val,
                      int unclaimed);
/* The loop being counted ends, with its count. */
void ati_trace_flush(ati_trace_t *t);

/* vid_ati_regs.c: a register file dispatched to the blocks that model it.
   A block claims a range of offsets; a declared register keeps what is
   written to its writable bits; any other offset keeps what is written,
   and the trace marks its first access. Offsets wrap at the file's size;
   accesses are dwords at dword offsets with byte lanes. */
typedef struct ati_regs_t ati_regs_t;

typedef struct ati_regs_block_t {
    uint32_t first; /* the offsets it claims */
    uint32_t last;
    /* 1 when the block models the register at off, its value in val;
       mask the lanes read */
    int (*read)(ati_regs_t *regs, uint32_t off, uint32_t mask, uint32_t *val);
    /* 1 when the block models it; val in its lanes, mask the lanes written */
    int (*write)(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask);
} ati_regs_block_t;

/* A register the file keeps: its value at reset and the bits a write
   changes. */
typedef struct ati_regs_def_t {
    uint32_t off;
    uint32_t reset;
    uint32_t writable;
} ati_regs_def_t;

/* What one block of the chip brings to a register file: the ranges it
   models and the registers it keeps. */
typedef struct ati_regs_table_t {
    const ati_regs_block_t *blocks;
    unsigned                nblocks;
    const ati_regs_def_t   *defs;
    unsigned                ndefs;
} ati_regs_table_t;

struct ati_regs_t {
    uint32_t                       size; /* bytes, a power of two */
    const ati_regs_table_t *const *tables;
    unsigned                       ntables;
    ati_trace_t                   *trace; /* NULL: none */
    void                          *priv;  /* the chip */
    const ati_regs_block_t       **claim; /* each dword's block; NULL: none */
    uint8_t                       *flags;
    uint32_t                      *writable;
    uint32_t                      *store; /* what the registers no block models hold */
    /* A chip's command FIFO: offered each dword the host writes, 1 when
       it took the write to make later with ati_regs_write. NULL: none. */
    int (*queue)(ati_regs_t *regs, ati_trace_path_t path, uint32_t off, uint32_t val, uint32_t mask);
};

/* The file of the blocks' tables. The first block listed for an offset,
   in table order, claims it. 0 without memory. */
int  ati_regs_init(ati_regs_t *regs, uint32_t size, const ati_regs_table_t *const *tables, unsigned ntables,
                   void *priv);
void ati_regs_close(ati_regs_t *regs);
/* The declared registers to their reset values, the others to 0. */
void ati_regs_reset(ati_regs_t *regs);
/* What the file keeps at off, and a write of it through the writable
   bits: for a block that models a register's effects but not its
   storage. */
uint32_t ati_regs_stored(const ati_regs_t *regs, uint32_t off);
void     ati_regs_store(ati_regs_t *regs, uint32_t off, uint32_t val, uint32_t mask);
/* An access to the dword at off with the lanes in mask, traced on path. */
uint32_t ati_regs_read(ati_regs_t *regs, ati_trace_path_t path, uint32_t off, uint32_t mask);
void     ati_regs_write(ati_regs_t *regs, ati_trace_path_t path, uint32_t off, uint32_t val, uint32_t mask);
/* A dword the host writes: through the chip's queue when it takes it. */
void ati_regs_host_write(ati_regs_t *regs, ati_trace_path_t path, uint32_t off, uint32_t val, uint32_t mask);
/* The first byte and the bytes of the contiguous lanes in mask. */
void ati_regs_span(uint32_t mask, uint32_t *first, unsigned *size);
/* A CPU access of size bytes at addr, val in its low bytes. */
uint32_t ati_regs_cpu_read(ati_regs_t *regs, ati_trace_path_t path, uint32_t addr, unsigned size);
void     ati_regs_cpu_write(ati_regs_t *regs, ati_trace_path_t path, uint32_t addr, uint32_t val, unsigned size);

/* vid_ati_vga.c: the VGA core's CRTC ports and its paged window as the
   Rage 128 and the Radeon decode them. */
/* addr with 3Bx and 3Dx swapped while MISC selects the mono block. */
uint16_t ati_vga_port(const struct svga_t *svga, uint16_t addr);
/* The CRTC register CRTC index selects; past last none answers. */
uint8_t ati_vga_crtc_read(const struct svga_t *svga, uint8_t last);
void    ati_vga_crtc_write(struct svga_t *svga, uint8_t val, uint8_t last);
/* The legacy VGA I/O decode, 3C0-3DF and, while MISC selects the mono
   block, 3A0-3BF: installed while on, removed otherwise. */
typedef uint8_t (*ati_vga_in_t)(uint16_t addr, void *priv);
typedef void (*ati_vga_out_t)(uint16_t addr, uint8_t val, void *priv);
void ati_vga_decode(struct svga_t *svga, int on, ati_vga_in_t in, ati_vga_out_t out, void *priv);
/* The core's fast write path, worked out again after the chip changes
   packed_chain4 or fb_only, as the core does on its own register writes. */
void ati_vga_fast_write(struct svga_t *svga);

/* The A0000h window's two 32 KB halves, each paged on its own for writes
   and reads by MEM_VGA_WP_SEL and MEM_VGA_RP_SEL: A0000h-A7FFFh by the
   low field, A8000h-AFFFFh by the high one. The offsets are the core's
   linear addresses; the chip's hooks run before an access, at its paged
   address, and after a store. */
typedef struct ati_vga_window_t {
    struct svga_t *svga;
    int            paged;     /* the selects are in force */
    uint32_t       bank_w[2]; /* the halves' write offsets */
    uint32_t       bank_r[2]; /* and read offsets */
    void (*access)(void *priv, uint32_t addr, unsigned size, int write);
    void (*written)(void *priv); /* or NULL */
    void *priv;
} ati_vga_window_t;

void ati_vga_window_init(ati_vga_window_t *win, struct svga_t *svga,
                         void (*access)(void *priv, uint32_t addr, unsigned size, int write),
                         void (*written)(void *priv), void *priv);
/* The selects to the halves' offsets: while paged, each select's low and
   high fields, field wide, times unit; otherwise the window's own
   halves, 0 and 8000h. */
void ati_vga_window_page(ati_vga_window_t *win, int paged, uint32_t wp_sel, uint32_t rp_sel, uint32_t field,
                         uint32_t unit);
/* An access in the window through its half's page; priv is the window. */
uint8_t  ati_vga_window_readb(uint32_t addr, void *priv);
uint16_t ati_vga_window_readw(uint32_t addr, void *priv);
uint32_t ati_vga_window_readl(uint32_t addr, void *priv);
void     ati_vga_window_writeb(uint32_t addr, uint8_t val, void *priv);
void     ati_vga_window_writew(uint32_t addr, uint16_t val, void *priv);
void     ati_vga_window_writel(uint32_t addr, uint32_t val, void *priv);

/* vid_ati_clock.c: clock generator parts the Rage 128 and the Radeon
   share. The test counter is PLL_TEST_CNTL's TEST_COUNT [31:24], a
   free-running 8-bit count of the clock the test mux selects. */
typedef struct ati_pll_count_t {
    uint64_t zero_tsc; /* tsc at the restart */
    double   acc;      /* ticks credited for the reads since */
    uint8_t  base;     /* the count written at the restart */
} ati_pll_count_t;

/* A write of the count byte: the count restarts from val. */
void ati_pll_count_restart(ati_pll_count_t *c, uint8_t val);
/* One read of the count, counting a clock of hz; masked (PLL_MASK_READ_B)
   or with no clock it holds. */
uint8_t ati_pll_count_read(ati_pll_count_t *c, double hz, int masked);

/* The pixel clock PLL. Its registers, as software wrote them, are in the
   chip's PLL file: PPLL_REF_DIV, then PPLL_DIV_0 to PPLL_DIV_3, at
   consecutive indexes. The PLL runs from a working copy of them, which
   PPLL_CNTL's atomic update makes reload only on request. */
#define ATI_PPLL_SETS                 4          /* PPLL_DIV_0 to PPLL_DIV_3 */
#define ATI_PPLL_ATOMIC_UPDATE        0x00008000 /* PPLL_REF_DIV, PPLL_DIV_n [15]: W asks, R pending */
#define ATI_PPLL_REF_DIV              0x000003ff /* PPLL_REF_DIV [9:0] */
#define ATI_PPLL_REF_SRC_SHIFT        16         /* PPLL_REF_DIV_SRC [17:16] */
#define ATI_PPLL_FB_DIV               0x000007ff /* PPLL_DIV_n [10:0] */
#define ATI_PPLL_POST_SHIFT           16         /* PPLL_POSTn_DIV [18:16] */
#define ATI_PPLL_ATOMIC_UPDATE_EN     0x00010000 /* PPLL_CNTL */
#define ATI_PPLL_VGA_ATOMIC_UPDATE_EN 0x00020000
#define ATI_PPLL_ATOMIC_UPDATE_SYNC   0x00040000

typedef struct ati_ppll_t {
    uint32_t ref;                /* the working PPLL_REF_DIV */
    uint32_t div[ATI_PPLL_SETS]; /* the working PPLL_DIV_0 to _3 */
    int      pending;            /* PPLL_ATOMIC_UPDATE_R: an update waits for VSYNC */
} ati_ppll_t;

/* prog is the programmed registers, PPLL_REF_DIV then the four sets. */
void ati_ppll_reset(ati_ppll_t *p, const uint32_t *prog);
/* After a write of one of them, prog as it now stands, cntl PPLL_CNTL,
   requested whether the write set ATOMIC_UPDATE_W: 1 if the working set
   was reloaded. */
int ati_ppll_written(ati_ppll_t *p, const uint32_t *prog, uint32_t cntl, int requested);
/* At vertical sync, the update that waits for it: 1 if one did. */
int ati_ppll_vsync(ati_ppll_t *p, const uint32_t *prog);
/* A read of one of them: the stored value with bit 15 the pending state. */
uint32_t ati_ppll_read(const ati_ppll_t *p, uint32_t stored);
/* The working reference source, PPLL_REF_DIV_SRC, which each chip reads
   its own way. */
unsigned ati_ppll_ref_src(const ati_ppll_t *p);
/* The working reference divider's output from a reference of ref_hz, and
   the VCO's with set sel's feedback divider: 0 where a divider stops. */
double ati_ppll_ref_hz(const ati_ppll_t *p, double ref_hz);
double ati_ppll_vco_hz(const ati_ppll_t *p, double ref_hz, unsigned sel);
/* Set sel's post divider code, which each chip's table divides by. */
unsigned ati_ppll_post_code(const ati_ppll_t *p, unsigned sel);

/* vid_ati_pm4.c: the PM4 command stream, the Rage 128's CCE's and the
   R100's CP's. A packet's header: */
#define ATI_PM4_TYPE(h)      ((h) >> 30)
#define ATI_PM4_COUNT(h)     ((((h) >> 16) & 0x3fff) + 1) /* a type-0 or type-3 body's dwords */
#define ATI_PM4_ONE_REG_WR   0x00008000                   /* type 0: every dword to BASE_INDEX */
#define ATI_PM4_T1_REG0(h)   (((h) & 0x7ff) << 2)
#define ATI_PM4_T1_REG1(h)   ((((h) >> 11) & 0x7ff) << 2)
#define ATI_PM4_T3_OPCODE(h) (((h) >> 8) & 0xff)

/* Where a packet's body comes from, the ring or an indirect buffer. */
typedef enum ati_pm4_got_t {
    ATI_PM4_STOP, /* a reset or shutdown stopped the stream: the packet is dropped */
    ATI_PM4_GOT,  /* the next dword is in *val */
    ATI_PM4_END   /* the buffer ends inside the body: a type-3 packet runs with what was read */
} ati_pm4_got_t;

typedef struct ati_pm4_src_t {
    ati_pm4_got_t (*get)(void *priv, uint32_t *val);
    void *priv;
} ati_pm4_src_t;

/* What a chip does with a packet's parts. */
typedef struct ati_pm4_ops_t {
    /* A register write, at its byte offset. */
    void (*reg_write)(void *priv, uint32_t reg, uint32_t val);
    /* A type-3 body's length in dwords once body dword i is in pl; NULL
       for its COUNT. */
    uint32_t (*type3_count)(void *priv, uint32_t hdr, const uint32_t *pl, uint32_t i, uint32_t count);
    /* A type-3 packet, its first n body dwords in pl. */
    void (*packet3)(void *priv, uint32_t hdr, const uint32_t *pl, uint32_t n);
    uint32_t t0_reg; /* a type-0 header's BASE_INDEX mask */
} ati_pm4_ops_t;

/* The packet whose header is hdr, its body taken from src. A type-3
   body's first max dwords go to pl. */
void ati_pm4_packet(const ati_pm4_ops_t *ops, void *priv, const ati_pm4_src_t *src, uint32_t hdr, uint32_t *pl, uint32_t max);
/* The packet's dwords, the header's included, as its header gives them. */
uint32_t ati_pm4_size(uint32_t hdr);

/* The microcode RAM's registers, in register order: a chip's register
   offset less ADDR's, over 4, is the register. */
typedef enum ati_pm4_ucode_reg_t {
    ATI_PM4_UCODE_ADDR,
    ATI_PM4_UCODE_RADDR,
    ATI_PM4_UCODE_DATAH,
    ATI_PM4_UCODE_DATAL
} ati_pm4_ucode_reg_t;

typedef struct ati_pm4_ucode_t {
    uint32_t ram[256][2]; /* each entry's high and low halves */
    uint32_t addr;        /* the write address */
    uint32_t raddr;       /* the read address */
} ati_pm4_ucode_t;

/* A write of the bytes in mask; high masks the high half's bits. */
void     ati_pm4_ucode_write(ati_pm4_ucode_t *u, ati_pm4_ucode_reg_t reg, uint32_t val, uint32_t mask, uint32_t high);
uint32_t ati_pm4_ucode_read(ati_pm4_ucode_t *u, ati_pm4_ucode_reg_t reg);
/* FNV-1a over the first words entries, each its high half then its low,
   little-endian: what tells one uploaded microcode build from another. */
uint32_t ati_pm4_ucode_hash(const ati_pm4_ucode_t *u, unsigned words);

/* vid_ati_palette.c: the palette RAM behind PALETTE_INDEX, PALETTE_DATA
   and PALETTE_30_DATA, in the svga core's vgapal and pallook. */
#define ATI_PALETTE_INDEX_RW 0x00ff00ff /* the write index [7:0], the read index [23:16] */

typedef struct ati_palette_t {
    uint32_t index;        /* PALETTE_INDEX */
    uint32_t ram30[256];   /* each entry's 10-bit form, while the core's entry holds its high bits */
    int      lut_dirty;    /* an entry may have changed since ati_palette_lut looked */
    int      lut_identity; /* the palette is the identity ramp */
} ati_palette_t;

/* PALETTE_DATA's lanes in mask, 8 bits a channel with dac8 (DAC_8BIT_EN)
   or 6. */
void     ati_palette_write(ati_palette_t *p, struct svga_t *svga, uint32_t val, uint32_t mask, int dac8);
uint32_t ati_palette_read(ati_palette_t *p, struct svga_t *svga, int dac8);
void     ati_palette_write30(ati_palette_t *p, struct svga_t *svga, uint32_t val, uint32_t mask);
uint32_t ati_palette_read30(ati_palette_t *p, struct svga_t *svga);
/* The lookup a frame's pixels of format go through: none for the
   identity ramp, except at 4 bpp. */
const uint32_t *ati_palette_lut(ati_palette_t *p, const struct svga_t *svga, gfx3d_format_t format);

/* vid_ati_frame.c: an extended mode's display line through gfx3d's frame
   layer, walked as the svga core's renderer for the depth walks it. */
/* The bits a pixel of format takes in memory. */
uint32_t ati_frame_bits(gfx3d_format_t format);
/* The pixels the core's renderer walks on a line of n; remap when each
   fetch goes through remap_func. */
uint32_t ati_frame_walk(gfx3d_format_t format, uint32_t n, int remap);
/* The line's pixels in the target buffer, with the core's first and last
   line drawn noted; NULL when the core would not draw it: none of the
   pages of the len bytes it reads from first changed. */
uint32_t *ati_frame_target(struct svga_t *svga, uint32_t first, uint32_t len);
/* count pixels of a linear frame from scan address addr, each over
   1 << shift columns, through palette (NULL: none). */
void ati_frame_linear(const struct svga_t *svga, gfx3d_format_t format, uint32_t addr, uint32_t count, int shift,
                      int lsb_first, const uint32_t *palette, uint32_t *line);

/* vid_ati_crtc.c: the extended CRTC's geometry, the Rage 128's and the
   R100's. A chip's field widths, as masks: */
typedef struct ati_crtc_layout_t {
    uint32_t h_total; /* CRTC_H_TOTAL_DISP: H_TOTAL at bit 0 */
    uint32_t h_disp;  /* and H_DISP at bit 16 */
    uint32_t h_sync;  /* CRTC_H_SYNC_STRT_WID: H_SYNC_STRT_CHAR at bit 3 */
    uint32_t v_total; /* V_TOTAL, V_DISP at bit 16, and V_SYNC_STRT */
    uint32_t ovr_h;   /* OVR_WID_LEFT_RIGHT: OVR_WID_RIGHT at bit 0, OVR_WID_LEFT at bit 16 */
    uint32_t ovr_v;   /* OVR_WID_TOP_BOTTOM: OVR_WID_BOTTOM at bit 0, OVR_WID_TOP at bit 16 */
} ati_crtc_layout_t;

/* The timing registers the geometry comes from. */
typedef struct ati_crtc_timing_t {
    uint32_t h_total_disp;
    uint32_t h_sync_strt_wid;
    uint32_t v_total_disp;
    uint32_t v_sync_strt_wid;
    int      dbl_scan;  /* CRTC_GEN_CNTL.CRTC_DBL_SCAN_EN */
    int      interlace; /* CRTC_GEN_CNTL.CRTC_INTERLACE_EN */
} ati_crtc_timing_t;

/* The extended CRTC takes the display from the VGA core: its border,
   panning and addressing. */
void ati_crtc_extended(struct svga_t *svga);
/* The svga core's geometry from the timing registers. */
void ati_crtc_geometry(struct svga_t *svga, const ati_crtc_layout_t *layout, const ati_crtc_timing_t *t);
/* The border the overscan registers set, in color (XRGB8888), once hdisp
   and dispend are final; its left width in pixels and top in lines, which
   the chip sets as x_add and y_add at each vsync, since the core splits
   the totals evenly between the edges. */
void ati_crtc_overscan(struct svga_t *svga, const ati_crtc_layout_t *layout, uint32_t wid_left_right,
                       uint32_t wid_top_bottom, uint32_t color, uint32_t *left, uint32_t *top);

/* vid_ati_vram.c: the pages of len bytes at addr of video memory changed
   for the display. */
void ati_mark_changed(struct svga_t *svga, uint32_t vram_mask, uint32_t addr, uint32_t len);

/* vid_ati_ov0.c: the OV0 video overlay the Rage 128 Pro and the Radeon
   share: its 64 registers at 400h, their latch (a programmed set, the
   set in force, the OV0_REG_LOAD_CNTL lock and the vertical blank that
   takes the double-buffered fields), the field flips and deinterlace
   pattern, and the scaler's window, source, steps and filters as gfx3d
   composes them. A chip gives its fields in an ati_ov0_chip_t and adds
   its colour conversion and keys to what ati_ov0_describe gives. */
#define ATI_OV0_BASE                0x0400
#define ATI_OV0_REGS                64
#define ATI_OV0_REG(off)            (((off) - ATI_OV0_BASE) >> 2)
#define ATI_OV0_Y_X_START           0x0400
#define ATI_OV0_Y_X_END             0x0404
#define ATI_OV0_REG_LOAD_CNTL       0x0410
#define ATI_OV0_SCALE_CNTL          0x0420
#define ATI_OV0_V_INC               0x0424
#define ATI_OV0_P1_V_ACCUM_INIT     0x0428
#define ATI_OV0_P23_V_ACCUM_INIT    0x042c
#define ATI_OV0_P1_BLANK_LINES      0x0430
#define ATI_OV0_P23_BLANK_LINES     0x0434
#define ATI_OV0_VID_BUF0_BASE_ADRS  0x0440 /* to 0x0454, six of them */
#define ATI_OV0_VID_BUF_PITCH0      0x0460
#define ATI_OV0_VID_BUF_PITCH1      0x0464
#define ATI_OV0_AUTO_FLIP_CNTL      0x0470
#define ATI_OV0_DEINTERLACE_PATTERN 0x0474
#define ATI_OV0_SUBMIT_HISTORY      0x0478 /* the Radeon's, read only */
#define ATI_OV0_H_INC               0x0480
#define ATI_OV0_STEP_BY             0x0484
#define ATI_OV0_P1_H_ACCUM_INIT     0x0488
#define ATI_OV0_P23_H_ACCUM_INIT    0x048c
#define ATI_OV0_P1_X_START_END      0x0494
#define ATI_OV0_P2_X_START_END      0x0498
#define ATI_OV0_P3_X_START_END      0x049c
#define ATI_OV0_FILTER_CNTL         0x04a0
#define ATI_OV0_FOUR_TAP_COEF_0     0x04b0 /* to 0x04c0 */
#define ATI_OV0_KEY_CNTL            0x04f4

/* OV0_REG_LOAD_CNTL */
#define ATI_OV0_LOCK                 0x00000001
#define ATI_OV0_VBLANK_DURING_LOCK   0x00000002 /* read only */
#define ATI_OV0_STALL_GUI_UNTIL_FLIP 0x00000004
#define ATI_OV0_LOCK_READBACK        0x00000008 /* read only */
/* OV0_SCALE_CNTL */
#define ATI_OV0_HORZ_PICK_NEAREST  0x00000004
#define ATI_OV0_VERT_PICK_NEAREST  0x00000008
#define ATI_OV0_SURFACE_FORMAT     0x00000f00
#define ATI_OV0_FORMAT_SHIFT       8
#define ATI_OV0_SOURCE_15BPP       0x3
#define ATI_OV0_SOURCE_16BPP       0x4
#define ATI_OV0_SOURCE_32BPP       0x6
#define ATI_OV0_SOURCE_YUV9        0x9
#define ATI_OV0_SOURCE_YUV12       0xa
#define ATI_OV0_SOURCE_VYUY422     0xb /* YUY2 */
#define ATI_OV0_SOURCE_YVYU422     0xc /* UYVY */
#define ATI_OV0_DOUBLE_BUFFER_REGS 0x01000000
#define ATI_OV0_OVERLAY_EN         0x40000000
#define ATI_OV0_SOFT_RESET         0x80000000
/* OV0_AUTO_FLIP_CNTRL */
#define ATI_OV0_SOFT_BUF_NUM        0x00000007
#define ATI_OV0_SOFT_BUF_ODD        0x00000010
#define ATI_OV0_IGNORE_REPEAT_FIELD 0x00000020
#define ATI_OV0_SOFT_EOF_TOGGLE     0x00000040
#define ATI_OV0_VID_PORT_SELECT     0x00000300
#define ATI_OV0_VID_PORT_SOFTWARE   0x00000200
#define ATI_OV0_SHIFT_EVEN_DOWN     0x00040000
#define ATI_OV0_SHIFT_ODD_DOWN      0x00080000
/* OV0_DEINTERLACE_PATTERN */
#define ATI_OV0_DEINT_PAT            0x000fffff /* ten 2-bit directives */
#define ATI_OV0_DEINT_PAT_PNTR       0x0f000000 /* read only */
#define ATI_OV0_DEINT_PAT_PNTR_SHIFT 24
#define ATI_OV0_DEINT_PAT_LEN_SHIFT  28

/* A register's bits of one kind: double buffered, its reset value or
   the bits it keeps. */
typedef struct ati_ov0_field_t {
    uint32_t off;
    uint32_t mask;
} ati_ov0_field_t;

/* What tells one chip's OV0 from another's. */
typedef struct ati_ov0_chip_t {
    const ati_ov0_field_t *buffered; /* the fields the vertical blank takes */
    unsigned int           nbuffered;
    const ati_ov0_field_t *resets; /* registers not 0 at reset: their values in mask */
    unsigned int           nresets;
    const ati_ov0_field_t *fields; /* registers that keep only some bits: those bits, the rest read 0 */
    unsigned int           nfields;
    uint32_t               window;         /* OV0_Y_X_START and OV0_Y_X_END: x in the low half, y in the high */
    uint32_t               p1_end;         /* OV0_P1_X_END */
    uint32_t               p23_end;        /* OV0_P2_X_END and OV0_P3_X_END */
    uint32_t               buf_addr;       /* OV0_VID_BUFn_BASE_ADRS: the octword address */
    uint32_t               pitch;          /* OV0_VID_BUF_PITCHn_VALUE: the pitch in bytes */
    uint32_t               pix_expand;     /* OV0_SCALE_CNTL: 15 and 16 bpp widen repeating their top bits; 0: always */
    uint32_t               flip_readback;  /* OV0_REG_LOAD_CNTL: OV0_FLIP_READBACK, 0: none */
    int                    submit_history; /* OV0_SUBMIT_HISTORY reads the last three fields submitted; 0: storage */
    int                    packed_p23;     /* packed YUV chroma steps on the P23 fields; 0: on P1's, at half */
    int                    predownscale;   /* OV0_STEP_BY's PREDWNSC bits 4 and 12 halve the source; 0: none */
    void (*update)(void *priv);            /* the window or its enable in force changed */
    void (*flip_high)(void *priv);         /* OV0_FLIP went high at a vertical blank */
} ati_ov0_chip_t;

typedef struct ati_ov0_t {
    const ati_ov0_chip_t *chip;
    void                 *priv; /* the chip's device, for its callbacks */
    /* shadow holds the last write and is what reads return, active what
       the scaler shows. A register reaches active in two parts: the bits
       outside its double-buffered fields at the write, or at the unlock
       for a write under the lock; the fields at the next vertical blank
       with the lock clear while OV0_DOUBLE_BUFFER_REGS is set, else with
       the other bits. pending has a bit a register whose fields wait for
       that vertical blank; it is atomic because the display callback and
       the register traffic can run on different threads. */
    uint32_t         shadow[ATI_OV0_REGS];
    uint32_t         active[ATI_OV0_REGS];
    _Atomic uint64_t pending;
    uint32_t         reg_load_cntl; /* OV0_REG_LOAD_CNTL as written, the read-only bits out */
    /* The scaler's copy of OV0_SOFT_EOF_TOGGLE and the field it took when
       the copy last changed: OV0_SOFT_BUF_NUM [2:0] and OV0_SOFT_BUF_ODD
       (bit 4) in flip_sel, the one before in cur_sel. pat_ptr is the
       deinterlace pattern entry in use, pat_rst set after a repeat field.
       flip_taken is OV0_FLIP_READBACK: the last submitted flip was taken.
       prev_sel is the field before cur_sel, for OV0_SUBMIT_HISTORY. */
    uint32_t eof_toggle;
    uint32_t flip_sel;
    uint32_t cur_sel;
    uint32_t prev_sel;
    uint32_t pat_ptr;
    int      pat_rst;
    int      flip_taken;
    /* OV0_VBLANK_DURING_LOCK: vblank_seq counts vertical blanks,
       lock_vblank_seq holds the count at the lock's rising edge, and
       vblank_during_lock is the status its falling edge latched. */
    _Atomic uint32_t vblank_seq;
    uint32_t         lock_vblank_seq;
    uint32_t         vblank_during_lock;
    /* OV0_FLIP (OV0_SURFACE_IS_FREE), low while flip_low: an unlock takes
       it low when OV0_STALL_GUI_UNTIL_FLIP was set under the lock
       (stall_armed), the vertical blank that takes the fields high. */
    int         stall_armed;
    _Atomic int flip_low;
} ati_ov0_t;

/* What the display gives the scaler for one line. */
typedef struct ati_ov0_scan_t {
    int          y;         /* the window's first screen line, as the svga core latched it */
    int          x_delay;   /* screen x of OV0_X_START 0 */
    unsigned int ecp_div;   /* VCLK_ECP_CNTL ECP_DIV: an output pixel shows 2^ecp_div screen pixels */
    unsigned int x_shift;   /* a screen pixel covers 2^x_shift line columns */
    int          interlace; /* the scan steps two lines, a field at a time */
    uint32_t     base;      /* added to every buffer address: 0, or the Radeon's OV0_BASE_ADDR, which it places */
} ati_ov0_scan_t;

/* The window in force: screen pixels x to x + width - 1 on lines y to
   y + lines - 1. */
typedef struct ati_ov0_window_t {
    int x, y, width, lines;
} ati_ov0_window_t;

typedef enum ati_ov0_shown_t {
    ATI_OV0_UNKNOWN_FORMAT = -1, /* OV0_SURFACE_FORMAT holds a format the scaler does not model */
    ATI_OV0_EMPTY          = 0,  /* the window has no pixels on the line */
    ATI_OV0_SHOWN          = 1
} ati_ov0_shown_t;

void ati_ov0_init(ati_ov0_t *ov0, const ati_ov0_chip_t *chip, void *priv);
void ati_ov0_reset(ati_ov0_t *ov0);
/* A register of the block: 0 for an offset outside it. */
int ati_ov0_read(ati_ov0_t *ov0, uint32_t off, uint32_t *val);
int ati_ov0_write(ati_ov0_t *ov0, uint32_t off, uint32_t val, uint32_t mask);
/* The start of a vertical blank. */
void ati_ov0_vblank(ati_ov0_t *ov0);
/* The window in force, 1 when OV0_OVERLAY_EN shows it. */
int ati_ov0_window(const ati_ov0_t *ov0, int x_delay, ati_ov0_window_t *window);
/* The scaler's part of the overlay on a line: o's window, source, steps,
   filters (in k) and widening; o's colour conversion and keys stay 0. */
ati_ov0_shown_t ati_ov0_describe(const ati_ov0_t *ov0, const ati_ov0_scan_t *scan, gfx3d_overlay_t *o,
                                 gfx3d_overlay_kernels_t *k);
/* The source format, OV0_SURFACE_FORMAT of the set in force. */
static inline unsigned int
ati_ov0_format(const ati_ov0_t *ov0)
{
    return (ov0->active[ATI_OV0_REG(ATI_OV0_SCALE_CNTL)] & ATI_OV0_SURFACE_FORMAT) >> ATI_OV0_FORMAT_SHIFT;
}
/* OV0_FLIP (the Radeon's OV0_SURFACE_IS_FREE), the level WAIT_UNTIL's
   overlay flip wait holds the engine on while it is low; the chip's
   flip_high callback tells it the level went high. */
static inline int
ati_ov0_surface_free(const ati_ov0_t *ov0)
{
    return !ov0->flip_low;
}

/* vid_ati_subpic.c: the DVD subpicture unit the Rage 128 Pro and the
   Radeon share at 540h to 588h, beside the overlay: its registers, the
   palette behind SUBPIC_PALETTE_INDEX and _DATA, the set in force the
   chip latches, and that set as gfx3d's subpicture. Names are the M6
   guide's; 548h is not one of them. */
#define ATI_SUBPIC_BASE              0x0540
#define ATI_SUBPIC_LAST              0x0588
#define ATI_SUBPIC_REGS              19
#define ATI_SUBPIC_REG(off)          (((off) - ATI_SUBPIC_BASE) >> 2)
#define ATI_SUBPIC_CNTL              0x0540
#define ATI_SUBPIC_DEFCOLCON         0x0544
#define ATI_SUBPIC_Y_X_START         0x054c
#define ATI_SUBPIC_Y_X_END           0x0550
#define ATI_SUBPIC_V_INC             0x0554
#define ATI_SUBPIC_H_INC             0x0558
#define ATI_SUBPIC_BUF0_OFFSET       0x055c
#define ATI_SUBPIC_BUF1_OFFSET       0x0560
#define ATI_SUBPIC_LC0_OFFSET        0x0564
#define ATI_SUBPIC_LC1_OFFSET        0x0568
#define ATI_SUBPIC_PITCH             0x056c
#define ATI_SUBPIC_BTN_HLI_COLCON    0x0570
#define ATI_SUBPIC_BTN_HLI_Y_X_START 0x0574
#define ATI_SUBPIC_BTN_HLI_Y_X_END   0x0578
#define ATI_SUBPIC_PALETTE_INDEX     0x057c
#define ATI_SUBPIC_PALETTE_DATA      0x0580
#define ATI_SUBPIC_H_ACCUM_INIT      0x0584
#define ATI_SUBPIC_V_ACCUM_INIT      0x0588
#define ATI_SUBPIC_ON                0x00000001 /* SUBPIC_CNTL */

/* What tells one chip's subpicture from another's. */
typedef struct ati_subpic_chip_t {
    const ati_ov0_field_t *fields; /* registers that keep only some bits: those bits, the rest read 0 */
    unsigned int           nfields;
    uint32_t               strobe;     /* SUBPIC_CNTL bits that read 0 */
    uint32_t               hli_on;     /* SUBPIC_CNTL: the bit that shows the button highlight; 0: always shown */
    uint32_t               buf_select; /* SUBPIC_CNTL: the bit that fetches from BUF1; 0: always BUF0 */
    uint32_t               pitch;      /* SUBPIC_PITCH: the pixel data's pitch in bytes */
    int                    cb_low;     /* palette entries hold Cb at [7:0], Cr at [15:8]; 0: the other way */
} ati_subpic_chip_t;

typedef struct ati_subpic_t {
    const ati_subpic_chip_t *chip;
    uint32_t                 keep[ATI_SUBPIC_REGS]; /* the bits each register keeps */
    uint32_t                 regs[ATI_SUBPIC_REGS]; /* as written; reads return these */
    uint32_t                 pal[16];
    uint32_t                 active[ATI_SUBPIC_REGS]; /* the set in force, the compositor's */
    uint32_t                 apal[16];
} ati_subpic_t;

void ati_subpic_init(ati_subpic_t *sp, const ati_subpic_chip_t *chip);
/* A register of the block: 0 for an offset outside it. */
int ati_subpic_read(const ati_subpic_t *sp, uint32_t off, uint32_t *val);
int ati_subpic_write(ati_subpic_t *sp, uint32_t off, uint32_t val, uint32_t mask);
/* The registers and the palette into force. */
void ati_subpic_latch(ati_subpic_t *sp);
/* The set in force as gfx3d's subpicture, its pixel data at base plus
   the buffer's offset, an address the chip places as the scaler's. */
void ati_subpic_describe(const ati_subpic_t *sp, uint32_t base, gfx3d_subpicture_t *out);

#endif /*VIDEO_ATI_H*/
