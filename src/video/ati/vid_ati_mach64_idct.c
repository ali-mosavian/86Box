/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Rage XL/XC MPEG-2 IDCT engine: the coefficient feed, the
 *          transform and the residual the draw engine adds to the motion
 *          compensated prediction.
 *
 *          The host parses the bitstream and sends dequantized DCT
 *          coefficients as run-level pairs. The chip expands them into 8x8
 *          blocks, transforms them and holds the results; a draw with
 *          ALPHA_TST_CNTL's IDCT_EN set then takes the block samples in
 *          place of the destination pixels of its blend and adds them to the
 *          pixels it generates, with the blend forced to Src + Dst (XL/XC
 *          RRG: ALPHA_TST_CNTL, p. 5-19 / PDF 163).
 *
 *          What the register reference gives:
 *
 *          - BM_ADDR (MM 0_92) bit 31 sends a bus master packet to the IDCT
 *            rather than the command FIFO. IDCT_FLAGS (30:29) 00 asks for
 *            the end of the block, an all-zero block when nothing came
 *            before it, and carries no data; 01 is triplets of RUN, LEVEL,
 *            LEVEL with GUIREG_ADR the index of IDCT_RUNS and the count
 *            3T-1; 10 is IDCT register writes with auto-increment (XL/XC
 *            RRG: BM_ADDR, p. 6-13 / PDF 225).
 *          - GUI_CNTL (MM 1_5E) bit 16, IDCT_PRSR_MODE, swaps the two
 *            IDCT_LEVEL writes of a triplet; bit 17,
 *            IDCT_BLOCK_GUI_INITIATOR, stops writes to the IDCT registers
 *            from starting the IDCT (XL/XC RRG: GUI_CNTL, p. 5-64 / PDF
 *            208).
 *          - IDCT_EN, ALPHA_TST_CNTL bit 15, above.
 *
 *          The reference has no page for the IDCT registers themselves.
 *          ATI's Windows 98 motion compensation HAL for the XL, atimcrae.dll
 *          (base 0xb0100000, in the 09/18/2000 ATIi9xae driver package),
 *          fills in what is used here:
 *
 *          - Its programmed I/O command player (RE: atimcrae.dll @b010c400)
 *            writes a triplet's RUN to block 1 +380h (MM 1_E0) and both
 *            LEVELs to +384h (MM 1_E1); for the end-of-block token it
 *            writes FFFFFFFFh to +380h; and it writes 40h to +3BCh (MM 1_EF)
 *            and waits for the engine to go idle. Its triplet header is
 *            A00001E0h, a count of 0 for one triplet where the reference
 *            gives 2, so a count is taken here as T-1 triplets for 0 and as
 *            3T-1 otherwise: count / 3 + 1 triplets either way.
 *          - Its native reconstruction state (RE: atimcrae.dll @b0103d20)
 *            sets ALPHA_TST_CNTL to 8000h (IDCT_EN), SCALE_3D_CNTL to
 *            98A40h (the scaler, ALPHA_FOG_EN blend, ONE + ONE) and
 *            DP_PIX_WIDTH to 80080888h (Y8 in and out): the residual is
 *            added by front-end scaler blits of the reference planes.
 *
 *          The register offsets of the IDCT ports, +380h, +384h and +3BCh,
 *          are those of IDCT_RUNS, IDCT_LEVELS and IDCT_CONTROL of the Rage
 *          128 (1F80h, 1F84h, 1FBCh, the same offsets within the 1K
 *          aperture), whose MPEG packet carries the same three dwords as
 *          one coefficient record (vid_ati_mpeg.c, mc_coefs, from
 *          atimcraa.dll @b0103020). The word formats below are that
 *          record's:
 *
 *            RUNS    four run bytes, the first coefficient's in 31:24;
 *                    FFh ends the block and its level is ignored, 3Fh is
 *                    an unused slot (ATI DVD Player 6.2 pads its last
 *                    triplet with it, then sends IDCT_FLAGS 00)
 *            LEVELS  two signed 16-bit levels, high half first; the
 *                    first LEVELS write of a triplet holds the first two
 *                    levels in mode 0; mode 1 reverses the two writes
 *
 *          An FFh run ends the block there and then: the HAL's command
 *          player ends a block by FFFFFFFFh in RUNS with no LEVELS after
 *          it, and the Rage 128's out-of-line coefficient lane has no other
 *          block delimiter. A block ended with nothing in it is the
 *          all-zero block, which is also what IDCT_FLAGS 00 asks for.
 *          IDCT_PRSR_MODE 1 takes the two LEVELS writes the other way
 *          round. Levels are clamped to -2048..2047, the MPEG-2 range, and
 *          placed by the zigzag scan (ISO/IEC 13818-2, 7.3). Nothing known
 *          selects the alternate scan on the XL, so it is not modelled.
 *
 *          Not documented anywhere at hand, and so chosen here:
 *
 *          - The transform is the direct separable IDCT in double
 *            precision rounded to the nearest integer, the reference form
 *            IEEE 1180 measures against, the Rage 128's (vid_ati_idct.c).
 *          - The draw engine takes the finished blocks in the order they
 *            were finished. A drawn rectangle is cut into 8x8 tiles, taken
 *            left to right and top to bottom: an 8x8 or 8x16 rectangle takes
 *            one block after another in its rows, a 16x16 luma macroblock
 *            takes blocks 0 and 1 side by side above 2 and 3, MPEG's own
 *            order. The tiles of one draw are consumed by it. A draw that
 *            finds too few blocks adds zero for the missing ones; native
 *            scaler submissions wait until their blocks are available.
 *          - Native IDCT_CONTROL bit 10 selects intra reconstruction, with
 *            a prediction bias of 128. Other control bits are stored only.
 *
 * Authors: Cacodemon345
 *
 *          Copyright 2026 Cacodemon345.
 */
#include <math.h>
#include "vid_ati_mach64.h"

/* The IDCT's registers, byte offsets in block 1 (MM 1_E0-1_EF). */
#define IDCT_FIRST       0x380
#define IDCT_RUNS        0x380
#define IDCT_LEVELS      0x384
#define IDCT_AUTH_STATUS 0x388
#define IDCT_AUTH_DATA   0x38c
#define IDCT_CONTROL     0x3bc
#define IDCT_LAST        0x3bc

/* GUI_CNTL */
#define GUI_CNTL_IDCT_PRSR_MODE      (1u << 16)
#define GUI_CNTL_IDCT_BLOCK_GUI_INIT (1u << 17)

/* Finished blocks held for the draw engine. A macroblock is six; this is
   room for many, so that a decoder sending a whole slice of coefficients
   before its draws loses nothing. */
#define IDCT_QUEUE 256

typedef struct idct_draw_t {
    struct idct_draw_t *next;
    void               *state;
    unsigned            blocks;
    void (*render)(mach64_t *, const void *);
} idct_draw_t;

struct mach64_idct_t {
    idct_draw_t *draw_head, *draw_tail;
    unsigned     pending_draws;
    int          draining;
    /* The authentication port (vid_ati_idct.c): ATIMIAAE maps logical
       1F88/1F8C to MM 1_E2/1_E3. */
    ati_mia_t mia;
    /* The block being fed: coefficients by raster position, the scan
       position of the next one, and whether any has arrived. */
    int16_t coef[64];
    int     pos;
    int     dirty;

    /* A triplet in progress: its RUNS word and the first LEVELS word. */
    uint32_t runs;
    uint32_t level0;
    int      phase; /* LEVELS writes taken since the RUNS write: 0, 1 */

    uint32_t regs[(IDCT_LAST - IDCT_FIRST) / 4 + 1];

    /* Finished blocks, oldest at head. */
    int16_t  queue[IDCT_QUEUE][64];
    unsigned head;
    unsigned count;

    /* Residual taken by the draw in progress: its first block and tiles
       across. */
    int      draw_tiles_x;
    int      draw_tiles;
    unsigned dropped; /* blocks overwritten unused, for the log */
    unsigned starved; /* tiles drawn with no block, for the log */
};

int
mach64_idct_authenticated(const mach64_t *mach64)
{
    return mach64->idct && ati_mia_armed(&mach64->idct->mia);
}

/* Native MCAM sets CONTROL=420 for intra macroblocks, then queues their
   Y/U/V rectangles before supplying the six coefficient blocks. */
int
mach64_idct_intra(const mach64_t *mach64)
{
    return mach64->idct && (mach64->idct->regs[(IDCT_CONTROL - IDCT_FIRST) / 4] & 0x400);
}

static void
idct_drain(mach64_t *m)
{
    mach64_idct_t *idct = m->idct;
    if (idct->draining)
        return;
    idct->draining = 1;
    while (idct->draw_head && idct->count >= idct->draw_head->blocks) {
        idct_draw_t *draw = idct->draw_head;
        idct->draw_head   = draw->next;
        if (!idct->draw_head)
            idct->draw_tail = NULL;
        idct->pending_draws--;
        draw->render(m, draw->state);
        free(draw->state);
        free(draw);
    }
    idct->draining = 0;
}

int
mach64_idct_defer(mach64_t *m, void *state, unsigned blocks, void (*render)(mach64_t *, const void *))
{
    mach64_idct_t *idct = m->idct;
    idct_draw_t   *draw;
    if (!idct || !blocks || blocks > IDCT_QUEUE || idct->pending_draws >= IDCT_QUEUE || !(draw = calloc(1, sizeof(*draw)))) {
        free(state);
        return 0;
    }
    draw->state  = state;
    draw->blocks = blocks;
    draw->render = render;
    if (idct->draw_tail)
        idct->draw_tail->next = draw;
    else
        idct->draw_head = draw;
    idct->draw_tail = draw;
    idct->pending_draws++;
    idct_drain(m);
    return 1;
}

static void
idct_discard_draws(mach64_idct_t *idct)
{
    while (idct->draw_head) {
        idct_draw_t *next = idct->draw_head->next;
        free(idct->draw_head->state);
        free(idct->draw_head);
        idct->draw_head = next;
    }
}

/* Called synchronously, after draining the draw FIFO, so a status read
   observes preceding authentication writes. Other IDCT ports stay queued. */
int
mach64_idct_auth_read(mach64_t *mach64, uint32_t reg, uint32_t *val)
{
    mach64_idct_t *idct = mach64->idct;
    int            armed;

    if (!idct || (reg != IDCT_AUTH_STATUS && reg != IDCT_AUTH_DATA))
        return 0;
    if (reg == IDCT_AUTH_STATUS) {
        *val = ati_mia_status(&idct->mia);
        return 1;
    }
    armed = ati_mia_armed(&idct->mia);
    *val  = ati_mia_read(&idct->mia);
    if (!armed && ati_mia_armed(&idct->mia))
        pclog("Rage XL IDCT: authentication armed, key=%08x\n", idct->mia.key);
    return 1;
}

int
mach64_idct_auth_write(mach64_t *mach64, uint32_t reg, uint32_t val)
{
    mach64_idct_t *idct = mach64->idct;

    if (!idct || (reg != IDCT_AUTH_STATUS && reg != IDCT_AUTH_DATA))
        return 0;
    if (reg == IDCT_AUTH_STATUS)
        ati_mia_write_status(&idct->mia, val);
    else
        ati_mia_write(&idct->mia, val);
    return 1;
}

/* Transform the block being fed and queue it. A full queue drops its
   oldest block, which no draw took. */
static void
idct_block_done(mach64_idct_t *idct)
{
    unsigned slot;

    ati_idct(idct->coef);
    if (idct->count == IDCT_QUEUE) {
        idct->head = (idct->head + 1) % IDCT_QUEUE;
        idct->count--;
        if (!idct->dropped++)
            mach64_log("Rage XL IDCT: block queue full, oldest block dropped\n");
    }
    slot = (idct->head + idct->count) % IDCT_QUEUE;
    memcpy(idct->queue[slot], idct->coef, sizeof(idct->coef));
    idct->count++;

    memset(idct->coef, 0, sizeof(idct->coef));
    idct->pos   = 0;
    idct->dirty = 0;
}

/* Four run bytes, first in 31:24. GUI_CNTL's parser mode determines
   which level dword comes first before this expansion. */
static void
idct_triplet(mach64_idct_t *idct, uint32_t runs, uint32_t a, uint32_t b)
{
    const int32_t lvl[4] = { (int16_t) (a >> 16), (int16_t) a, (int16_t) (b >> 16), (int16_t) b };

    for (int i = 0; i < 4; i++) {
        uint32_t run = (runs >> (24 - 8 * i)) & 0xff;
        int32_t  v   = lvl[i];

        if (run == 0xff) {
            /* The end of the block; a block with nothing in it yet is the
               all-zero block. The rest of the word is padding. */
            idct_block_done(idct);
            break;
        }
        if (run == 0x3f) {
            /* Padding: the DVD player's decoder fills the rest of a
               triplet's run word with 3Fh and ends the block with an
               IDCT_FLAGS 00 packet. */
            continue;
        }
        idct->pos += (int) run;
        if (idct->pos >= 64)
            continue;
        if (v < -2048)
            v = -2048;
        else if (v > 2047)
            v = 2047;
        idct->coef[ati_idct_scan[0][idct->pos]] = (int16_t) v;
        idct->pos++;
        idct->dirty = 1;
    }
}

/* A write to an IDCT register, in the draw engine's order: reg is the byte
   offset in block 1. */
static void
idct_write(mach64_t *mach64, uint32_t reg, uint32_t val, int from_bm)
{
    mach64_idct_t *idct = mach64->idct;

    if (!idct || (reg < IDCT_FIRST) || (reg > IDCT_LAST))
        return;
    idct->regs[(reg - IDCT_FIRST) >> 2] = val;
    if (!from_bm && (mach64->rp.gui_cntl & GUI_CNTL_IDCT_BLOCK_GUI_INIT))
        return;

    switch (reg) {
        case IDCT_RUNS:
            /* CINMST32 @4B1B95B0 scrambles only the run word, preserves
               FFFFFFFF, and steps the key if any plaintext run is FF.
               Unauthenticated native MCAM traffic stays in the clear. */
            if (mach64_idct_authenticated(mach64) && mach64_idct_intra(mach64))
                val = ati_mia_descramble(&idct->mia, val);
            idct->runs  = val;
            idct->phase = 0;
            /* A RUNS word of FFh runs alone ends the block: the driver's
               end-of-block token has no LEVELS after it. */
            if (val == 0xffffffff)
                idct_triplet(idct, val, 0, 0);
            break;
        case IDCT_LEVELS:
            if (!idct->phase) {
                idct->level0 = val;
                idct->phase  = 1;
                break;
            }
            idct->phase = 0;
            if (idct->runs == 0xffffffff)
                break; /* ended on its RUNS write */
            if (mach64->rp.gui_cntl & GUI_CNTL_IDCT_PRSR_MODE)
                idct_triplet(idct, idct->runs, val, idct->level0);
            else
                idct_triplet(idct, idct->runs, idct->level0, val);
            break;
        default:
            break;
    }
    idct_drain(mach64);
}

void
mach64_idct_write(mach64_t *mach64, uint32_t reg, uint32_t val)
{
    idct_write(mach64, reg, val, 0);
}

void
mach64_idct_bm_write(mach64_t *mach64, uint32_t reg, uint32_t val)
{
    idct_write(mach64, reg, val, 1);
}

/* The end-of-block request of a BM_ADDR packet with IDCT_FLAGS 00. */
void
mach64_idct_end_block(mach64_t *mach64)
{
    mach64_idct_t *idct = mach64->idct;

    if (idct) {
        idct_triplet(idct, 0xffffffff, 0, 0);
        /* Clear inter residuals still advance the decoder's running key,
           one step for each of the six macroblock blocks. */
        if (mach64_idct_authenticated(mach64) && !mach64_idct_intra(mach64))
            idct->mia.key = ati_mia_step(idct->mia.key);
        idct_drain(mach64);
    }
}

int
mach64_idct_reg(const mach64_t *mach64, uint32_t reg)
{
    return mach64->idct && (reg >= IDCT_FIRST) && (reg <= IDCT_LAST);
}

/* A draw of width by height pixels that takes the residual: it takes the
   blocks of its tiles from the queue. */
void
mach64_idct_draw_begin(mach64_t *mach64, int width, int height)
{
    mach64_idct_t *idct = mach64->idct;

    idct->draw_tiles_x = (width + 7) >> 3;
    idct->draw_tiles   = idct->draw_tiles_x * ((height + 7) >> 3);
}

/* The residual of the pixel at dx, dy from the draw's first pixel, in the
   order it is drawn. */
int
mach64_idct_residual(const mach64_t *mach64, int dx, int dy)
{
    const mach64_idct_t *idct = mach64->idct;
    unsigned             tile = (unsigned) ((dy >> 3) * idct->draw_tiles_x + (dx >> 3));

    if (tile >= idct->count)
        return 0;
    return idct->queue[(idct->head + tile) % IDCT_QUEUE][((dy & 7) << 3) | (dx & 7)];
}

/* The rows of the draw begun, from its first, that the blocks the IDCT has reach: those past them have no residual. */
int
mach64_idct_draw_rows(const mach64_t *mach64)
{
    const mach64_idct_t *idct = mach64->idct;
    const unsigned       x    = idct->draw_tiles_x ? (unsigned) idct->draw_tiles_x : 1;

    return (int) (((idct->count + x - 1) / x) * 8);
}

void
mach64_idct_draw_end(mach64_t *mach64)
{
    mach64_idct_t *idct = mach64->idct;
    unsigned       n    = (unsigned) idct->draw_tiles;

    if (n > idct->count) {
        if (!idct->starved)
            mach64_log("Rage XL IDCT: a draw of %d tiles found %u blocks\n", idct->draw_tiles, idct->count);
        idct->starved += n - idct->count;
        n = idct->count;
    }
    idct->head = (idct->head + n) % IDCT_QUEUE;
    idct->count -= n;
    idct->draw_tiles = 0;
}

void
mach64_idct_reset(mach64_t *mach64)
{
    if (mach64->idct) {
        idct_discard_draws(mach64->idct);
        memset(mach64->idct, 0, sizeof(mach64_idct_t));
    }
}

mach64_idct_t *
mach64_idct_init(void)
{
    ati_idct_init();
    return calloc(1, sizeof(mach64_idct_t));
}

void
mach64_idct_close(mach64_idct_t *idct)
{
    if (idct)
        idct_discard_draws(idct);
    free(idct);
}
