/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The Rage Pro's I2C engine through its registers, I2C_CNTL_0
 *          (3Ch) and I2C_CNTL_1 (BCh), on 86Box I2C buses: the TV encoder
 *          probe of ATI's Windows 9x driver, a register read with a
 *          repeated start, the status bits, SEL's bus, GO alone and
 *          ABORT.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "../../../src/video/ati/vid_ati_mach64_i2c.c"

static unsigned failures;

#define CHECK(c)                                       \
    do {                                               \
        if (!(c)) {                                    \
            fprintf(stderr, "%d: %s\n", __LINE__, #c); \
            failures++;                                \
        }                                              \
    } while (0)

/* The card's buses are i2c_gpio objects; here they are the buses. */
void *
i2c_gpio_get_bus(void *i2c)
{
    return i2c;
}

/* A slave of 16 registers: a write's first byte sets the register, the
   rest store from it; reads read from it. */
typedef struct slave_t {
    uint8_t regs[16];
    uint8_t at;
    int     first;
    int     starts;
    int     stops;
} slave_t;

static uint8_t
slave_start(void *bus, uint8_t addr, uint8_t read, void *priv)
{
    slave_t *s = (slave_t *) priv;

    (void) bus;
    (void) addr;
    s->first = !read;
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

static mach64_t m;
static slave_t  encoder; /* at 38h on the TV-out's bus */
static slave_t  monitor; /* at 50h on the DDC bus */

static uint8_t
status(void)
{
    return mach64_ragepro_i2c_readb(&m, 0x3c) & I2C_STAT;
}

/* DATA_COUNT and ADDR_COUNT, keeping SEL. */
static void
counts(int data, int addr)
{
    mach64_ragepro_i2c_writeb(&m, 0xbd, (uint8_t) data);
    mach64_ragepro_i2c_writeb(&m, 0xbe, (uint8_t) ((mach64_ragepro_i2c_readb(&m, 0xbe) & 0xf8) | addr));
}

static void
fifo(const uint8_t *bytes, int n)
{
    mach64_ragepro_i2c_writeb(&m, 0x3c, I2C_HPTR_RST | 0x10);
    for (int i = 0; i < n; i++)
        mach64_ragepro_i2c_writeb(&m, 0xbc, bytes[i]);
}

static void
sel(int tv)
{
    mach64_ragepro_i2c_writeb(&m, 0xbe, (uint8_t) ((mach64_ragepro_i2c_readb(&m, 0xbe) & ~(I2C_SEL >> 16)) | (tv ? (I2C_SEL >> 16) : 0)));
}

/* macxw4.vxd 5.30's probe: bit 4, HPTR_RST, 71h pushed, DATA_COUNT 1 and
   ADDR_COUNT 0, START alone; then the status nibble. */
static void
probe_tests(void)
{
    static const uint8_t probe[] = { 0x71 };

    sel(1);
    fifo(probe, 1);
    counts(1, 0);
    mach64_ragepro_i2c_writeb(&m, 0x3d, I2C_START >> 8);
    CHECK(status() == I2C_DONE && (encoder.starts == 1) && !encoder.stops);

    /* The status bits clear where a 1 is written. */
    mach64_ragepro_i2c_writeb(&m, 0x3c, I2C_DONE | 0x10);
    CHECK(!status());

    /* ABORT stops the encoder the probe left addressed. */
    mach64_ragepro_i2c_writeb(&m, 0x3d, I2C_ABORT >> 8);
    CHECK(encoder.stops == 1 && !(mach64_ragepro_i2c_readb(&m, 0x3d) & (I2C_ABORT >> 8)));

    /* On the DDC bus nobody is at 38h. */
    sel(0);
    fifo(probe, 1);
    mach64_ragepro_i2c_writeb(&m, 0x3d, (I2C_START | I2C_STOP) >> 8);
    CHECK(status() == I2C_NACK && (encoder.starts == 1));
}

/* A register of the monitor's: its number written, then a repeated start
   reading two bytes, read from the FIFO in order. */
static void
read_tests(void)
{
    static const uint8_t set_reg[] = { 0xa0, 0x05 };
    static const uint8_t read[]    = { 0xa1 };

    monitor.regs[5] = 0x5a;
    monitor.regs[6] = 0xa5;
    sel(0);
    fifo(set_reg, 2);
    counts(1, 1);
    mach64_ragepro_i2c_writeb(&m, 0x3d, I2C_START >> 8);
    CHECK(status() == I2C_DONE && (monitor.at == 5));
    fifo(read, 1);
    counts(2, 1);
    mach64_ragepro_i2c_writeb(&m, 0x3d, (I2C_START | I2C_RECEIVE | I2C_STOP) >> 8);
    CHECK(status() == I2C_DONE && (monitor.starts == 2) && (monitor.stops == 1));
    CHECK(mach64_ragepro_i2c_readb(&m, 0xbc) == 0x5a && mach64_ragepro_i2c_readb(&m, 0xbc) == 0xa5);

    /* GO alone goes on with the slave addressed last; a control byte
       without START, STOP, GO or RECEIVE runs nothing. */
    fifo(set_reg, 2);
    counts(1, 1);
    mach64_ragepro_i2c_writeb(&m, 0x3d, I2C_START >> 8);
    mach64_ragepro_i2c_writeb(&m, 0x3c, I2C_DONE | 0x10);
    mach64_ragepro_i2c_writeb(&m, 0xbc, 0x77);
    counts(1, 0);
    mach64_ragepro_i2c_writeb(&m, 0x3d, 0);
    CHECK(!status() && (monitor.regs[5] == 0x5a));
    mach64_ragepro_i2c_writeb(&m, 0x3d, (I2C_GO | I2C_STOP) >> 8);
    CHECK(status() == I2C_DONE && (monitor.regs[5] == 0x77) && (monitor.stops == 2));
    CHECK(!(mach64_ragepro_i2c_readb(&m, 0x3d) & (I2C_GO >> 8)));
}

int
main(void)
{
    m.i2c    = i2c_addbus("ddc");
    m.i2c_tv = i2c_addbus("tv");
    i2c_sethandler(m.i2c_tv, 0x38, 1, slave_start, slave_read, slave_write, slave_stop, &encoder);
    i2c_sethandler(m.i2c, 0x50, 1, slave_start, slave_read, slave_write, slave_stop, &monitor);
    probe_tests();
    read_tests();
    printf("Mach64 Rage Pro I2C: %u failures\n", failures);
    return failures != 0;
}
