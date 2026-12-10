/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Guest programs that create NVIDIA PGRAPH objects through the
 *          installed driver's resource manager (RM), push their methods,
 *          read the pixels back and compare them with a CPU reference
 *          built from doc/hardware/nvidia-*.md.
 *
 *          The core (nvclass_core.c, the CPU reference in nvclass_ref.c
 *          and the class scripts in nvclass_2d.c, nvclass_3d.c and
 *          nvclass_chan.c) is shared. Each front end gives it a channel,
 *          context DMAs and an RM allocator:
 *            nvclass_win9x.c  Windows 9x, nvarch32.dll (Detonator and
 *                             ForceWare for NV4 and later)
 *            nvclass_nv3.c    Windows 9x, nv3api.dll and nv3rm.vxd (RIVA
 *                             128 3.37)
 *            nvclass_xp.c     Windows XP, the RM escape of nv4_disp.dll
 *            nvclass_linux.c  Linux, /dev/nvidiactl and /dev/nvidia0 of
 *                             the 71.86 and 96.43 legacy drivers
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef NVCLASS_H
#define NVCLASS_H

#include <stdarg.h>

typedef unsigned char      u8;
typedef unsigned short     u16;
typedef unsigned int       u32;
typedef signed int         s32;
typedef unsigned long long u64;

/* Platform layer, one per OS. */
typedef struct nvc_file nvc_file;
nvc_file               *plat_create(const char *name);
void                    plat_write(nvc_file *f, const void *data, u32 size);
void                    plat_sync(nvc_file *f);  /* commits what was written to the disk */
void                    plat_close(nvc_file *f); /* also commits */
void                    plat_console(const char *text);
u32                     plat_ms(void);
void                    plat_pause(void);
/* `pages` fresh pages of memory with page `hole` reserved only (none when hole >= pages); 0 on failure. Windows. */
volatile u8 *plat_pages(u32 pages, u32 hole);

/* Formatting and memory, without a C library. */
int   nvc_vfmt(char *out, unsigned size, const char *fmt, va_list ap);
int   nvc_fmt(char *out, unsigned size, const char *fmt, ...);
void  nvc_fill(void *p, int value, u32 size);
void  nvc_copy(void *dst, const void *src, u32 size);
int   nvc_streq(const char *a, const char *b);
float nvc_sqrt(float x);
u32   nvc_fbits(float f);

/* RM status meaning "the front end could not make the call" (no RM status available). */
#define NVC_NO_CALL 0xFFFFFFFFu

typedef struct nvc nvc;

/* What a front end gives the core. */
typedef struct nvc_rm {
    const char *name;
    /* Allocates graphics object `handle` of class `cls` in the test channel; returns the RM status, 0 on success. */
    u32 (*alloc)(nvc *n, u32 handle, u32 cls);
    /* Frees an object; returns the RM status. */
    u32 (*free)(nvc *n, u32 handle);
    /* Queues methods mthd, mthd + 4, ... on subchannel `subc`. */
    void (*methods)(nvc *n, unsigned subc, u32 mthd, const u32 *data, unsigned count);
    /* Hands the queued methods to the chip. Returns 0, or -1 when the channel takes no more. */
    int (*kick)(nvc *n);
    /* After the channel stopped: frees it if it can and opens a fresh one with the same context DMAs. 0 on success. */
    int (*reopen)(nvc *n);
    /* The rest is for the two-channel cases; a front end with one channel leaves it NULL. */
    /* Makes channel `chan` (0 or 1) the one the calls above work on. Channel 1 opens on first use, in the same
       client and with its own push buffer. 0 on success. */
    int (*select)(nvc *n, unsigned chan);
    /* Frees channel `chan` (not the selected one); the next select of it opens a fresh channel. RM status. */
    u32 (*close)(nvc *n, unsigned chan);
    /* Frees the client, as the end of the process does. RM status. */
    u32 (*release)(nvc *n);
    /* Makes context DMA `handle` (class 02h, NVOS03 access `flags`: 0 read/write, 2 write-only) with limit `limit`
       over `pages` fresh pages of system memory, of which page `hole` is only reserved (none when hole >= pages);
       `cpu` gets the memory. A channel opened after it holds it. RM status; NULL where the front end has none. */
    u32 (*ctxdma)(nvc *n, u32 handle, u32 flags, u32 pages, u32 hole, u32 limit, volatile u8 **cpu);
} nvc_rm;

/* Test memory a front end maps: a CPU pointer, its size and the handle of a DMA object that starts at it. */
typedef struct nvc_mem {
    volatile u8 *cpu;
    u32          size;
    u32          handle;
    u32          cls;  /* class of the DMA object (02h, 03h or 3Dh) */
    int          vram; /* the memory is local video memory */
} nvc_mem;

/* The objects one channel keeps. A boot that runs every suite with no reopen makes about 155 (NV15, XP 6.50); with
   room for 96 the later 3D suites' objects were never made and their cases read as refused by the RM. */
#define NVC_MAX_OBJECTS 512

typedef struct nvc_object {
    u32 cls;
    u32 index;
    u32 handle;
    u32 status;     /* RM status of the allocation */
    u32 generation; /* channel generation it belongs to */
    int notify_bound;
    u32 user;    /* what the scripts already set up on it */
    int in_case; /* allocated in a case: freed when the case ends (else when the suite ends) */
} nvc_object;

/* What the core keeps per channel; the channel not selected waits here. */
typedef struct nvc_chan {
    nvc_object objects[NVC_MAX_OBJECTS];
    unsigned   object_count;
    u32        subc_handle[8];
    u32        generation;
    int        unsynced;
} nvc_chan;

struct nvc {
    const nvc_rm *rm;
    void         *fe;
    u32           chip;   /* 0x03, 0x04, 0x05, 0x10, 0x15 */
    u32           pci_id; /* vendor | device << 16 */
    char          driver[96];
    char          frontend[64];

    nvc_mem vram;   /* local video memory for targets and images */
    nvc_mem sys;    /* system memory for images, textures and copies (may be absent) */
    nvc_mem notify; /* notifier memory, at least 64 bytes */

    u32 timeout_ms; /* guest time one sync may take before the channel counts as stuck */
    u32 generation; /* bumped by every reopen */
    int dead;       /* the channel stopped and no fresh one could be opened */

    nvc_file   *log;
    const char *outdir;
    char        case_id[80];
    int         case_methods; /* worst sync result in the case: 0 ok, >0 RM or PGRAPH status, -1 stuck */
    int         case_refused; /* an object the case needs was refused by the RM */
    int         case_check;   /* a check besides the pixels failed (nvc_check) */
    char        resume[80];   /* -resume: cases up to and including this one are skipped */
    int         skipping;     /* the current case is skipped: no RM calls, methods or log lines */
    u32         case_mark;    /* cases begun on NV4 and later, the number each one's NOP carries */
    int         case_lost;    /* the current case lost its channel: the rest of its methods are dropped, since their
                                 handles name objects of the old channel and would trap in the fresh one */
    int        in_case;       /* between a case's begin and its result */
    int        unsynced;      /* methods went out in this channel since its last notifier came back */
    u32        subc_handle[8];
    nvc_object objects[NVC_MAX_OBJECTS];
    unsigned   object_count;

    /* Two channels: the selected one (its objects are the fields above), the other one's objects, and the selected
       channel's push buffer where the front end has one (NV4 and later). */
    unsigned         chan;
    nvc_chan         parked;
    struct nvc_push *push;

    /* Counters for the summary. */
    unsigned pass, fail, stuck, refused, skipped;
};

/* Logging. */
void nvc_log(nvc *n, const char *fmt, ...);

/* Objects and methods. */
/* Allocates once per case: the objects a case allocates are freed when it ends, those allocated outside a case
   when the suite ends. 0 when the RM refuses. */
u32         nvc_object_get(nvc *n, u32 cls, u32 index);
u32         nvc_object_try(nvc *n, u32 cls, u32 index); /* the same, for an object the case can do without */
u32         nvc_object_status(nvc *n, u32 cls, u32 index);
void        nvc_object_free(nvc *n, u32 cls);                  /* frees every object of the class in this channel */
int         nvc_rm_replays(const nvc *n, u32 cls, u32 method); /* the RM may replay the trapped method for good */
nvc_object *nvc_object_rec(nvc *n, u32 handle);
void        nvc_bind(nvc *n, unsigned subc, u32 handle);
void        nvc_m(nvc *n, unsigned subc, u32 mthd, u32 data);
void        nvc_mv(nvc *n, unsigned subc, u32 mthd, const u32 *data, unsigned count);
void        nvc_mf(nvc *n, unsigned subc, u32 mthd, float value);
/* Binds `handle` to `subc` and its notifier DMA (method 180h) if not yet done. */
void nvc_use(nvc *n, unsigned subc, u32 handle);
/* Arms a notify on `subc`, sends a NOP and waits for the notifier. Logs the step and returns its result: 0 done,
   the notifier status the RM or PGRAPH wrote, or -1 when nothing arrived (the channel is stuck). */
int nvc_sync(nvc *n, unsigned subc, const char *step);
/* nvc_sync with NOTIFY `value`: 0 writes the notifier, 1 also raises the notify interrupt (WRITE_AND_AWAKEN). */
int nvc_sync_notify(nvc *n, unsigned subc, u32 value, const char *step);
/* After a method the chip refuses: arms a notify, sends a NOP and logs what came back, which is the RM's choice (an
   error status in the notifier, the channel stopped, or the notify as usual), without holding it against the case.
   A stopped channel is replaced and the rest of the case's methods dropped. 0 when the channel went on, -1 when it
   stopped. */
int nvc_sync_error(nvc *n, unsigned subc, const char *step);
/* Gives up a channel a case left unusable: a fresh one, as after a stall. */
void nvc_give_up_channel(nvc *n);
/* Queues raw push-buffer words, headers the caller builds (NV4 and later). -1 without a push buffer (NV3) or once the
   case lost its channel. */
int nvc_raw(nvc *n, const u32 *words, unsigned count);
/* Sends one method alone and syncs, for per-method results of stubbed classes. */
int nvc_probe(nvc *n, unsigned subc, u32 mthd, u32 data);
/* Hands the queued methods to the chip without waiting. 0, or -1 when nothing was sent. */
int nvc_kick(nvc *n);

/* Two channels of one client. nvc_channel makes `chan` (0 or 1) the one objects and methods go to, opening
   channel 1 on first use; each channel keeps its own objects. 0 on success, -1 when the front end has one channel
   or the RM refuses. Cases leave channel 0 selected. */
int nvc_channel(nvc *n, unsigned chan);
/* Frees channel `chan` (not the selected one) with its objects; the next nvc_channel to it opens a fresh one. */
u32 nvc_channel_close(nvc *n, unsigned chan);
/* Selects a fresh channel 1: one that holds no objects yet, and every context DMA the client made before it. 0, or
   -1 when the front end has one channel or the RM refuses (channel 0 is then selected). */
int nvc_fresh_channel(nvc *n);
/* Frees the client, as the end of the process does. Nothing reaches the RM after it, so it ends the run. */
u32 nvc_release(nvc *n);
/* The CPU's time stamp counter, which runs on while the RM holds the CPU with interrupts off. */
u64 nvc_cycles(void);

/* Targets: a rectangle of pixels in test VRAM with a CPU reference copy. */
#define NVC_MAX_W 64
#define NVC_MAX_H 64

typedef struct nvc_target {
    u32         fmt; /* surface format, 62h:0300h numbering (1 Y8 ... 0Bh Y32) */
    u32         bpp;
    u32         w, h, pitch;
    u32         offset;                     /* in the VRAM DMA object */
    u32         ref[NVC_MAX_W * NVC_MAX_H]; /* expected raw pixel values */
    u32         got[NVC_MAX_W * NVC_MAX_H];
    u8          care[NVC_MAX_W * NVC_MAX_H]; /* 1: must match; 0: not defined by the docs */
    u32         tolerance;                   /* allowed difference per 8-bit component; 0 compares raw values */
    u32         compare;                     /* the bits of each pixel compared: the format's bits, less those no source defines */
    const char *note;                        /* why the reference is approximate, logged with the result */
} nvc_target;

/* Surface format helpers. */
u32 nvc_fmt_bpp(u32 fmt);
u32 nvc_fmt_mask(u32 fmt);
u32 nvc_encode(u32 fmt, u32 argb);
u32 nvc_decode(u32 fmt, u32 raw);

/* Case bracket: begin allocates targets from the start of test VRAM; end reads back, compares and logs. */
void nvc_case_begin(nvc *n, const char *fmt, ...);
/* Places a target at the next free 256-byte-aligned offset and fills both copies with `fill` (raw). */
void nvc_target_init(nvc *n, nvc_target *t, u32 fmt, u32 w, u32 h, u32 fill);
/* Leaves the top byte out of the comparison: no hardware run or driver defines it, so it is the model's choice. */
void nvc_target_skip_top_byte(nvc_target *t);
/* Sets one pixel of a target in VRAM and in the reference. */
void nvc_target_set(nvc *n, nvc_target *t, u32 x, u32 y, u32 raw);
/* One pixel of a target as VRAM holds it now (synced first). */
u32 nvc_target_get(nvc *n, const nvc_target *t, u32 x, u32 y);
/* Fills a target with a pattern of distinct colors, in VRAM and in the reference. */
void nvc_target_pattern(nvc *n, nvc_target *t);
/* The index of texel (x, y) of a 2^lw x 2^lh swizzled surface: x and y bits interleaved from bit 0, x first, the
   larger size's bits alone once the smaller runs out. */
u32 nvc_morton(u32 x, u32 y, u32 lw, u32 lh);
/* Reserves raw bytes in test VRAM (images, palettes, textures) and returns their offset. */
u32  nvc_vram_alloc(nvc *n, u32 size, u32 align);
void nvc_vram_write(nvc *n, u32 offset, const void *data, u32 size);
u32  nvc_sys_alloc(nvc *n, u32 size, u32 align);
void nvc_sys_write(nvc *n, u32 offset, const void *data, u32 size);
/* Logs the w x h pixels at (x, y) of `t` as INFO lines, a row a line, as A8R8G8B8 less alpha: what is drawn where no
   source settles the reference, so it is left out of the comparison. */
void nvc_log_block(nvc *n, const nvc_target *t, u32 x, u32 y, u32 w, u32 h, const char *what);
/* Ends the case: compares `t` (NULL for method-only cases) and writes the log line and BMP. */
void nvc_case_end(nvc *n, nvc_target *t);
/* Marks the case as refused (a needed class is missing) and ends it. */
void nvc_case_skip(nvc *n, const char *why);
/* A check besides the pixels (an event, a notifier record): logs it, and a failure gives the case the verdict
   CHECK-FAILED. Returns `ok`. */
int nvc_check(nvc *n, int ok, const char *fmt, ...);

/* The run: front ends call this after opening the channel and the context DMAs. Every suite runs twice: phase 0
   holds the cases NVIDIA's drivers send on that chip, phase 1 the rest (classes and methods no traced driver uses).
   A channel that stops in phase 1 then costs only phase-1 cases. */
typedef struct nvc_suite {
    const char *name;
    void (*run)(nvc *n, int phase);
} nvc_suite;

extern const nvc_suite nvc_suites_2d[];
extern const nvc_suite nvc_suites_3d[];
extern const nvc_suite nvc_suites_chan[];
extern const nvc_suite nvc_suites_pgraph[];

/* Class 56h or 96h on a 32 x 32 R5G6B5 target: the Celsius set-up of the 3D cases, then a flat green triangle,
   synced; `t` gets its reference. -1 when the RM refuses the class (the case is then skipped). */
int nvc_celsius_flat(nvc *n, u32 cls, nvc_target *t);

int nvc_run(nvc *n, int argc, char **argv);
/* nvc_run with other suite lists (NULL-terminated): phase 0 of every list, then phase 1. */
int nvc_run_lists(nvc *n, int argc, char **argv, const nvc_suite *const *lists);
int nvc_selected(const char *suite);

/* CPU reference (nvclass_ref.c). */
typedef struct nvc_pipe {
    u32 op;         /* OPERATION 0-5 */
    u32 rop;        /* ROP3 */
    int pattern;    /* a pattern is bound */
    u32 pat_shape;  /* 0 8x8, 1 64x1, 2 1x64 */
    u32 pat_select; /* 1 monochrome, 2 color */
    u32 pat_bits[2];
    u32 pat_color[2];  /* A8R8G8B8 */
    u32 pat_cells[64]; /* X8R8G8B8 */
    u32 beta;          /* 8-bit factor */
    u32 beta4;         /* B, G, R, A bytes */
    int key;           /* a chroma key is bound and active */
    u32 key_argb;
    int clip; /* a user clip is bound */
    int cx0, cy0, cx1, cy1;
} nvc_pipe;

void nvc_pipe_init(nvc_pipe *p);
u32  nvc_rop3(u32 rop, u32 p, u32 s, u32 d);
/* Expands a color of a class color format to A8R8G8B8. */
u32  nvc_color_argb(u32 kind, u32 value);
void nvc_ref_plot(nvc_target *t, const nvc_pipe *p, int x, int y, u32 src_argb);
void nvc_ref_raw(nvc_target *t, int x, int y, u32 raw);
void nvc_ref_rect(nvc_target *t, const nvc_pipe *p, int x, int y, int w, int h, u32 argb);
void nvc_ref_line(nvc_target *t, const nvc_pipe *p, int x0, int y0, int x1, int y1, u32 argb);
void nvc_ref_triangle(nvc_target *t, const nvc_pipe *p, const int *xy, u32 argb);
/* A flat 3D triangle (x, y pairs in pixels); pixels within 0.8 of an edge are left out of the comparison. */
void nvc_ref_flat_triangle(nvc_target *t, const float *xy, u32 argb);

/* Color kinds for nvc_color_argb. */
enum {
    NVC_K_Y8 = 1,
    NVC_K_X16A8Y8,
    NVC_K_X24Y8,
    NVC_K_A1R5G5B5,
    NVC_K_X1R5G5B5,
    NVC_K_X16A1R5G5B5,
    NVC_K_X17R5G5B5,
    NVC_K_R5G6B5,
    NVC_K_A16R5G6B5,
    NVC_K_X16R5G6B5,
    NVC_K_A8R8G8B8,
    NVC_K_X8R8G8B8,
    NVC_K_X16Y16
};

/* Surface format numbers (62h:0300h). */
enum {
    NVC_S_Y8         = 1,
    NVC_S_X1R5G5B5_Z = 2,
    NVC_S_X1R5G5B5   = 3,
    NVC_S_R5G6B5     = 4,
    NVC_S_Y16        = 5,
    NVC_S_X8R8G8B8_Z = 6,
    NVC_S_X8R8G8B8   = 7,
    NVC_S_A8R8G8B8   = 0xA,
    NVC_S_Y32        = 0xB
};

/* The chip's 2D surface pair class and context classes. */
u32 nvc_surf2d_class(const nvc *n);
/* Binds a 2D surface pair at subchannel `subc` with destination and source in test VRAM. */
int nvc_surf2d(nvc *n, unsigned subc, u32 fmt, u32 pitch, u32 dst_offset, u32 src_offset);

/* Front-end helpers. */
/* Reads "-chip N" (hex: 3, 4, 5, 10, 15), "-driver TEXT", "-timeout MS" (decimal), "-resume CASE" and "-o DIR"
   (ending in a path separator) into `n`, opens DIR/nvclass.log and moves the remaining words (suite names) to the
   front of argv. Returns their count. */
int nvc_args(nvc *n, int argc, char **argv);

/* The NV4-style DMA push channel the NV4 and later front ends share: method headers count << 18 | subc << 13 |
   method in a push buffer, PUT and GET (byte offsets) at +40h and +44h of the channel's control area. */
typedef struct nvc_push {
    volatile u32 *buf;
    u32           words;
    u32           cur;
    volatile u32 *control;
    int           stalled; /* the channel stopped consuming; methods are dropped until the next reopen */
    u32           timeout_ms;
} nvc_push;

void nvc_push_init(nvc_push *p, volatile u32 *buf, u32 bytes, volatile u32 *control, u32 timeout_ms);
void nvc_push_methods(nvc_push *p, unsigned subc, u32 mthd, const u32 *data, unsigned count);
/* Raw words: a header the caller built and its data. */
void nvc_push_words(nvc_push *p, const u32 *words, unsigned count);
/* Writes PUT; wraps to the start once past half the buffer. 0, or -1 when the channel stopped consuming. */
int nvc_push_kick(nvc_push *p);
/* Writes PUT as any byte offset and waits for GET to reach it; returns GET. The channel is stalled after it. */
u32 nvc_push_put(nvc_push *p, u32 put);

#endif
