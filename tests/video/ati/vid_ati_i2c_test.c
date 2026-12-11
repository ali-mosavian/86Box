/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The I2C engine the Rage Pro and the Rage 128 share
 *          (vid_ati_i2c.c), on 86Box I2C buses with a register-file
 *          slave: its buffer, writes and reads, repeated starts, a slave
 *          that does not answer, a start that names another slave, and
 *          the bus a slave is held on.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <86box/i2c.h>
#include "../../../src/video/ati/vid_ati.h"

static unsigned failures;

#define CHECK(c)                                       \
    do {                                               \
        if (!(c)) {                                    \
            fprintf(stderr, "%d: %s\n", __LINE__, #c); \
            failures++;                                \
        }                                              \
    } while (0)

/* A slave of 16 registers: a write's first byte sets the register, the
   rest store from it; reads read from it. */
typedef struct slave_t {
    uint8_t regs[16];
    uint8_t at;
    int     first;  /* the next written byte is a register number */
    int     read;   /* the last start's read bit */
    int     refuse; /* writes are not acknowledged */
    int     starts; /* the starts it heard */
    int     stops;  /* and the stops */
} slave_t;

static uint8_t
slave_start(void *bus, uint8_t addr, uint8_t read, void *priv)
{
    slave_t *s = (slave_t *) priv;

    (void) bus;
    (void) addr;
    s->first = !read;
    s->read  = read;
    s->starts++;
    return 1;
}

static uint8_t
slave_read(void *bus, uint8_t addr, void *priv)
{
    slave_t *s = (slave_t *) priv;

    (void) bus;
    (void) addr;
    return s->regs[s->at++ & 15];
}

static uint8_t
slave_write(void *bus, uint8_t addr, uint8_t data, void *priv)
{
    slave_t *s = (slave_t *) priv;

    (void) bus;
    (void) addr;
    if (s->refuse)
        return 0;
    if (s->first)
        s->at = data;
    else
        s->regs[s->at++ & 15] = data;
    s->first = 0;
    return 1;
}

static void
slave_stop(void *bus, uint8_t addr, void *priv)
{
    slave_t *s = (slave_t *) priv;

    (void) bus;
    (void) addr;
    s->stops++;
}

static void   *bus;
static void   *other_bus;
static slave_t a, b, c; /* at 50h and 51h on bus, at 50h on other_bus */

static void
push(ati_i2c_t *e, const uint8_t *bytes, int n)
{
    for (int i = 0; i < n; i++)
        ati_i2c_push(e, bytes[i]);
}

static void
buffer_tests(void)
{
    ati_i2c_t e;

    memset(&e, 0, sizeof(e));
    for (int i = 0; i < 20; i++)
        ati_i2c_push(&e, (uint8_t) i);
    CHECK(e.wptr == 4);
    for (int i = 0; i < 16; i++)
        CHECK(ati_i2c_pop(&e) == (uint8_t) ((i < 4) ? (16 + i) : i));
    CHECK(e.rptr == 0);
    ati_i2c_reset(&e);
    CHECK(!e.rptr && !e.wptr && !e.buf[3] && !e.held_on);
}

static void
transfer_tests(void)
{
    static const uint8_t write_regs[] = { 0xa0, 0x02, 0x11, 0x22, 0x33 };
    static const uint8_t set_reg[]    = { 0xa0, 0x03 };
    static const uint8_t read_addr[]  = { 0xa1 };
    ati_i2c_t            e;

    /* A write: the address byte, then the register and the data. */
    memset(&e, 0, sizeof(e));
    push(&e, write_regs, 5);
    CHECK(ati_i2c_transfer(&e, bus, 1, 1, 0, 1, 4));
    CHECK(a.regs[2] == 0x11 && a.regs[3] == 0x22 && a.regs[4] == 0x33);
    CHECK((a.starts == 1) && (a.stops == 1) && !e.held_on);

    /* A register's read: its number written without a stop, then a
       repeated start reading two bytes, which go in behind the address
       byte, where the next reads find them. */
    ati_i2c_reset(&e);
    push(&e, set_reg, 2);
    CHECK(ati_i2c_transfer(&e, bus, 1, 0, 0, 1, 1));
    CHECK((e.held_on == bus) && (e.slave == 0x50) && (a.stops == 1));
    push(&e, read_addr, 1);
    CHECK(ati_i2c_transfer(&e, bus, 1, 1, 1, 1, 2));
    CHECK((a.starts == 3) && a.read && (a.stops == 1 + 1) && !e.held_on);
    CHECK((ati_i2c_pop(&e) == 0x22) && (ati_i2c_pop(&e) == 0x33));

    /* Without a start, the bytes go on to the slave held. */
    ati_i2c_reset(&e);
    push(&e, set_reg, 2);
    CHECK(ati_i2c_transfer(&e, bus, 1, 0, 0, 1, 1));
    ati_i2c_push(&e, 0x0f);
    CHECK(ati_i2c_transfer(&e, bus, 0, 0, 0, 0, 1));
    CHECK(a.regs[3] == 0x0f && (e.held_on == bus));
    ati_i2c_push(&e, 0x44);
    CHECK(ati_i2c_transfer(&e, bus, 0, 1, 0, 0, 1));
    CHECK(a.regs[4] == 0x44 && !e.held_on);

    /* A start naming another slave stops the one held; a repeated start to
       the one held does not. */
    ati_i2c_reset(&e);
    a.stops = 0;
    ati_i2c_push(&e, 0xa0);
    CHECK(ati_i2c_transfer(&e, bus, 1, 0, 0, 1, 0));
    ati_i2c_push(&e, 0xa2);
    CHECK(ati_i2c_transfer(&e, bus, 1, 0, 0, 1, 0));
    CHECK((a.stops == 1) && (e.slave == 0x51) && (b.starts == 1));
    ati_i2c_push(&e, 0xa2);
    CHECK(ati_i2c_transfer(&e, bus, 1, 0, 0, 1, 0));
    CHECK(!b.stops && (b.starts == 2));

    /* So does a start to the address held on another bus. */
    ati_i2c_push(&e, 0xa0);
    CHECK(ati_i2c_transfer(&e, bus, 1, 0, 0, 1, 0));
    CHECK(b.stops == 1);
    a.stops = 0;
    ati_i2c_push(&e, 0xa0);
    CHECK(ati_i2c_transfer(&e, other_bus, 1, 0, 0, 1, 0));
    CHECK((a.stops == 1) && (c.starts == 1) && (e.held_on == other_bus) && (e.slave == 0x50));
    ati_i2c_release(&e);
    CHECK((c.stops == 1) && !e.held_on);

    /* A reset stops the slave held. */
    ati_i2c_push(&e, 0xa0);
    CHECK(ati_i2c_transfer(&e, other_bus, 1, 0, 0, 1, 0));
    ati_i2c_reset(&e);
    CHECK((c.stops == 2) && !e.held_on);
}

static void
no_answer_tests(void)
{
    static const uint8_t nobody[] = { 0x70, 0x01 };
    ati_i2c_t            e;

    /* An address nobody answers ends the transfer; the byte after it is
       not sent, and a stop asked for goes to nobody. */
    memset(&e, 0, sizeof(e));
    push(&e, nobody, 2);
    CHECK(!ati_i2c_transfer(&e, bus, 1, 1, 0, 1, 1));
    CHECK(!e.held_on && (e.rptr == 1));

    /* So does a byte with no slave held, though one was before; a
       receive with none reads FFh. */
    ati_i2c_reset(&e);
    push(&e, (const uint8_t[]) { 0xa0, 0x07 }, 2);
    CHECK(ati_i2c_transfer(&e, bus, 1, 1, 0, 1, 1));
    ati_i2c_push(&e, 0x12);
    CHECK(!ati_i2c_transfer(&e, bus, 0, 0, 0, 0, 1));
    CHECK(a.regs[7] != 0x12);
    ati_i2c_reset(&e);
    CHECK(ati_i2c_transfer(&e, bus, 0, 0, 1, 0, 2));
    CHECK((ati_i2c_pop(&e) == 0xff) && (ati_i2c_pop(&e) == 0xff));

    /* A byte the slave held refuses ends the transfer and releases it. */
    ati_i2c_reset(&e);
    a.stops = 0;
    ati_i2c_push(&e, 0xa0);
    CHECK(ati_i2c_transfer(&e, bus, 1, 0, 0, 1, 0));
    a.refuse = 1;
    ati_i2c_push(&e, 0x01);
    CHECK(!ati_i2c_transfer(&e, bus, 0, 0, 0, 0, 1));
    CHECK((a.stops == 1) && !e.held_on);
    a.refuse = 0;

    /* Nothing to send is done. */
    ati_i2c_reset(&e);
    CHECK(ati_i2c_transfer(&e, bus, 1, 1, 0, 0, 0));
}

int
main(void)
{
    bus       = i2c_addbus("test");
    other_bus = i2c_addbus("other");
    i2c_sethandler(bus, 0x50, 1, slave_start, slave_read, slave_write, slave_stop, &a);
    i2c_sethandler(bus, 0x51, 1, slave_start, slave_read, slave_write, slave_stop, &b);
    i2c_sethandler(other_bus, 0x50, 1, slave_start, slave_read, slave_write, slave_stop, &c);
    buffer_tests();
    transfer_tests();
    no_answer_tests();
    printf("ATI I2C engine: %u failures\n", failures);
    return failures != 0;
}
