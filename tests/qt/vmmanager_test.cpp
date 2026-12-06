/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the VM manager's parts that need no emulator.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "qt_vmmanager_drives.hpp"
#include "qt_vmmanager_parts.hpp"

#include <QFile>
#include <QTemporaryDir>

namespace {

using MachineDrives::Config;

QStringList
names(const QList<MachineDrives::Drive> &drives)
{
    QStringList list;
    for (const auto &drive : drives)
        list << drive.name;
    return list;
}

}

/* Drives come in a fixed order of kinds, those set to no bus or no type are
   left out, and floppy drives the configuration does not name are there by
   default, as the emulator has them */
TEST(MachineDrives, ReadsTheDrivesTheMachineHas)
{
    const Config config {
        { "Hard disks",               { { "hdd_01_parameters", "63, 16, 16383, 0, ide" }, { "hdd_01_fn", "c.img" }, { "hdd_02_parameters", "63, 16, 1024, 0, none" } } },
        { "Floppy and CD-ROM drives", { { "cdrom_01_parameters", "0, atapi" }, { "cdrom_01_image_path", "/discs/setup.iso" }, { "fdd_02_type", "none" } }              },
        { "Other removable devices",  { { "mo_01_parameters", "0, none" } }                                                                                            },
    };

    const auto drives = MachineDrives::read(config, QDir(QStringLiteral("/machines/one")));
    ASSERT_EQ(drives.size(), 3);
    EXPECT_EQ(names(drives), QStringList({ "Hard disk", "CD-ROM", "Floppy" }));

    EXPECT_EQ(drives[0].kind, QStringLiteral("hdd"));
    EXPECT_EQ(drives[0].image, QStringLiteral("c.img"));
    EXPECT_EQ(drives[0].path, QStringLiteral("/machines/one/c.img"));
    EXPECT_EQ(drives[0].capacity, Q_INT64_C(63) * 16 * 16383 * 512);

    EXPECT_EQ(drives[1].kind, QStringLiteral("cd"));
    EXPECT_EQ(drives[1].path, QStringLiteral("/discs/setup.iso"));
    EXPECT_EQ(drives[1].capacity, 0);

    EXPECT_EQ(drives[2].kind, QStringLiteral("floppy"));
    EXPECT_TRUE(drives[2].image.isEmpty());
    EXPECT_TRUE(drives[2].path.isEmpty());
}

/* The second drive of a kind and later ones are numbered */
TEST(MachineDrives, NumbersMoreDrivesOfAKind)
{
    const Config config {
        { "Hard disks",               { { "hdd_01_parameters", "17, 4, 615, 0, ide" }, { "hdd_03_parameters", "17, 4, 615, 0, scsi" } } },
        { "Floppy and CD-ROM drives", {}                                                                                                },
    };

    EXPECT_EQ(names(MachineDrives::read(config, QDir())), QStringList({ "Hard disk", "Hard disk 2", "Floppy", "Floppy 2" }));
}

/* A drive misses its image when it names one that is not there; an empty
   drive misses nothing */
TEST(MachineDrives, FindsTheImagesThatAreGone)
{
    QTemporaryDir folder;
    ASSERT_TRUE(folder.isValid());
    QFile disk(folder.filePath(QStringLiteral("c.img")));
    ASSERT_TRUE(disk.open(QIODevice::WriteOnly));

    const Config config {
        { "Hard disks", { { "hdd_01_parameters", "17, 4, 615, 0, ide" }, { "hdd_01_fn", "c.img" }, { "hdd_02_parameters", "17, 4, 615, 0, ide" }, { "hdd_02_fn", "d.img" } } },
    };

    const auto missing = MachineDrives::missingImages(MachineDrives::read(config, QDir(folder.path())));
    ASSERT_EQ(missing.size(), 1);
    EXPECT_EQ(missing[0].image, QStringLiteral("d.img"));
}

/* A tag the emulator puts before a name, its bus or chipset, becomes the
   detail, given once however many items carry it */
TEST(MachineParts, TagsBecomeTheDetail)
{
    const auto board = MachineParts::tagged(QStringLiteral("Board"), { QStringLiteral("[i440BX] AOpen AX6BC") });
    EXPECT_EQ(board.name, QStringLiteral("Board"));
    EXPECT_EQ(board.value, QStringLiteral("AOpen AX6BC"));
    EXPECT_EQ(board.detail, QStringLiteral("i440BX"));

    const auto graphics = MachineParts::tagged(QStringLiteral("Graphics"),
                                               { QStringLiteral("[PCI] Cirrus Logic GD5446"), QStringLiteral("[PCI] 3dfx Voodoo Graphics"),
                                                 QStringLiteral("IBM 8514/A Graphics") });
    EXPECT_EQ(graphics.value, QStringLiteral("Cirrus Logic GD5446, 3dfx Voodoo Graphics, IBM 8514/A Graphics"));
    EXPECT_EQ(graphics.detail, QStringLiteral("PCI"));

    const auto none = MachineParts::tagged(QStringLiteral("Sound"), { QStringLiteral("None") });
    EXPECT_EQ(none.value, QStringLiteral("None"));
    EXPECT_TRUE(none.detail.isEmpty());
}

/* A CPU table entry's name starts with its speed */
TEST(MachineParts, SpeedComesFromTheCpuName)
{
    EXPECT_EQ(MachineParts::speed(QStringLiteral("450")), QStringLiteral("450"));
    EXPECT_EQ(MachineParts::speed(QStringLiteral("66 (P54C)")), QStringLiteral("66"));
    EXPECT_EQ(MachineParts::speed(QStringLiteral("33/66")), QStringLiteral("33"));
    EXPECT_EQ(MachineParts::speed(QStringLiteral("4.77")), QStringLiteral("4.77"));
}
