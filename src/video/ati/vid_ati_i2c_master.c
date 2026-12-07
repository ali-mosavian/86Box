/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Rage 128 and Radeon R100 family: the hardware-assisted I2C
 *          master behind I2C_CNTL_0, I2C_CNTL_1 and I2C_DATA.
 *
 *          The chips carry a small I2C bus master for multimedia parts
 *          such as video decoders and TV tuners. A client loads the slave
 *          address and any data bytes into a 16-entry buffer through
 *          I2C_DATA, sets the byte counts and the enable in I2C_CNTL_1,
 *          and writes I2C_CNTL_0 with I2C_GO; it then polls I2C_CNTL_0
 *          until I2C_GO reads 0 and one of I2C_DONE, I2C_NACK or I2C_HALT
 *          is set [3]. The sample code there drives it that way, and so do
 *          the Radeon drivers [5], [6]. The Rage 128 and the R100 lay the
 *          fields out alike: the M6 guide's DVI copy of the block has the
 *          Rage 128's fields at the same bits, I2C_ADDR_COUNT in [10:8]
 *          [4], and XFree86 programs the address count there on the R100
 *          and RV100 [6]. Each chip places the three registers and routes
 *          the interrupt; the buffer and the transfer are vid_ati_i2c.c's.
 *
 *          The master is wired to its own bus, an 86Box I2C bus with no
 *          device on it unless the board fits one. With nothing fitted,
 *          every transfer that sends a byte ends the way it ends on such a
 *          card: the address byte is not acknowledged, I2C_NACK is set and
 *          I2C_DONE stays 0, which a client takes to mean no part answers
 *          at that address. Monitor DDC is a separate bus, bit-banged
 *          through the GPIO pads, and does not pass through here. A part
 *          attaches to the bus with i2c_sethandler under the master's
 *          mutex and needs no change in this file.
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "RAGE 128 PRO Register Reference Guide",
 *              RRG-G04500-C Rev 1.01, January 2000: the group and its
 *              16-entry buffer (Multimedia Registers, p. 2-3).
 *
 *          [2] ATI Technologies, "RAGE 128 Register Reference Supplement,
 *              Multimedia Registers", 1999: the I2C_CNTL_0, I2C_CNTL_1 and
 *              I2C_DATA pages, every field 0 at reset. Cited as
 *              "Multimedia Registers: <register>".
 *
 *          [3] ATI Technologies, "RAGE 128 Programmer's Guide Supplement,
 *              Video Capture", 1999, section 8.2, Inter IC Bus (I2C)
 *              Programming. Cited as "Video Capture: <section title>".
 *
 *          [4] ATI Technologies, "Mobility M6 Register Reference Guide",
 *              RRG-216M6-00-01OEM Rev 0.01, August 2000: DVI_I2C_CNTL_0,
 *              DVI_I2C_CNTL_1 and DVI_I2C_DATA (pp. 2-286, 2-287).
 *
 *          [5] Linux drivers/gpu/drm/radeon/radeon_i2c.c (MIT),
 *              r100_hw_i2c_xfer.
 *
 *          [6] xf86-video-ati 6.9.0 src/radeon_mm_i2c.c (MIT),
 *              RADEONI2CWriteRead and RADEON_I2C_Halt: the R100 and RV100
 *              address count at bit 8, I2C_GO polled until it falls.
 *
 * Authors: skiretic
 *          Ali Mosavian
 *
 *          Copyright 2026 skiretic.
 *          Copyright 2026 Ali Mosavian.
 */
#include <stddef.h>
#include <stdint.h>
#include <86box/i2c.h>
#include <86box/thread.h>
#include "vid_ati.h"

/* Run one transfer to its end (ati_i2c_transfer) and return the status
   bit it ends with. A byte nobody acknowledges ends it with I2C_NACK.
   Whether I2C_DONE is also set then is not documented; the Radeon driver
   treats "I2C_GO low with I2C_DONE clear" as a failed transfer [5], so it
   is left clear. No slave holds the clock low, so I2C_HALT, the time-out,
   is never set. */
static uint32_t
master_transfer(ati_i2c_master_t *m)
{
    const uint32_t c0 = m->cntl_0;
    const uint32_t c1 = m->cntl_1;

    if (!ati_i2c_transfer(&m->engine, m->bus, !!(c0 & ATI_I2C_START), !!(c0 & ATI_I2C_STOP),
                          !!(c0 & ATI_I2C_RECEIVE), ATI_I2C_ADDR_COUNT(c1), ATI_I2C_DATA_COUNT(c1)))
        return ATI_I2C_NACK;
    return ATI_I2C_DONE;
}

/* A write of I2C_CNTL_0. Returns 1 when the write ended a transfer in a
   way that raises I2C_INT.

   - I2C_DONE, I2C_NACK and I2C_HALT clear on a written 1 and keep their
     value on a written 0. The guide marks them read-only; clearing them
     by writing 1 is the first step of the documented sequence (Video
     Capture: Hardware Assisted I2C).
   - I2C_SOFT_RST resets the controller (Multimedia Registers:
     I2C_CNTL_0) at the write itself and is not kept. Every client loads
     the buffer right after writing it, which works only if the reset
     does not persist; it returns both buffer pointers to entry 0 and
     releases the bus. Reading it as 0 is modeled.
   - I2C_DRIVE_EN through I2C_ABORT and I2C_PRESCALE are kept as written.
     The pads and the clock are not modeled, so I2C_DRIVE_EN,
     I2C_DRIVE_SEL and I2C_PRESCALE have no other effect.
   - I2C_GO written 1 starts a transfer. The transfer completes inside
     this write, so I2C_GO always reads 0: on the chip it reads 1 while
     the bus is busy (Video Capture: Hardware Assisted I2C), for about
     ten clock periods of an address that nobody acknowledges, but every
     known client waits for it to fall before it reads the status, as the
     write sample in the same section does. Completing at the write is
     modeled.
   - I2C_ABORT written 1 ends the current operation by sending a stop
     and lets I2C_GO fall (Multimedia Registers: I2C_CNTL_0). No transfer
     is ever in flight, so the stop releases a slave that an earlier
     transfer left addressed, and a write carrying both I2C_ABORT and
     I2C_GO starts nothing. ATI's 4.13.7189 Windows 98 driver on the
     Radeon 7200 stops the bus that way and polls I2C_GO until it falls
     (trace).
   - I2C_GO with I2C_EN clear in I2C_CNTL_1 starts nothing and leaves the
     status alone; the guide does not say what the engine does, and this
     is modeled. */
static int
master_write_cntl_0(ati_i2c_master_t *m, uint32_t val, uint32_t mask)
{
    const uint32_t w = val & mask;
    uint32_t       st;

    m->cntl_0 &= ~(w & ATI_I2C_STATUS);
    if (w & ATI_I2C_SOFT_RST) {
        m->engine.wptr = 0;
        m->engine.rptr = 0;
        ati_i2c_release(&m->engine);
    }
    m->cntl_0 = (m->cntl_0 & ~(mask & ATI_I2C_CNTL_0_LATCH)) | (w & ATI_I2C_CNTL_0_LATCH);

    if (w & ATI_I2C_ABORT) {
        ati_i2c_release(&m->engine);
        return 0;
    }
    if (!(w & ATI_I2C_GO) || !(m->cntl_1 & ATI_I2C_EN))
        return 0;
    m->cntl_0 &= ~ATI_I2C_STATUS;
    st = master_transfer(m);
    m->cntl_0 |= st;
    return !!(st & (ATI_I2C_NACK | ATI_I2C_HALT));
}

/* I2C_DATA reads the entry at the read pointer in bits 7:0 and advances
   the pointer (Multimedia Registers: I2C_DATA, I2C_CNTL_1). Each CPU
   access reaches this once, whatever its width, so a byte read and a
   dword read each take one entry. */
uint32_t
ati_i2c_master_read(ati_i2c_master_t *m, ati_i2c_reg_t reg)
{
    uint32_t v;

    thread_wait_mutex(m->mtx);
    switch (reg) {
        case ATI_I2C_CNTL_0:
            v = m->cntl_0;
            break;
        case ATI_I2C_CNTL_1:
            v = m->cntl_1;
            break;
        default:
            v = ati_i2c_pop(&m->engine);
            break;
    }
    thread_release_mutex(m->mtx);
    return v;
}

/* A write to I2C_DATA that includes byte 0 pushes that byte; bits 31:8
   are reserved. I2C_CNTL_1 keeps its documented fields.

   Every field changes under the mutex, because a ring packet can write
   these registers on the command processor's thread while the CPU thread
   polls them. The caller raises the interrupt after this returns, so the
   master never holds its mutex while the chip's interrupt block runs. A
   slave on the bus is called with the mutex held and must not access
   these registers. */
int
ati_i2c_master_write(ati_i2c_master_t *m, ati_i2c_reg_t reg, uint32_t val, uint32_t mask)
{
    int irq = 0;

    thread_wait_mutex(m->mtx);
    switch (reg) {
        case ATI_I2C_CNTL_0:
            irq = master_write_cntl_0(m, val, mask);
            break;
        case ATI_I2C_CNTL_1:
            m->cntl_1 = ((m->cntl_1 & ~mask) | (val & mask)) & ATI_I2C_CNTL_1_MASK;
            break;
        default:
            if (mask & 0xff)
                ati_i2c_push(&m->engine, (uint8_t) val);
            break;
    }
    thread_release_mutex(m->mtx);
    return irq;
}

/* All three registers reset to 0 (Multimedia Registers: I2C_CNTL_0,
   I2C_CNTL_1, I2C_DATA); the buffer is cleared with them. */
void
ati_i2c_master_reset(ati_i2c_master_t *m)
{
    thread_wait_mutex(m->mtx);
    ati_i2c_reset(&m->engine);
    m->cntl_0 = 0;
    m->cntl_1 = 0;
    thread_release_mutex(m->mtx);
}

void
ati_i2c_master_init(ati_i2c_master_t *m, const char *bus_name)
{
    m->mtx = thread_create_mutex();
    m->bus = i2c_addbus((char *) bus_name);
}

void
ati_i2c_master_close(ati_i2c_master_t *m)
{
    ati_i2c_release(&m->engine);
    i2c_removebus(m->bus);
    m->bus = NULL;
    thread_close_mutex(m->mtx);
    m->mtx = NULL;
}
