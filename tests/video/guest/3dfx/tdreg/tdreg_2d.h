/* tdreg_2d.h: the Banshee and Voodoo3 2D engine as the 2D suites drive it (tdreg_2d.c): its registers, the pixel
   formats, the canvases the cases draw into, the transport the registers go by, and the operations that drive the
   chip and a model of it alike. The cases are the specification's (tdreg_2d_spec.c) and the paths 3dfx's drivers
   take (tdreg_2d_drv.c). Suite 2d writes the registers by MMIO; suite 2dfifo runs the same cases as CMDFIFO
   packets, the way the drivers send everything, and adds the packets only it can send. */
#ifndef TDREG_2D_H
#define TDREG_2D_H

#include "tdreg.h"

#define TWOD             0x100000u /* the 2D registers in BAR0 */
#define STATUS           0x000
#define CLIP0_MIN        0x008
#define CLIP0_MAX        0x00c
#define DST_BASE         0x010
#define DST_FORMAT       0x014
#define SRC_CK_MIN       0x018
#define SRC_CK_MAX       0x01c
#define DST_CK_MIN       0x020
#define DST_CK_MAX       0x024
#define BRES_ERROR0      0x028
#define BRES_ERROR1      0x02c
#define ROP              0x030
#define SRC_BASE         0x034
#define COMMAND_EXTRA    0x038
#define LINE_STIPPLE     0x03c
#define LINE_STYLE       0x040
#define PATTERN0_ALIAS   0x044
#define PATTERN1_ALIAS   0x048
#define CLIP1_MIN        0x04c
#define CLIP1_MAX        0x050
#define SRC_FORMAT       0x054
#define SRC_SIZE         0x058
#define SRC_XY           0x05c
#define COLOR_BACK       0x060
#define COLOR_FORE       0x064
#define DST_SIZE         0x068
#define DST_XY           0x06c
#define COMMAND          0x070
#define LAUNCH           0x080
#define PATTERN          0x100
#define REGS             0x200
#define SPACE_2D         0x800u /* the 2D registers' register numbers in CMDFIFO packets 1 and 4: SPACE_2D | reg >> 2 */

#define CMD_NOP          0u
#define CMD_BLT          1u
#define CMD_STRETCH      2u
#define CMD_HOST         3u
#define CMD_HOST_STRETCH 4u
#define CMD_FILL         5u
#define CMD_LINE         6u
#define CMD_POLYLINE     7u
#define CMD_POLYFILL     8u
#define CMD_MODE         0xfu
#define CMD_INITIATE     (1u << 8)
#define CMD_REVERSIBLE   (1u << 9) /* lines; the 2000 driver sets it on stretches that shrink */
#define CMD_INC_X        (1u << 10)
#define CMD_INC_Y        (1u << 11)
#define CMD_STIPPLE      (1u << 12)
#define CMD_PAT_MONO     (1u << 13)
#define CMD_RTL          (1u << 14)
#define CMD_BTT          (1u << 15)
#define CMD_TRANSPARENT  (1u << 16)
#define CMD_PAT_X(x)     ((uint32_t) (x) << 17)
#define CMD_PAT_Y(y)     ((uint32_t) (y) << 20)
#define CMD_CLIP1        (1u << 23)
#define CMD_ROP(r)       ((uint32_t) (r) << 24)

#define EXTRA_SRC_KEY    0x1u
#define EXTRA_DST_KEY    0x2u
#define EXTRA_PAT_ROW0   0x8u

#define SWIZZLE_BYTES    (1u << 20)
#define SWIZZLE_WORDS    (1u << 21)
#define PACK_BYTE        (1u << 22)
#define PACK_DWORD       (3u << 22)
#define PACK_MASK        (3u << 22)

#define BASE_TILED       (1u << 31)

#define ROP_SRCCOPY      0xcc
#define ROP_PATCOPY      0xf0
#define ROP_DST          0xaa
#define ROP_SRCINVERT    0x66
#define ROP_PATINVERT    0x5a

/* Pixel formats, as srcFormat and dstFormat 19:16 name them; MONO only as a source. */
typedef enum pixfmt_t { MONO,
                        F8,
                        F15,
                        F16,
                        F24,
                        F32 } pixfmt_t;

unsigned    fmt_bytes(pixfmt_t f);
unsigned    fmt_bits(pixfmt_t f);
const char *fmt_name(pixfmt_t f);
uint32_t    fmt_code(pixfmt_t f); /* srcFormat and dstFormat 19:16 */
uint32_t    fmt_mask(pixfmt_t f);
uint32_t    convert(uint32_t v, pixfmt_t from, pixfmt_t to);

/* A canvas: CW x CH pixels of a surface in frame buffer memory, and the pixels the engine should leave there. */
#define CW 64
#define CH 40

typedef struct canvas_t {
    uint32_t addr;   /* frame buffer offset of pixel (0, 0) */
    uint32_t stride; /* bytes, or tiles when tiled */
    pixfmt_t fmt;
    int      tiled; /* in tiles of 128 bytes by 32 rows */
    uint32_t px[CW * CH];
} canvas_t;

extern canvas_t dst_cv;
extern canvas_t src_cv;
extern uint32_t mirror[REGS / 4]; /* the registers as the cases wrote them, and as the model leaves them */

#define M(reg) mirror[(reg) >> 2]

/* The transport: send writes a register, put writes it and its mirror, launch writes the launch area. Through the
   CMDFIFO they gather into packets (2 for ascending registers, 1 for launch data and colorPattern runs), which
   flush sends; get, engine_idle and the canvas reads flush first. */
extern int via_fifo;
void       send(const board_t *b, uint32_t reg, uint32_t v);
void       put(const board_t *b, uint32_t reg, uint32_t v);
void       launch(const board_t *b, uint32_t v);
void       flush(const board_t *b);
uint32_t   get(const board_t *b, uint32_t reg);
int        engine_idle(const board_t *b);

uint32_t xy(int x, int y);
uint32_t hash(int x, int y, uint32_t seed);

/* A case: its id (2d-..., 2d-fifo-... through the CMDFIFO), canvases of the given formats filled with noise, the
   engine neutral. The canvases are linear unless a case tiles them first. case_open names a case alone. */
void case_open(const char *id, const char *source);
void begin(const board_t *b, const char *id, const char *source, pixfmt_t dst, pixfmt_t src);
void canvas_tile(canvas_t *c, int tiled);
void canvas_set(const board_t *b, canvas_t *c, int x, int y, uint32_t v);
void canvas_check(const board_t *b, const canvas_t *c, const char *what);
void bind(const board_t *b, uint32_t base_reg, uint32_t format_reg, const canvas_t *c);
void set_pattern(const board_t *b, uint32_t seed);

/* The model: one destination pixel of source s through clipping, the keys and the ROP; a mono source pixel; dstXY's
   advance. */
void ref_pixel(int x, int y, uint32_t s, int src_pass);
void ref_mono(int x, int y, int on);
int  src_key(uint32_t raw, pixfmt_t f);
void ref_advance(void);

/* The operations: each drives the chip and the model alike. BY_LAUNCH starts one by a launch-area write of its
   position, as the drivers start them, BY_COMMAND by the command register's bit 8. */
typedef enum start_t { BY_COMMAND,
                       BY_LAUNCH } start_t;

void fill(const board_t *b, uint32_t cmd, int x, int y, int w, int h, start_t start);
void blt(const board_t *b, uint32_t cmd, int sx, int sy, int dx, int dy, int w, int h, const canvas_t *src,
         start_t start);
void stretch(const board_t *b, uint32_t cmd, int sx, int sy, int sw, int sh, int dx, int dy, int dw, int dh);
void mono_blt(const board_t *b, uint32_t cmd, uint32_t addr, const uint8_t *bits, int pitch, int dx, int dy, int w,
              int h);

/* A host blt: the bytes of host[] in launch-area order, as the host lays out its bitmap. */
#define HOST_BYTES 2048
extern uint8_t host[HOST_BYTES];
void           fill_host(uint32_t seed);

typedef struct host_op_t {
    uint32_t cmd;    /* ROP and flags; the mode is added */
    uint32_t format; /* srcFormat 23:20: packing and swizzle */
    pixfmt_t src;    /* the host bitmap's format */
    int      align;  /* srcXY x as written: bits 4:0 (mono) or 1:0 (colour) place the first pixel */
    unsigned stride; /* bytes from row to row of the bitmap when not packed */
    int      dx, dy; /* the top-left corner */
    int      w, h;   /* the destination */
    int      sw;     /* source pixels a row when stretched, 0 for w */
    int      repeat; /* only the command written: the rest, and dstXY, as the last host blt left them */
} host_op_t;

void host_blt(const board_t *b, const host_op_t *op);
void line(const board_t *b, uint32_t cmd, int x0, int y0, int x1, int y1, start_t start);

/* A polygon by its two sides, each from the top vertex down, every edge vertical or diagonal so that each span's ends
   are the specification's own. */
typedef struct vertex_t {
    int x, y;
} vertex_t;

void polygon(const board_t *b, uint32_t cmd, const vertex_t *left, int nl, const vertex_t *right, int nr);

void cases_2d_spec(const board_t *b);
void cases_2d_drv(const board_t *b);
void cases_2d_fifo(const board_t *b);

#endif
