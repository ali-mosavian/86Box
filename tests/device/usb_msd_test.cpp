/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the Bulk-Only Transport of the USB mass-storage
 *          devices (usb_msd.c) on a fake unit: which stages tell the port
 *          lights of a read or a write of the medium.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

extern "C" {
#include <86box/usb_dev.h>
#include <86box/usb_msd.h>
}

namespace {

/* What the transport told the port lights, call by call */
struct Medium {
    const usb_dev_t *dev;
    int              write;
};
std::vector<Medium> told;

/* A unit that answers every command with the direction and length set */
struct Unit {
    uint8_t  data[512] {};
    int      dir = 0;
    uint32_t len = 0;
};

int
lunPresent(void *, int lun)
{
    return lun == 0;
}

int
command(void *priv, int, uint8_t *, int *dir, uint32_t *len, uint8_t **buf)
{
    auto *unit = static_cast<Unit *>(priv);
    *dir       = unit->dir;
    *len       = unit->len;
    *buf       = unit->data;
    return 1;
}

int
complete(void *)
{
    return 1;
}

void
stop(void *)
{
}

const usb_msd_target_ops_t unitOps { lunPresent, command, complete, stop };

void
putLe32(uint8_t *p, uint32_t v)
{
    for (int i = 0; i < 4; i++)
        p[i] = uint8_t(v >> (8 * i));
}

class UsbMsd : public ::testing::Test {
protected:
    void SetUp() override
    {
        told.clear();
        usb_msd_bot_init(&bot, &unitOps, &unit);
    }

    /* A CBW for a READ(10) with data in, or a WRITE(10) with data out */
    int cbw(bool in, uint32_t length)
    {
        uint8_t block[31] {};
        putLe32(block, 0x43425355);
        putLe32(block + 4, 7);
        putLe32(block + 8, length);
        block[12] = in ? 0x80 : 0x00;
        block[14] = 10;
        block[15] = in ? 0x28 : 0x2a;
        return out(block, sizeof(block));
    }

    int in(uint8_t *buf, int max) { return bot.usb.ops->data_in(&bot.usb, 1, buf, max); }
    int out(const uint8_t *buf, int len) { return bot.usb.ops->data_out(&bot.usb, 2, buf, len); }

    Unit          unit;
    usb_msd_bot_t bot {};
};

}

/* Stands in for usb.c's */
extern "C" void
usb_activity_medium(const usb_dev_t *dev, int write)
{
    told.push_back({ dev, write });
}

TEST_F(UsbMsd, DataFromTheUnitIsARead)
{
    uint8_t packet[64];
    unit.dir = 1;
    unit.len = 128;
    ASSERT_EQ(cbw(true, 128), 0);
    EXPECT_TRUE(told.empty());

    EXPECT_EQ(in(packet, 64), 64);
    ASSERT_EQ(told.size(), 1u);
    EXPECT_EQ(told[0].dev, &bot.usb);
    EXPECT_EQ(told[0].write, 0);
    EXPECT_EQ(in(packet, 64), 64);
    EXPECT_EQ(told.size(), 2u);

    /* The CSW is no read */
    told.clear();
    EXPECT_EQ(in(packet, 64), 13);
    EXPECT_TRUE(told.empty());
}

TEST_F(UsbMsd, DataToTheUnitIsAWrite)
{
    const uint8_t packet[64] {};
    unit.dir = -1;
    unit.len = 128;
    ASSERT_EQ(cbw(false, 128), 0);
    EXPECT_TRUE(told.empty());

    EXPECT_EQ(out(packet, 64), 0);
    ASSERT_EQ(told.size(), 1u);
    EXPECT_EQ(told[0].dev, &bot.usb);
    EXPECT_EQ(told[0].write, 1);
    EXPECT_EQ(out(packet, 64), 0);
    EXPECT_EQ(told.size(), 2u);

    told.clear();
    uint8_t status[64];
    EXPECT_EQ(in(status, 64), 13);
    EXPECT_TRUE(told.empty());
}

/* Data the host sends that the unit does not take writes nothing */
TEST_F(UsbMsd, DataTheUnitLeavesIsNoWrite)
{
    const uint8_t packet[64] {};
    ASSERT_EQ(cbw(false, 64), 0);
    EXPECT_EQ(out(packet, 64), 0);
    EXPECT_TRUE(told.empty());
}
