/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Rage Pro and Rage 128: the I2C engine behind I2C_CNTL_0,
 *          I2C_CNTL_1 and I2C_DATA, its 16-byte buffer and its transfers.
 *          The chips lay the registers out differently; each decodes its
 *          own and runs a transfer here.
 *
 * Authors: Marcos Alves, <https://github.com/Xeon3D>
 *          skiretic
 *          Ali Mosavian
 *
 *          Copyright 2026 Marcos Alves.
 *          Copyright 2026 skiretic.
 *          Copyright 2026 Ali Mosavian.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <86box/i2c.h>
#include "vid_ati.h"

void
ati_i2c_reset(ati_i2c_t *i2c)
{
    ati_i2c_release(i2c);
    memset(i2c->buf, 0, sizeof(i2c->buf));
    i2c->rptr = 0;
    i2c->wptr = 0;
}

/* The buffer is 16 entries deep; both pointers advance by one an access
   and wrap (Rage 128 Multimedia Registers: I2C_CNTL_1, I2C_DATA_COUNT). */
void
ati_i2c_push(ati_i2c_t *i2c, uint8_t b)
{
    i2c->buf[i2c->wptr] = b;
    i2c->wptr           = (i2c->wptr + 1) & (ATI_I2C_BUF_SIZE - 1);
}

uint8_t
ati_i2c_pop(ati_i2c_t *i2c)
{
    const uint8_t b = i2c->buf[i2c->rptr];

    i2c->rptr = (i2c->rptr + 1) & (ATI_I2C_BUF_SIZE - 1);
    return b;
}

void
ati_i2c_release(ati_i2c_t *i2c)
{
    if (i2c->held_on)
        i2c_stop(i2c->held_on, i2c->slave);
    i2c->held_on = NULL;
}

/* The engine sends the bytes at the read pointer: naddr address bytes,
   then for a transmit ndata data bytes. For a receive it then reads ndata
   bytes from the slave and appends them at the write pointer, so after a
   buffer reset and one address byte the first read of the data port
   returns the first byte received. The guides do not say where received
   bytes land; this placement is modeled.

   With start, the first byte is the slave address with the read bit in
   bit 0, and a start condition goes before it. When the previous transfer
   ended without a stop the bus is still held, and the start is a repeated
   one: no stop goes out first, which is how a register-address write
   becomes a read of that register. A slave on an 86Box bus hears only its
   own address, so one still held when a start names another is sent a
   stop (modeled). Without start the bytes continue the transaction the
   previous transfer left open.

   A byte nobody acknowledges ends the transfer at once and releases the
   bus (Rage 128 Video Capture: Hardware Assisted I2C: "Either the slave
   doesn't acknowledge, timeout, or the I2C_ABORT field is asserted, will
   terminate the transfer right away"). No slave holds the clock low, so
   the time-out never comes. A transfer with no byte to send has no
   acknowledge to miss and ends done; that case is not documented. */
int
ati_i2c_transfer(ati_i2c_t *i2c, void *bus, int start, int stop, int receive, unsigned int naddr, unsigned int ndata)
{
    const unsigned int nsend = naddr + (receive ? 0 : ndata);

    for (unsigned int i = 0; i < nsend; i++) {
        const uint8_t b = ati_i2c_pop(i2c);
        int           ack;

        if (!i && start) {
            if ((i2c->slave != (b >> 1)) || (i2c->held_on != bus))
                ati_i2c_release(i2c);
            ack = i2c_start(bus, b >> 1, b & 1);
            if (ack) {
                i2c->slave   = b >> 1;
                i2c->held_on = bus;
            }
        } else
            ack = i2c->held_on && i2c_write(i2c->held_on, i2c->slave, b);
        if (!ack) {
            ati_i2c_release(i2c);
            return 0;
        }
    }
    if (receive)
        for (unsigned int i = 0; i < ndata; i++)
            ati_i2c_push(i2c, i2c->held_on ? i2c_read(i2c->held_on, i2c->slave) : 0xff);
    if (stop)
        ati_i2c_release(i2c);
    return 1;
}
