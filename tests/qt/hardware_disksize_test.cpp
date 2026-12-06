/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the size a new hard disk starts at: 2 GB where the bus
 *          takes it, and a drive type every controller takes on the old
 *          buses.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_hardware_disksize.hpp"

#include <gtest/gtest.h>

extern "C" {
#include <86box/86box.h>
#include <86box/hdd.h>
}

using hardware::newDiskStart;

namespace {

uint64_t
bytesOf(const hardware::DiskStart &start, uint64_t sector = 512)
{
    return uint64_t(start.cylinders) * start.heads * start.sectors * sector;
}

}

TEST(NewDiskSize, TwoGigabytesOnTheBusesThatTakeIt)
{
    for (const int bus : { HDD_BUS_IDE, HDD_BUS_ATAPI, HDD_BUS_SCSI, HDD_BUS_ESDI }) {
        const hardware::DiskStart start = newDiskStart(bus);
        EXPECT_EQ(start.megabytes, 2048) << bus;
        /* What a typed 2048 gives, so DOS and Windows 9x take it whole */
        EXPECT_EQ(start.cylinders, 4161u) << bus;
        EXPECT_EQ(start.heads, 16u) << bus;
        EXPECT_EQ(start.sectors, 63u) << bus;
        EXPECT_LE(bytesOf(start), uint64_t(2048) << 20) << bus;
    }
}

TEST(NewDiskSize, ADriveTypeEveryControllerTakesOnMfmAndXta)
{
    /* IBM type 2, which the Xebec, the AT BIOS and the PS/1 all know */
    for (const int bus : { HDD_BUS_MFM, HDD_BUS_XTA }) {
        const hardware::DiskStart start = newDiskStart(bus);
        EXPECT_EQ(start.cylinders, 615u) << bus;
        EXPECT_EQ(start.heads, 4u) << bus;
        EXPECT_EQ(start.sectors, 17u) << bus;
        EXPECT_EQ(start.megabytes, 0) << bus;
    }
}

TEST(NewDiskSize, TheLargestCleanSizeOnSasi)
{
    const hardware::DiskStart start = newDiskStart(HDD_BUS_SASI);
    EXPECT_EQ(start.cylinders, 615u);
    EXPECT_EQ(start.heads, 8u);
    EXPECT_EQ(start.sectors, 33u);
    EXPECT_EQ(start.megabytes, 0);
}
