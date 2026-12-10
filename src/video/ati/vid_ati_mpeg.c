/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Rage 128 Pro and Radeon R100 family -- the MPEG-2
 *          macroblock engine: PACKET3 op 0x31, the IDCT and
 *          motion-compensation back end used for DVD playback.
 *
 *          One packet carries one macroblock: a list of writes to the four
 *          motion-compensation (MC) control registers, followed by the
 *          run-level DCT coefficients of the macroblock's six 8x8 blocks.
 *          The host parses the bitstream and sends dequantized coefficients
 *          as run-level pairs; the chip expands them, runs the IDCT, fetches
 *          the motion-compensated prediction from the frame buffer, adds the
 *          two and writes the result back (GCS: IDCT Engine, pp. 4-4-4-5 /
 *          PDF 52-53).
 *
 *          The RRG gives bit ranges for the fields of MC_SRC1_CNTL,
 *          MC_SRC2_CNTL, MC_DST_CNTL and MC_START_CNTL but describes none of
 *          them beyond the on/off values of SECONDARY_TEX_EN and ALPHA_EN
 *          (RRG: MC_SRC1_CNTL, p. 3-261 / PDF 279; RRG: MC_START_CNTL,
 *          p. 3-262 / PDF 280), and it has no page for the packet. What the
 *          fields mean, the packet grammar and the arithmetic come from
 *          reverse engineering four binaries. Addresses are virtual
 *          addresses at each image's preferred base.
 *
 *          - atimcraa.dll, ATI's MCAM motion-compensation DirectDraw HAL
 *            for the Rage 128 (base 0xb0100000). It carries a software
 *            model of the block, its Emulate path, which is the main source
 *            here: the packet parser (RE: atimcraa.dll @b0102770), the
 *            coefficient feeder (RE: atimcraa.dll @b0103020), the block
 *            assembler (RE: atimcraa.dll @b01043e0), the per-launch
 *            executor (RE: atimcraa.dll @b01045b0) and the four register
 *            decoders (RE: atimcraa.dll @b01042c0, @b0104310, @b0104340,
 *            @b0104370). The tables below are copied from the same image.
 *          - cinmst32.dll, the CineMaster MPEG-2 decoder in ATI's DVD
 *            player (base 0x4b000000), which builds the packets.
 *          - atimiaxx.dll, the IDCT authentication DLL (base 0x10000000),
 *            and ati3draa.dll, the DirectDraw display driver (base
 *            0xb00b0000), the two drivers of the authentication port.
 *
 *          The HAL, the authentication DLL and the display driver ship in
 *          ATI's Rage 128 Windows 98 driver package.
 *
 *          The R100 family has the same engine. ATI's DirectX VA driver
 *          for it, in the Windows XP display driver ati2dvag.dll, sends the
 *          same records to the same registers (RE: ati2dvag.dll
 *          6.13.3276 @29c00, the macroblock packets; @2c980, the
 *          slots and pitches); its Windows 98 Direct3D driver has the
 *          same code. Two things differ, and the engine takes both from
 *          the traffic rather than the chip: that driver ends every block
 *          with a code-0 record, scrambled or not, where the Rage 128's
 *          decoder ends a scrambled block with an FFh run, and the key
 *          steps at a block's end either way (RE: ati2dvag.dll @2f7f4,
 *          its software copy of the descramble); and the chip places the
 *          engine's addresses and its destination pitch (ati_mpeg_ops_t:
 *          vid_ati_rage128_mpeg.c, vid_ati_radeon_mpeg.c).
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "RAGE 128 PRO Register Reference Guide",
 *              RRG-G04500-C Rev 1.01, January 2000. Cited below as
 *              "RRG: <register>, p. <printed page> / PDF <viewer page>".
 *
 *          [2] ATI Technologies, "RAGE 128 VR / RAGE 128 GL Graphics
 *              Controller Specifications", GCS-C04100 Rev 0.05, November
 *              1998 (the IDCT engine overview). Cited as "GCS: ...".
 *
 *          [3] ISO/IEC 13818-2:1996, "Information technology -- Generic
 *              coding of moving pictures and associated audio information:
 *              Video", first edition, May 1996 (MPEG-2 video). Cited as
 *              "ISO/IEC 13818-2, <clause>".
 *
 *          [4] IEEE Std 1180-1990, "IEEE Standard Specifications for the
 *              Implementations of 8x8 Inverse Discrete Cosine Transform",
 *              March 1991.
 *
 * Authors: skiretic.
 *          Ali Mosavian
 *
 *          Copyright 2026 skiretic.
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <86box/86box.h>
#include <86box/path.h>
#include <86box/plat.h>
#include "vid_ati.h"

/* Row orders applied when the six transformed blocks are assembled into the
   residual (16 luma rows, then 8 rows each of Cb and Cr): [n] is the source
   row for destination row n. Luma is indexed by mode word bits [1:0],
   chroma by bit 2.

   Luma order 0 keeps the rows as they are, 1 takes the even rows and then
   the odd rows, and 2 interleaves the top eight rows with the bottom eight.
   Order 2 is the one that turns field-DCT blocks, where the top pair of
   blocks holds one field and the bottom pair the other, into frame order.
   Chroma order 0 keeps the rows and 1 takes even then odd.

   The HAL image holds the three luma orders (RE: atimcraa.dll @b0120310)
   and, directly after them, the two chroma orders (RE: atimcraa.dll
   @b01203d0). Luma entry 3 here is those chroma entries, the 16 values a
   luma index of 3 reaches past the end of the luma table. */
static const uint8_t mc_rowperm[4][16] = {
    { 0, 1, 2, 3, 4, 5,  6,  7,  8, 9,  10, 11, 12, 13, 14, 15 },
    { 0, 2, 4, 6, 8, 10, 12, 14, 1, 3,  5,  7,  9,  11, 13, 15 },
    { 0, 8, 1, 9, 2, 10, 3,  11, 4, 12, 5,  13, 6,  14, 7,  15 },
    { 0, 1, 2, 3, 4, 5,  6,  7,  0, 2,  4,  6,  1,  3,  5,  7  }
};
static const uint8_t mc_cperm[2][8] = {
    { 0, 1, 2, 3, 4, 5, 6, 7 },
    { 0, 2, 4, 6, 1, 3, 5, 7 }
};

/* Block geometry for the MC_START_CNTL.DST_HEIGHT_WIDTH code [31:29], as
   width and height (RE: atimcraa.dll @b0120420). A code with zero height is
   invalid and its launch is rejected.

   mc_pitch_adj is the multiplier that the [31:30] pitch fields of all three
   surfaces decode to: SCALE_PITCH_ADJ, SECONDARY_SCALE_PITCH_ADJ and
   DST_PITCH_ADJ (RE: atimcraa.dll @b0120410). The RRG describes the same
   field of SECONDARY_SCALE_PITCH as multiply by 1, 2 or 4, with 3 reserved
   (RRG: SECONDARY_SCALE_PITCH, p. 3-160 / PDF 178). The HAL's table maps 3
   to 0; this model does not reject a launch that uses it. */
static const uint8_t mc_blk_size[8][2] = {
    { 8,  4  },
    { 8,  8  },
    { 0,  0  },
    { 0,  0  },
    { 0,  0  },
    { 16, 8  },
    { 16, 16 },
    { 0,  0  }
};
static const uint8_t mc_pitch_adj[4] = { 1, 2, 4, 0 };

/* An op-0x31 header, count field masked out. */
#define MC_IS_HDR(v)   (((v) & 0xc000ffffu) == 0xc0003100u)
#define MC_CLAMP255(v) ((v) < 0 ? 0 : ((v) > 255 ? 255 : (v)))

static void mc_execute(ati_mpeg_t *m);

/* --- M2IA authentication ----------------------------------------------
   ATI_MPEG_AUTH_STATUS (0x1f88) and ATI_MPEG_AUTH_DATA (0x1f8c) are the
   authentication port the Rage XL has too (vid_ati_idct.c). The port gates
   MPEG decode: the decoder's coefficient copy (RE: cinmst32.dll @4b2466a0)
   returns without copying unless a session has completed, and the
   macroblock emitter that calls it ignores the return and advances its
   write pointer over the span the copy should have filled. An
   unauthenticated stream therefore carries register lists and no
   coefficients. */

/* One-shot log latches. The first armed session is logged because without
   one no coefficients arrive; the first wrong response is logged because it
   points at a fault in H. */
static int auth_armed_seen = 0;
static int auth_bad_seen   = 0;

static uint32_t
auth_data_read(ati_mpeg_t *m)
{
    const int      armed = ati_mia_armed(&m->mc.mia);
    const uint32_t v     = ati_mia_read(&m->mc.mia);

    if (!armed && ati_mia_armed(&m->mc.mia) && !auth_armed_seen) {
        auth_armed_seen = 1;
        m->ops->log("[%s M2IA] session armed: chal=%08x resp1=%08x resp2=%08x scramble=%08x\n", m->ops->name,
                    m->mc.mia.challenge, m->mc.mia.response, m->mc.mia.host_response, m->mc.mia.key);
    }
    return v;
}

static void
auth_data_write(ati_mpeg_t *m, uint32_t v)
{
    const ati_mia_state_t was = m->mc.mia.state;

    ati_mia_write(&m->mc.mia, v);
    if ((was == ATI_MIA_CHALLENGE) && (m->mc.mia.state == ATI_MIA_FAILED) && !auth_bad_seen) {
        auth_bad_seen = 1;
        pclog("[%s M2IA] wrong response: chal=%08x got=%08x want=%08x\n", m->ops->name, m->mc.mia.challenge, v,
              ati_mia_hash(m->mc.mia.challenge));
    }
}

/* The key advances six block steps for every packet that carries a
   macroblock, scrambled or not. On the scrambled lane the six steps come
   from the copy, one per 0xff-terminated record. The other macroblock
   emitters -- the inter emitter (RE: cinmst32.dll @4b006d50, the call at
   4b006f68) and the skipped-macroblock forms -- call a helper that steps
   the key six times and scrambles nothing (RE: cinmst32.dll @4b246f80).
   Packets with a count of 1 carry no macroblock and advance nothing.

   This schedule was checked against a dump of an armed session's op-0x31
   traffic (the dump below, 137 frames). The count-1 packets in it
   come three per frame and hold only a mode word. Under the schedule all
   113,937 coefficient records descramble to run words that are legal MPEG
   runs, and every scrambled macroblock uses exactly six steps. The packet handler
   sets the key from the value saved at packet entry instead of relying on
   the record walk, so a record list abandoned partway cannot leave the key
   out of step. */
static uint32_t
auth_advance_mb(uint32_t base)
{
    for (int i = 0; i < 6; i++)
        base = ati_mia_step(base);
    return base;
}

/* --- register file ---------------------------------------------------- */

/* The MC control registers keep their values between packets: a packet is
   a list of writes to them, and a field it does not write keeps its last
   value. The model depends on this. The intra form of the packet never
   writes MC_SRC1_CNTL (RE: cinmst32.dll @4b006ae0), so its launches use
   whatever IDCT_EN was last written; in captured guest traffic that is a
   direct register write of MC_SRC1_CNTL, once per frame.

   The field splits below are the RRG's bit ranges (RRG: MC_SRC1_CNTL,
   p. 3-261 / PDF 279), read the same way by the HAL's decoders (RE:
   atimcraa.dll @b01042c0, @b0104310, @b0104340). */
static void
mc_set_src1(ati_mpeg_t *m, uint32_t v)
{
    m->mc.x1      = v & 0x1fff;
    m->mc.y1      = (v >> 16) & 0xfff;
    m->mc.idct_en = (v >> 28) & 1;
    m->mc.sec_tex = (v >> 29) & 1;
    m->mc.adj1    = mc_pitch_adj[(v >> 30) & 3];
}

static void
mc_set_src2(ati_mpeg_t *m, uint32_t v)
{
    m->mc.x2   = v & 0x1fff;
    m->mc.y2   = (v >> 16) & 0xfff;
    m->mc.adj2 = mc_pitch_adj[(v >> 30) & 3];
}

static void
mc_set_dst(ati_mpeg_t *m, uint32_t v)
{
    m->mc.dx   = (v >> 16) & 0x3fff;
    m->mc.dy   = v & 0x3fff;
    m->mc.adjd = mc_pitch_adj[(v >> 30) & 3];
}

/* MC_START_CNTL is the launch write. Its fields are the source-1 slot
   (SCALE_OFFSET_PTR), the source-2 slot plus one with 0 meaning none
   (SECONDARY_OFFSET_PTR), the destination base (DST_OFFSET) and the block
   geometry (DST_HEIGHT_WIDTH) (RRG: MC_START_CNTL, p. 3-262 / PDF 280).
   The RRG names bit 25 ALPHA_EN; the HAL's executor uses it to choose
   between prediction plus residual and the residual alone (RE:
   atimcraa.dll @b01045b0). The write copies the current source and
   destination state into the launch queue.

   Returns 0 when the value fails the HAL's validity test -- source-1 slot
   above 11, source-2 slot above 5, or an invalid geometry (RE:
   atimcraa.dll @b0104370) -- or when the six-entry queue is full. The
   caller then abandons the rest of the packet. */
static int
mc_start(ati_mpeg_t *m, uint32_t v)
{
    ati_mpeg_launch_t *c;
    uint32_t           code = (v >> 29) & 7;
    uint32_t           s1   = v & 0xf;
    int32_t            s2   = (int32_t) ((v >> 26) & 7) - 1;

    if (!mc_blk_size[code][1] || s1 >= 12 || s2 >= 6)
        return 0;
    if (m->mc.ncmd >= 6)
        return 0;
    c           = &m->mc.cmd[m->mc.ncmd++];
    c->x1       = m->mc.x1;
    c->y1       = m->mc.y1;
    c->idct_en  = m->mc.idct_en;
    c->sec_tex  = m->mc.sec_tex;
    c->adj1     = m->mc.adj1;
    c->x2       = m->mc.x2;
    c->y2       = m->mc.y2;
    c->adj2     = m->mc.adj2;
    c->dx       = m->mc.dx;
    c->dy       = m->mc.dy;
    c->adjd     = m->mc.adjd;
    c->slot1    = s1;
    c->slot2    = s2;
    c->dst_addr = v & 0x01fffff0u;
    c->pred     = (v >> 25) & 1;
    c->w        = mc_blk_size[code][0];
    c->h        = mc_blk_size[code][1];
    return 1;
}

int
ati_mpeg_read(ati_mpeg_t *m, uint32_t off, uint32_t *val)
{
    if (off >= ATI_MPEG_SRC1_SLOT(0) && off <= ATI_MPEG_SRC1_SLOT(10)) {
        *val = m->mc.tex_off[(off - ATI_MPEG_SRC1_SLOT(0)) >> 2];
        return 1;
    }
    if (off >= ATI_MPEG_SEC_SLOT(0) && off <= ATI_MPEG_SEC_SLOT(10)) {
        *val = m->mc.sec_off[(off - ATI_MPEG_SEC_SLOT(0)) >> 2];
        return 1;
    }
    switch (off) {
        case ATI_MPEG_SCALE_PITCH:
            *val = m->mc.scale_pitch;
            return 1;
        case ATI_MPEG_SECONDARY_SCALE_PITCH:
            *val = m->mc.sec_scale_pitch;
            return 1;
        case ATI_MPEG_AUTH_STATUS:
            *val = ati_mia_status(&m->mc.mia);
            return 1;
        case ATI_MPEG_AUTH_DATA:
            *val = auth_data_read(m);
            return 1;
        default:
            break;
    }
    return 0;
}

int
ati_mpeg_write(ati_mpeg_t *m, uint32_t off, uint32_t val, uint32_t mask)
{
#define MERGE(f) (f) = ((f) & ~mask) | (val & mask)
    if (off >= ATI_MPEG_SRC1_SLOT(0) && off <= ATI_MPEG_SRC1_SLOT(10)) {
        MERGE(m->mc.tex_off[(off - ATI_MPEG_SRC1_SLOT(0)) >> 2]);
        return 1;
    }
    if (off >= ATI_MPEG_SEC_SLOT(0) && off <= ATI_MPEG_SEC_SLOT(10)) {
        MERGE(m->mc.sec_off[(off - ATI_MPEG_SEC_SLOT(0)) >> 2]);
        return 1;
    }
    switch (off) {
        case ATI_MPEG_SCALE_PITCH:
            MERGE(m->mc.scale_pitch);
            return 1;
        case ATI_MPEG_SECONDARY_SCALE_PITCH:
            MERGE(m->mc.sec_scale_pitch);
            return 1;
        case ATI_MPEG_AUTH_STATUS:
            MERGE(m->mc.auth_w88);
            ati_mia_write_status(&m->mc.mia, m->mc.auth_w88);
            return 1;
        case ATI_MPEG_AUTH_DATA:
            MERGE(m->mc.auth_w8c);
            auth_data_write(m, m->mc.auth_w8c);
            return 1;
        case ATI_MPEG_MC_SRC1_CNTL:
            MERGE(m->mc.src1_cntl);
            mc_set_src1(m, m->mc.src1_cntl);
            return 1;
        case ATI_MPEG_MC_SRC2_CNTL:
            MERGE(m->mc.src2_cntl);
            mc_set_src2(m, m->mc.src2_cntl);
            return 1;
        case ATI_MPEG_MC_DST_CNTL:
            MERGE(m->mc.dst_cntl);
            mc_set_dst(m, m->mc.dst_cntl);
            return 1;
        case ATI_MPEG_MC_START_CNTL:
            /* A launch written as a plain register write has no
               coefficients -- this model takes them only from the packet
               -- so it runs against a zero residual. In captured DVD
               player traffic every launch arrives inside an op-0x31
               packet. */
            MERGE(m->mc.start_cntl);
            m->mc.ncmd = 0;
            if (mc_start(m, m->mc.start_cntl)) {
                memset(m->mc.resid, 0, sizeof(m->mc.resid));
                mc_execute(m);
            }
            return 1;
        default:
            break;
    }
    return 0;
#undef MERGE
}

/* --- coefficients ------------------------------------------------------ */

/* One code-1 record carries four run-level pairs: the four run bytes in
   ctrl, high byte first, and the four levels as the signed 16-bit halves
   of b and then a, high half first. A run of 0xff ends the block early and
   its level is ignored. Levels are dequantized coefficients from the host,
   clamped to -2048..2047, the MPEG-2 saturation range (ISO/IEC 13818-2,
   7.4.3); the HAL's coefficient feeder applies the same clamp (RE:
   atimcraa.dll @b0103020). Returns 1 if the record ended the block. */
static int
mc_coefs(ati_mpeg_t *m, uint32_t ctrl, uint32_t a, uint32_t b)
{
    const int32_t lvl[4] = { (int16_t) (b >> 16), (int16_t) b,
                             (int16_t) (a >> 16), (int16_t) a };
    int           term   = 0;

    for (int i = 0; i < 4; i++) {
        uint32_t run = (ctrl >> (24 - 8 * i)) & 0xff;
        int32_t  v   = lvl[i];

        if (run == 0xff) {
            m->mc.pos = 64;
            term        = 1;
            continue;
        }
        m->mc.pos += (int) run;
        if (m->mc.pos >= 64)
            continue;
        if (v < -2048)
            v = -2048;
        else if (v > 2047)
            v = 2047;
        m->mc.blk_data[m->mc.blk][ati_idct_scan[m->mc.alt_scan][m->mc.pos]]
            = (int16_t) v;
        m->mc.pos++;
        m->mc.dirty = 1;
    }
    return term;
}

/* Assemble the six transformed blocks into the residual the executor
   reads: 16 luma rows of 16 (blocks 0 and 1 side by side on top, 2 and 3
   below), then 8 Cb rows and 8 Cr rows of 8, with the packet's row orders
   applied (RE: atimcraa.dll @b01043e0). */
static void
mc_assemble(ati_mpeg_t *m)
{
    const uint8_t *rp = mc_rowperm[m->mc.rowperm];
    const uint8_t *cp = mc_cperm[m->mc.cperm];
    int16_t        luma[16][16];

    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 8; c++) {
            luma[r][c]         = m->mc.blk_data[0][r * 8 + c];
            luma[r][c + 8]     = m->mc.blk_data[1][r * 8 + c];
            luma[r + 8][c]     = m->mc.blk_data[2][r * 8 + c];
            luma[r + 8][c + 8] = m->mc.blk_data[3][r * 8 + c];
        }
    for (int r = 0; r < 16; r++)
        memcpy(m->mc.resid[r], luma[rp[r]], 16 * sizeof(int16_t));
    for (int r = 0; r < 8; r++) {
        memcpy(m->mc.resid[16 + r], &m->mc.blk_data[4][cp[r] * 8],
               8 * sizeof(int16_t));
        memcpy(m->mc.resid[24 + r], &m->mc.blk_data[5][cp[r] * 8],
               8 * sizeof(int16_t));
    }
}

/* --- execution --------------------------------------------------------- */

static uint32_t
mc_slot_src1(const ati_mpeg_t *m, uint32_t slot)
{
    return (slot < 11) ? m->mc.tex_off[slot] : m->mc.sec_off[0];
}

static uint32_t
mc_slot_src2(const ati_mpeg_t *m, uint32_t slot)
{
    return m->mc.sec_off[slot + 1];
}

/* An 8 bpp plane at offset of video memory, pitch bytes a row, wrapping at its end as the launch addresses every
   byte through the VRAM mask. */
static gfx3d_surface_t
mc_plane(uint32_t offset, uint32_t pitch)
{
    gfx3d_surface_t s;

    memset(&s, 0, sizeof(s));
    s.buffer.offset = offset;
    s.buffer.pitch  = pitch;
    s.format        = GFX3D_FMT_Y8;
    s.wrap          = 1;
    return s;
}

/* A reference at half-pel accumulators x and y of the plane at offset: the position shifted right by one addresses
   it, and the low bit selects a half-pel average rounded up, (a + b + 1) / 2 in one direction or (a + b + c + d + 2) /
   4 in both, as MPEG-2 rounds (ISO/IEC 13818-2, 7.6.4). */
static void
mc_reference(gfx3d_blit_source_t *src, uint32_t offset, uint32_t pitch, uint32_t x, uint32_t y)
{
    src->kind       = GFX3D_BLIT_SRC_SURFACE;
    src->surface    = mc_plane(offset, pitch);
    src->convert    = GFX3D_CONVERT_CHANNELS;
    src->filter     = GFX3D_FILTER_LINEAR;
    src->round      = 1;
    src->round_once = 1;
    src->x          = (gfx3d_step_t) { (x & 1) ? 0x8000u : 0, 0x10000, 0x10000, INT32_MAX, 0 };
    src->y          = (gfx3d_step_t) { (y & 1) ? 0x8000u : 0, 0x10000, 0x10000, INT32_MAX, 0 };
}

/* Run one queued launch, as gfx3d blits. resid is its slice of the
   assembled residual (h rows of 16). Returns the rows used, so the next
   launch starts where this one stopped; the HAL checks the total against
   32 (RE: atimcraa.dll @b01043e0).

   Addressing and rounding follow the HAL's executor (RE: atimcraa.dll
   @b01045b0). Source positions are in half pixels (mc_reference). With a
   second reference the two predictions are averaged the same way, rounded
   up. The prediction plus the residual is clamped to 0..255; without
   prediction the residual is stored alone, over a still source of 0. Two
   references take three blits: the first prediction, the second averaged
   with it, then the residual added in place.

   Each surface's pitch is its pitch-adjust multiplier (SCALE_PITCH_ADJ,
   SECONDARY_SCALE_PITCH_ADJ or DST_PITCH_ADJ) times a base pitch in
   units of 8 pixels, one base per surface as in the HAL. Unless the chip
   gives them (ati_mpeg_ops_t.src_pitch), this model takes the sources'
   bases from SCALE_PITCH (source 1; a nine-bit field, [8:0], whose
   bit 9 is reserved and takes no part in the pitch: SDK: Table F-21,
   p. F-32 / PDF 322), SECONDARY_SCALE_PITCH (source 2; also a nine-bit
   field with bit 9 reserved: RRG: SECONDARY_SCALE_PITCH, p. 3-160 /
   PDF 178) and the chip's destination pitch (ati_mpeg_ops_t.dst_pitch:
   the Rage 128's DST_PITCH, a ten-bit field; RRG: DST_PITCH, p. 3-137 /
   PDF 155).

   Every address is the engine's until the chip places it in video memory
   (ati_mpeg_ops_t.vram). A launch with an address outside it is
   dropped. */
static int
mc_vram(ati_mpeg_t *m, uint32_t addr, uint32_t *off)
{
    static int outside_seen = 0;

    if (m->ops->vram(m->chip, addr, off))
        return 1;
    if (!outside_seen) {
        outside_seen = 1;
        m->ops->log("[%s MC] launch outside video memory, block dropped: %08x\n", m->ops->name, addr);
    }
    return 0;
}

static uint32_t
mc_src_pitch(const ati_mpeg_t *m, int src)
{
    if (m->ops->src_pitch)
        return m->ops->src_pitch(m->chip, src);
    return ((src ? m->mc.sec_scale_pitch : m->mc.scale_pitch) & 0x1ff) * 8u;
}

static int
mc_run(ati_mpeg_t *m, const ati_mpeg_launch_t *c, const int16_t (*resid)[16])
{
    static const gfx3d_step_t copy         = { 0, 1, 1, INT32_MAX, 0 };
    static uint8_t            zero         = 0;
    static gfx3d_memory_t     zero_mem     = { &zero, 1 };
    static int                no_idct_seen = 0;
    const uint32_t            p1           = c->adj1 * mc_src_pitch(m, 0);
    const uint32_t            p2           = c->adj2 * mc_src_pitch(m, 1);
    const uint32_t            pd           = c->adjd * m->ops->dst_pitch(m->chip);
    const int                 two          = c->pred && c->sec_tex && (c->slot2 >= 0);
    gfx3d_memory_t            res_mem      = { (uint8_t *) resid, c->h * 16 * (uint32_t) sizeof(int16_t) };
    gfx3d_blit_rect_t         rect         = { 0, 0, (int) c->w, (int) c->h, 0, 0, 0, 0 };
    gfx3d_blit_t              op;
    uint32_t                  dst;
    uint32_t                  src1 = 0;
    uint32_t                  src2 = 0;

    if (!c->idct_en) {
        /* The HAL's model refuses a launch with IDCT_EN clear and reports
           "IDCT not enabled - not supported for now" (RE: atimcraa.dll
           @b01045b0), so there is no evidence for what the chip does
           without it. The launch is dropped. */
        if (!no_idct_seen) {
            no_idct_seen = 1;
            m->ops->log("[%s MC] launch with IDCT_EN clear, block dropped:"
                        " dst=%08x %ux%u\n",
                        m->ops->name, c->dst_addr, c->w, c->h);
        }
        return (int) c->h;
    }
    if (!mc_vram(m, c->dst_addr + c->dy * pd + c->dx, &dst)
        || (c->pred && !mc_vram(m, mc_slot_src1(m, c->slot1) + (c->x1 >> 1) + (c->y1 >> 1) * p1, &src1))
        || (two && !mc_vram(m, mc_slot_src2(m, (uint32_t) c->slot2) + (c->x2 >> 1) + (c->y2 >> 1) * p2, &src2)))
        return (int) c->h;

    gfx3d_blit_reset(&op);
    op.dst            = mc_plane(dst, pd);
    op.outcome[0].rop = 0xcc;
    op.rects          = &rect;
    op.rect_count     = 1;
    if (!c->pred) {
        op.source.kind                  = GFX3D_BLIT_SRC_SURFACE;
        op.source.surface               = mc_plane(0, 0);
        op.source.surface.buffer.memory = &zero_mem;
        op.source.convert               = GFX3D_CONVERT_CHANNELS;
        op.source.x                     = (gfx3d_step_t) { 0, 0, 1, 0, 0 };
        op.source.y                     = op.source.x;
    } else {
        mc_reference(&op.source, src1, p1, c->x1, c->y1);
        if (two) {
            m->ops->blit(m->chip, &op);
            mc_reference(&op.source, src2, p2, c->x2, c->y2);
            op.outcome[0].action = GFX3D_BLIT_STORE_AVERAGE;
            op.average_round     = 1;
            m->ops->blit(m->chip, &op);
            /* the residual over the average, in place */
            memset(&op.source, 0, sizeof(op.source));
            op.source.kind       = GFX3D_BLIT_SRC_SURFACE;
            op.source.surface    = op.dst;
            op.source.convert    = GFX3D_CONVERT_CHANNELS;
            op.source.x          = copy;
            op.source.y          = copy;
            op.outcome[0].action = GFX3D_BLIT_STORE_ROP;
        }
    }
    op.source.residual.enable                = 1;
    op.source.residual.surface.buffer.memory = &res_mem;
    op.source.residual.surface.buffer.pitch  = 16 * sizeof(int16_t);
    op.source.residual.x                     = copy;
    op.source.residual.y                     = copy;
    m->ops->blit(m->chip, &op);
    return (int) c->h;
}

/* Run the queued launches. 3D primitives issued before them may still
   wait in a batch the chip holds back (the Rage 128's render workers),
   which draws into VRAM only when it is flushed. The command FIFO runs
   operations in the order they were issued (RRG: Memory Mapping,
   Figure 2-1, p. 2-4 / PDF 14), so the batch is drawn first: a launch then
   reads the primitives' pixels, its stores land after theirs, and a
   batched primitive samples the texels from before the launch. */
static void
mc_execute(ati_mpeg_t *m)
{
    int row = 0;

    if (m->mc.ncmd && m->ops->flush)
        m->ops->flush(m->chip);

    for (int i = 0; i < m->mc.ncmd; i++) {
        if (row + (int) m->mc.cmd[i].h > 32)
            break; /* would read past the assembled residual */
        row += mc_run(m, &m->mc.cmd[i], &m->mc.resid[row]);
    }
    m->mc.ncmd = 0;
}

static void
mc_reset_mb(ati_mpeg_t *m)
{
    m->mc.blk   = 0;
    m->mc.pos   = 0;
    m->mc.dirty = 0;
    m->mc.ncmd  = 0;
    memset(m->mc.blk_data, 0, sizeof(m->mc.blk_data));
}

/* Finish the current 8x8 block: transform it, apply the intra offset, and
   move to the next block. For an intra macroblock the HAL's model adds 128
   to each sample after the IDCT and clamps to 0..255 (RE: atimcraa.dll
   @b01032c0). In a scrambled packet the key steps at every block's end.
   The sixth block completes the macroblock: its queued launches run and a
   fresh macroblock starts. */
static void
mc_block_done(ati_mpeg_t *m)
{
    int16_t *b = m->mc.blk_data[m->mc.blk];

    if (m->mc.scrambled)
        m->mc.mia.key = ati_mia_step(m->mc.mia.key);
    ati_idct(b);
    if (m->mc.intra)
        for (int i = 0; i < 64; i++)
            b[i] = (int16_t) MC_CLAMP255(b[i] + 128);
    m->mc.dirty = 0;
    m->mc.pos   = 0;
    if (++m->mc.blk < 6)
        return;
    mc_assemble(m);
    mc_execute(m);
    mc_reset_mb(m);
}

/* Run whatever the macroblock has so far and start a fresh one. A
   macroblock can end with fewer than six blocks: the blocks it did not send
   stay zero, which is what MPEG-2 means by an uncoded block, and its
   launches still cover all 32 residual rows. */
static void
mc_flush(ati_mpeg_t *m)
{
    if (m->mc.dirty)
        mc_block_done(m);
    if (m->mc.ncmd) {
        mc_assemble(m);
        mc_execute(m);
    }
    mc_reset_mb(m);
}

/* Abandon the macroblock without running it. This is reached when the
   record list stops making sense. Running it would be unsafe: a destination
   decoded from a stale buffer tail is an arbitrary card address, and a
   write that lands on a live indirect buffer corrupts the command stream. */
static void
mc_drop(ati_mpeg_t *m)
{
    mc_reset_mb(m);
}

static void
mc_set_mode(ati_mpeg_t *m, uint32_t flags)
{
    m->mc.rowperm  = flags & 3;
    m->mc.cperm    = (flags >> 2) & 1;
    m->mc.alt_scan = (flags >> 4) & 1;
    m->mc.intra    = (flags >> 5) & 1;
}

/* --- packet ------------------------------------------------------------ */

/* The chip's dump switch (ati_mpeg_ops_t.dump_env: RAGE128_MCDUMP,
   RADEON_MCDUMP) =<path> writes every op-0x31 payload of an armed session
   as the device receives it, one line per packet, with the scramble key in
   force at packet entry. Diagnostic only. The descramble schedule has to
   be checked against real armed traffic, and packets rebuilt from a bus
   capture cannot show the key. */
static void
mc_dump(ati_mpeg_t *m, const uint32_t *pl, uint32_t count, uint32_t key)
{
    if (!m->dump_tried) {
        const char *env = getenv(m->ops->dump_env);
        char        rel[512];
        char        path[1024 + 512];

        m->dump_tried = 1;
        if (env && *env && strlen(env) >= sizeof(rel))
            /* refused rather than cut short: a shorter path names a
               different file, which the dump would then overwrite */
            pclog("[%s MC] dump path longer than %u bytes, dump off\n", m->ops->name,
                  (unsigned) sizeof(rel) - 1);
        else if (env && *env) {
            /* a relative path is taken from the machine's folder; the
               folder path already ends in a separator, and the buffer
               holds the longest folder path plus the longest relative
               one */
            snprintf(rel, sizeof(rel), "%s", env);
            if (path_abs(rel))
                snprintf(path, sizeof(path), "%s", rel);
            else
                snprintf(path, sizeof(path), "%s%s", usr_path, rel);
            m->dump = plat_fopen(path, "w");
        }
    }
    if (!m->dump)
        return;
    fprintf(m->dump, "MB %08x %u %08x", pl[0], count, key);
    for (uint32_t i = 1; i < count; i++)
        fprintf(m->dump, " %08x", pl[i]);
    fputc('\n', m->dump);
}

/* op 0x31: one MPEG-2 macroblock per packet. payload[0] is the mode word
   and the rest is a list of self-describing records (RE: atimcraa.dll
   @b0102770):

     0        end of block: transform it and advance; the sixth ends the macroblock
     1  +3    four run-level coefficient pairs
     2, 4     reserved codes, walked past with no register write
     3  +1    MC_START_CNTL, the last record of every register list
     5  +4x2  MC_SRC2_CNTL, MC_SRC1_CNTL, MC_DST_CNTL, MC_START_CNTL; luma, then chroma
     6  +3x2  MC_SRC1_CNTL, MC_DST_CNTL, MC_START_CNTL; luma, then chroma
     7  +2    MC_DST_CNTL, MC_START_CNTL

   Codes 5 and 6 run twice off one code word: 4:2:0 chroma is the same
   command with every coordinate halved.

   Mode bit 0x400 marks the decoder's out-of-line lane (RE: cinmst32.dll
   @4b006ae0): the coefficient records are built in a scratch buffer, and a
   copy (RE: cinmst32.dll @4b2466a0) places them after the register list.
   That copy needs a completed M2IA session, and the caller ignores its
   error return, so without a session the decoder still advances its write
   pointer over the span. The packet's count then covers a region that
   still holds the buffer's previous contents. A capture of an
   unauthenticated session shows exactly that: all 413,137 nonzero dwords
   in those regions equal what the same buffer address held the previous
   time the buffer was used, and none of the 116,007 op-0x31 headers found
   inside payloads is new. So one packet is one macroblock, and everything
   after a 0x400 register list is stale.

   Without a session a 0x400 packet therefore ends at its code-3 record and
   runs its six blocks with no coefficients, the only data that exists for
   them. With a session the records are present and scrambled, and the walk
   continues into them. Anything else that stops the walk marks a stale
   tail and abandons the packet, because decoding stale bytes produces
   launches at arbitrary card addresses.

   ATI's R100 DirectX VA driver sends 0x400 only with a session, and puts
   every block's records in line, each block ended by a code-0 record
   (RE: ati2dvag.dll @29c00). */
int
ati_mpeg_packet3(ati_mpeg_t *m, uint32_t hdr, const uint32_t *pl, uint32_t count)
{
    uint32_t p = 1;
    uint32_t mode;
    uint32_t key_base;
    int      armed;
    int      scratch;

    if (ATI_PM4_T3_OPCODE(hdr) != ATI_MPEG_PACKET)
        return 0;
    if (!count)
        return 1; /* no payload, so no macroblock */

    ati_idct_init();
    mode     = pl[0];
    armed    = ati_mia_armed(&m->mc.mia);
    scratch  = (mode & 0x400) && armed;
    key_base = m->mc.mia.key;
    if (armed)
        mc_dump(m, pl, count, key_base);
    m->mc.scrambled = scratch;
    mc_set_mode(m, mode);
    mc_reset_mb(m);
    if (mode & 0x40)
        goto done; /* mode-only packet: no record list follows */

    while (p < count) {
        uint32_t code = pl[p++];
        int      reps = (code == 5 || code == 6) ? 2 : 1;

        /* In the capture above every op-0x31 header inside a payload lay
           in a stale span, so one here means the macroblock's real records
           have ended. */
        if (MC_IS_HDR(code))
            break;
        while (reps--) {
            uint32_t need;

            if (code == 0) {
                mc_block_done(m);
                continue;
            }
            if (code == 2 || code == 4)
                continue; /* reserved: walked past, no register written */
            if (code > 7)
                goto bad;
            need = code == 1 ? 3u : code == 5 ? 4u
                : code == 6                   ? 3u
                : code == 7                   ? 2u
                                              : 1u;
            if (p + need > count)
                goto bad;
            /* A header cannot be a record's argument either; one there is
               stale too. */
            for (uint32_t i = 0; i < need; i++)
                if (MC_IS_HDR(pl[p + i]))
                    goto bad;
            if (code == 1) {
                uint32_t ctrl = pl[p];
                int      term;

                if (scratch)
                    ctrl = ati_mia_unscramble(&m->mc.mia, ctrl);
                term = mc_coefs(m, ctrl, pl[p + 1], pl[p + 2]);
                p += 3;
                /* On the Rage 128 decoder's out-of-line lane only fixed
                   16-byte records are written, so the 0xff run that closes
                   a block is the only block delimiter there, and the key
                   steps after it: six per macroblock, the same count as
                   the six-step helper (RE: cinmst32.dll @4b246f80). */
                if (scratch && term)
                    mc_block_done(m);
                continue;
            }
            if (code == 5)
                mc_set_src2(m, pl[p++]);
            if (code == 5 || code == 6)
                mc_set_src1(m, pl[p++]);
            if (code >= 5)
                mc_set_dst(m, pl[p++]);
            if (!mc_start(m, pl[p++]))
                goto bad;
        }
        /* The code-3 record closes the register list. Without a session
           the rest of a 0x400 packet is the stale span: finish the six
           blocks the decoder ended out of line, all of them empty, so
           intra blocks store the +128 offset and predicted blocks are a
           plain motion-compensated copy. The stale bytes are never read. */
        if (code == 3 && (mode & 0x400) && !scratch) {
            for (int i = m->mc.blk; i < 6; i++)
                mc_block_done(m);
            goto done;
        }
    }
    mc_flush(m);
    goto done;
bad:
    mc_drop(m);
done:
    m->mc.scrambled = 0;
    if (armed && count > 1)
        m->mc.mia.key = auth_advance_mb(key_base);
    return 1;
}

void
ati_mpeg_reset(ati_mpeg_t *m, const ati_mpeg_ops_t *ops, void *chip)
{
    m->ops  = ops;
    m->chip = chip;
    memset(&m->mc, 0, sizeof(m->mc));
}
