/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Rage 128 Pro -- VIP host port: VIPH_REG_ADDR,
 *          VIPH_REG_DATA and VIPH_CH0_DATA to VIPH_TIMEOUT_STAT.
 *
 *          The chip is the master of a VESA Video Interface Port bus with
 *          up to four slaves (GCS: Video Interface Port (VIP), p. 4-10 /
 *          PDF 58). VIVO and All-in-Wonder 128 Pro boards fit a Rage
 *          Theater there; the other boards leave the bus empty. Software
 *          reaches a slave register through the register port: it writes
 *          the slave, the register and the direction to VIPH_REG_ADDR,
 *          then writes VIPH_REG_DATA for a write cycle, or reads
 *          VIPH_REG_DATA with VIPH_REGR_DIS clear to start a read cycle
 *          and reads it again, with VIPH_REGR_DIS set, for the data. It
 *          polls VIPH_REG_RDY in VIPH_CONTROL between the steps and
 *          checks VIPH_REG_STAT in VIPH_TIMEOUT_STAT, which the port sets
 *          when the slave does not answer within VIPH_MAX_WAIT phases
 *          (radeon_vip.c RADEONVIP_read, RADEONVIP_write). The Pro's video
 *          BIOS drives the port the same way at POST
 *          (Rage128progl_zerostate.VBI @c000:9438-9510), and its Rage
 *          Theater probe reads register 0 of each slave and looks for the
 *          Theater's device ID (@c000:a614).
 *
 *          A slave is a rage128_vip_slave_t a board attaches to one of
 *          the four slave addresses; no board does yet, so every cycle
 *          ends the way it ends on a board with an empty bus: nobody
 *          answers, and the port times out.
 *
 *          Modeled, and not documented:
 *          - A cycle completes inside the access that starts it, so
 *            VIPH_REG_RDY reads 0 at the next access. On the chip it
 *            reads 1 for the cycle's VIP clocks, under a microsecond for
 *            a time-out at the BIOS's settings; every known client polls
 *            it before the next step. The I2C master does the same
 *            (vid_ati_rage128_i2c.c).
 *          - A cycle to an empty slot with VIPH_MAX_WAIT 0 ("no time
 *            out") never ends: VIPH_REG_RDY stays 1 and no status is set,
 *            until VIPH_EN is cleared.
 *          - With VIPH_EN clear an access starts no cycle.
 *          - A VIPH_REG_DATA read starts a read cycle, whatever the
 *            direction bit in VIPH_REG_ADDR, and returns the register's
 *            value from before the cycle; a cycle that times out leaves
 *            the data register unchanged.
 *          - A cycle through the register port, to a register or to a
 *            FIFO port (VIPH_REG_ADDR bit 12), reports a time-out in
 *            VIPH_REG_STAT.
 *          - Interrupt polling (VIPH_DV_INT) of an empty slot times out:
 *            VIPH_AUTO_INT_STAT is set while polling of an empty slot is
 *            enabled, so an acknowledge is followed by the next failed
 *            poll at once. A fitted slave is polled without a time-out
 *            and raises nothing.
 *          - The four FIFO channels (VIPH_CHn_*) move data for the bus
 *            master's VIP queues (vid_ati_rage128_bm.c). A non-zero byte
 *            count written to VIPH_CHn_SBCNT starts a job when VIPH_EN and
 *            VIPH_DMA_MODE are set; its first cycle goes to the slave in
 *            VIPH_CHn_ADDR, and for an empty slot it times out with
 *            VIPH_FIFOn_STAT, no byte moved: VIPH_CHn_ABCNT keeps the
 *            whole count. A job to a fitted slave is not modeled.
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "RAGE 128 PRO Register Reference Guide",
 *              RRG-G04500-C Rev 1.01, January 2000. Cited below as
 *              "RRG: <register>, p. <printed page> / PDF <viewer page>".
 *              It has VIPH_CHn_DATA and VIPH_INT only.
 *
 *          [2] ATI Technologies, "RAGE 128 VR / RAGE 128 GL Graphics
 *              Controller Specifications", GCS-C04100 Rev 0.05, November
 *              1998: the bus and its slave time-out. Cited as "GCS".
 *
 *          [3] AMD, "M56 Register Reference", VIP Host Port Registers:
 *              the fields of every VIPH register at the offsets the Pro's
 *              BIOS uses. Cited as "M56: <register>".
 *
 *          [4] xf86-video-ati 6.7.192, src/radeon_vip.c: the register
 *              port protocol. Cited as "radeon_vip.c".
 *
 * Authors: Ali Mosavian.
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/thread.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_ati_rage128.h"
#include "vid_ati_rage128_regs.h"

/* Whether a cycle to an empty slot ends with a time-out (VIPH_MAX_WAIT
   phases, "Set to zero means no time out": M56: VIPH_CONTROL). */
static int
vip_times_out(const rage128_t *dev)
{
    return RAGE128_VIPH_MAX_WAIT(dev->viph_control) != 0;
}

/* Bring VIPH_INT, GEN_INT_STATUS bit 24, in line with the host port:
   it is set while a status bit of VIPH_TIMEOUT_STAT or a slave interrupt
   of VIPH_DV_INT is set with its mask bit (M56: VIPH_TIMEOUT_STAT, "'0'
   disable interrupt"), or while the VIP interrupt pin is asserted with
   VIPH_INTPIN_EN. Called with vip_mtx held, so two threads cannot store
   the summary out of order; the caller re-evaluates INTA after releasing
   the mutex. */
static void
vip_int_level(rage128_t *dev)
{
    uint32_t ts  = dev->viph_timeout_stat;
    uint32_t lvl = (ts & RAGE128_VIPH_STAT_BITS) & (ts >> RAGE128_VIPH_STAT_MASK_SHIFT);

    lvl |= ((dev->viph_dv_int & RAGE128_VIPH_DV_INT_STAT) >> 4)
        & (ts >> RAGE128_VIPH_DV_INT_MASK_SHIFT) & 0xf;
    if ((ts & RAGE128_VIPH_INTPIN_EN) && (ts & RAGE128_VIPH_INTPIN_INT))
        lvl = 1;
    if (lvl)
        atomic_fetch_or(&dev->gen_int_status, RAGE128_GIS_VIPH);
    else
        atomic_fetch_and(&dev->gen_int_status, ~RAGE128_GIS_VIPH);
}

/* Interrupt polling: an enabled poll of an empty slot times out. */
static void
vip_poll(rage128_t *dev)
{
    uint32_t en = dev->viph_dv_int & RAGE128_VIPH_DV_INT_EN;

    if (!(dev->viph_control & RAGE128_VIPH_EN) || !vip_times_out(dev))
        return;
    for (int n = 0; n < 4; n++)
        if ((en & (1u << n)) && !dev->vip_slave[n])
            dev->viph_timeout_stat |= RAGE128_VIPH_AUTO_INT_STAT;
}

/* One register-port cycle, at the slave, register or FIFO port and in
   the direction given. A slave that answers a read loads the data
   register; an empty slot times out, or hangs the port when time-outs
   are off. */
static void
vip_reg_cycle(rage128_t *dev, int read)
{
    uint32_t                   a     = dev->viph_reg_addr;
    uint16_t                   reg   = RAGE128_VIPH_ADDR_REG(a);
    const rage128_vip_slave_t *slave = dev->vip_slave[RAGE128_VIPH_ADDR_SLAVE(a)];
    int                        ok    = 0;

    if (!(dev->viph_control & RAGE128_VIPH_EN) || dev->vip_hung)
        return;
    if (slave) {
        uint32_t v = 0;

        if (a & RAGE128_VIPH_ADDR_FIFO)
            ok = read ? slave->fifo_read(slave->priv, reg, &v)
                      : slave->fifo_write(slave->priv, reg, dev->viph_reg_data);
        else
            ok = read ? slave->reg_read(slave->priv, reg, &v)
                      : slave->reg_write(slave->priv, reg, dev->viph_reg_data);
        if (ok && read)
            dev->viph_reg_data = v;
    }
    if (ok)
        return;
    if (!vip_times_out(dev)) {
        dev->vip_hung = 1;
        return;
    }
    dev->viph_timeout_stat |= RAGE128_VIPH_REG_STAT;
    rage128_log("RAGE128 VIP: %s of slave %u %s %03x timed out\n", read ? "read" : "write",
                RAGE128_VIPH_ADDR_SLAVE(a), (a & RAGE128_VIPH_ADDR_FIFO) ? "FIFO" : "register",
                reg);
}

/* A non-zero byte count written to VIPH_CHn_SBCNT starts a FIFO job on
   channel n ("Write non-zero byte count will trigger DMA": M56:
   VIPH_CH0_SBCNT), if the port is enabled for DMA. */
static void
vip_ch_job(rage128_t *dev, int n)
{
    uint32_t cnt = dev->viph_ch_sbcnt[n];

    if (!cnt || !(dev->viph_control & RAGE128_VIPH_EN)
        || !(dev->viph_control & RAGE128_VIPH_DMA_MODE))
        return;
    if (dev->vip_slave[(dev->viph_ch_addr[n] >> 6) & 3]) {
        rage128_log("RAGE128 VIP: channel %d job of %u bytes to a fitted slave not modeled\n",
                    n, cnt);
        return;
    }
    dev->viph_ch_abcnt[n] = cnt;
    if (vip_times_out(dev))
        dev->viph_timeout_stat |= RAGE128_VIPH_FIFO_STAT(n);
}

/* The channel registers are four groups of four, each register of
   channel n at its channel-0 offset plus 4n. Returns the channel-0
   offset and sets *n, or returns 0 for an offset outside the groups. */
static uint32_t
vip_ch_decode(uint32_t off, int *n)
{
    if (off < RAGE128_VIPH_CH0_DATA || off >= RAGE128_VIPH_CONTROL)
        return 0;
    *n = (off >> 2) & 3;
    return off & ~0x0cu;
}

/* Whether the host port decodes off. The Pro's map; the VR/GL has the
   port at other offsets (VIPH_CONTROL at 0x01d0 in xf86-video-r128
   r128_reg.h, the channel data ports at 0x01e4-0x01f0 per RRG p. B-6 /
   PDF 320), and the rest of its map is not documented, so it is not
   decoded there. */
static int
vip_decodes(const rage128_t *dev, uint32_t off)
{
    return dev->family == RAGE128_FAMILY_PRO
        && (off == RAGE128_VIPH_REG_ADDR || off == RAGE128_VIPH_REG_DATA
            || (off >= RAGE128_VIPH_CH0_DATA && off <= RAGE128_VIPH_TIMEOUT_STAT));
}

/* Register reads. VIPH_REG_DATA returns the data register and, with
   VIPH_REGR_DIS clear, starts a read cycle (M56: VIPH_TIMEOUT_STAT,
   "'0'= any host read from VIPH_REG_DATA will trigger VIP register
   cycle"); the value read is the one from before that cycle
   (radeon_vip.c: "the value returned here is garbage. The read merely
   initiates a register cycle"). */
int
rage128_vip_reg_read(rage128_t *dev, uint32_t off, uint32_t *val)
{
    int      n  = 0;
    uint32_t ch = vip_ch_decode(off, &n);

    if (!vip_decodes(dev, off))
        return 0;

    thread_wait_mutex(dev->vip_mtx);
    switch (ch ? ch : off) {
        case RAGE128_VIPH_REG_ADDR:
            *val = dev->viph_reg_addr;
            break;
        case RAGE128_VIPH_REG_DATA:
            *val = dev->viph_reg_data;
            if (!(dev->viph_timeout_stat & RAGE128_VIPH_REGR_DIS)) {
                vip_reg_cycle(dev, 1);
                vip_int_level(dev);
            }
            break;
        case RAGE128_VIPH_CH0_DATA:
            *val = dev->viph_ch_data[n];
            break;
        case RAGE128_VIPH_CH0_ADDR:
            *val = dev->viph_ch_addr[n];
            break;
        case RAGE128_VIPH_CH0_SBCNT:
            *val = dev->viph_ch_sbcnt[n];
            break;
        case RAGE128_VIPH_CH0_ABCNT:
            *val = dev->viph_ch_abcnt[n];
            break;
        case RAGE128_VIPH_CONTROL:
            /* VIPH_PWR_DOWN reads 0: nothing stops the host bus clock. */
            *val = dev->viph_control | (dev->vip_hung ? RAGE128_VIPH_REG_RDY : 0);
            break;
        case RAGE128_VIPH_DV_LAT:
            *val = dev->viph_dv_lat;
            break;
        case RAGE128_VIPH_DMA_CHUNK:
            *val = dev->viph_dma_chunk;
            break;
        case RAGE128_VIPH_DV_INT:
            *val = dev->viph_dv_int;
            break;
        default:
            *val = dev->viph_timeout_stat;
            break;
    }
    thread_release_mutex(dev->vip_mtx);
    rage128_gen_int_update(dev);
    return 1;
}

/* Register writes. Status bits that a written 1 acknowledges clear on
   that 1 and keep their value on a 0 (M56: VIPH_TIMEOUT_STAT,
   VIPH_DV_INT, "Clear ... with a '1'"); the other fields keep the
   written value. */
int
rage128_vip_reg_write(rage128_t *dev, uint32_t off, uint32_t val, uint32_t mask)
{
    int      n  = 0;
    uint32_t ch = vip_ch_decode(off, &n);

#define MERGE(r, m) (r) = (((r) & ~(mask & (m))) | (val & mask & (m)))

    if (!vip_decodes(dev, off))
        return 0;

    thread_wait_mutex(dev->vip_mtx);
    switch (ch ? ch : off) {
        case RAGE128_VIPH_REG_ADDR:
            MERGE(dev->viph_reg_addr, RAGE128_VIPH_ADDR_MASK);
            break;
        case RAGE128_VIPH_REG_DATA:
            MERGE(dev->viph_reg_data, 0xffffffffu);
            vip_reg_cycle(dev, 0);
            break;
        case RAGE128_VIPH_CH0_DATA:
            MERGE(dev->viph_ch_data[n], 0xffffffffu);
            break;
        case RAGE128_VIPH_CH0_ADDR:
            MERGE(dev->viph_ch_addr[n], RAGE128_VIPH_CH_ADDR_MASK);
            break;
        case RAGE128_VIPH_CH0_SBCNT:
            MERGE(dev->viph_ch_sbcnt[n], RAGE128_VIPH_CH_CNT_MASK);
            vip_ch_job(dev, n);
            break;
        case RAGE128_VIPH_CONTROL:
            MERGE(dev->viph_control, RAGE128_VIPH_CONTROL_MASK);
            if (!(dev->viph_control & RAGE128_VIPH_EN))
                dev->vip_hung = 0;
            break;
        case RAGE128_VIPH_DV_LAT:
            MERGE(dev->viph_dv_lat, RAGE128_VIPH_DV_LAT_MASK);
            break;
        case RAGE128_VIPH_DMA_CHUNK:
            MERGE(dev->viph_dma_chunk, RAGE128_VIPH_DMA_CHUNK_MASK);
            break;
        case RAGE128_VIPH_DV_INT:
            dev->viph_dv_int &= ~(val & mask & RAGE128_VIPH_DV_INT_STAT);
            MERGE(dev->viph_dv_int, RAGE128_VIPH_DV_INT_EN);
            break;
        case RAGE128_VIPH_TIMEOUT_STAT:
            dev->viph_timeout_stat &= ~(val & mask & RAGE128_VIPH_STAT_BITS);
            MERGE(dev->viph_timeout_stat, RAGE128_VIPH_TIMEOUT_MASK);
            break;
        default:
            break; /* VIPH_CHn_ABCNT is read-only */
    }
    vip_poll(dev);
    vip_int_level(dev);
    thread_release_mutex(dev->vip_mtx);
    rage128_gen_int_update(dev);
    return 1;
#undef MERGE
}

/* Fit a slave at VIP slave address slot (0-3), or empty the slot with
   NULL. The slave is called with vip_mtx held and must not access the
   host port's registers. */
void
rage128_vip_attach(rage128_t *dev, int slot, const rage128_vip_slave_t *slave)
{
    thread_wait_mutex(dev->vip_mtx);
    dev->vip_slave[slot & 3] = slave;
    thread_release_mutex(dev->vip_mtx);
}

/* Every register resets to 0 (M56: VIPH_CONTROL to VIPH_TIMEOUT_STAT).
   The slaves belong to the board and stay attached. */
void
rage128_vip_reset(rage128_t *dev)
{
    thread_wait_mutex(dev->vip_mtx);
    dev->viph_reg_addr = 0x00000000;
    dev->viph_reg_data = 0x00000000;
    memset(dev->viph_ch_data, 0, sizeof(dev->viph_ch_data));
    memset(dev->viph_ch_addr, 0, sizeof(dev->viph_ch_addr));
    memset(dev->viph_ch_sbcnt, 0, sizeof(dev->viph_ch_sbcnt));
    memset(dev->viph_ch_abcnt, 0, sizeof(dev->viph_ch_abcnt));
    dev->viph_control      = 0x00000000;
    dev->viph_dv_lat       = 0x00000000;
    dev->viph_dma_chunk    = 0x00000000;
    dev->viph_dv_int       = 0x00000000;
    dev->viph_timeout_stat = 0x00000000;
    dev->vip_hung          = 0;
    vip_int_level(dev);
    thread_release_mutex(dev->vip_mtx);
    rage128_gen_int_update(dev);
}

void
rage128_vip_init(rage128_t *dev)
{
    dev->vip_mtx = thread_create_mutex();
}

void
rage128_vip_close(rage128_t *dev)
{
    thread_close_mutex(dev->vip_mtx);
    dev->vip_mtx = NULL;
}
