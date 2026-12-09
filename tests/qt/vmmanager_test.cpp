/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the VM manager's parts that need no emulator: parts,
 *          drives, folder names and ROM folders.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "qstring_print.hpp"
#include "qt_vmmanager_drives.hpp"
#include "qt_vmmanager_folders.hpp"
#include "qt_vmmanager_parts.hpp"
#include "qt_romfolder.hpp"

#include <QFile>
#include <QTemporaryDir>

namespace {

using MachineDrives::Config;

/* Writes a file, making the folders on its path */
void
put(const QDir &folder, const QString &name, const QByteArray &data)
{
    folder.mkpath(QFileInfo(name).path());
    QFile file(folder.filePath(name));
    file.open(QIODevice::WriteOnly);
    file.write(data);
}

QByteArray
read(const QDir &folder, const QString &name)
{
    QFile file(folder.filePath(name));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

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
    EXPECT_EQ(drives[0].geometry.sectors, 63);
    EXPECT_EQ(drives[0].geometry.heads, 16);
    EXPECT_EQ(drives[0].geometry.cylinders, 16383);
    EXPECT_EQ(drives[0].capacity, Q_INT64_C(63) * 16 * 16383 * 512);

    EXPECT_EQ(drives[1].kind, QStringLiteral("cd"));
    EXPECT_EQ(drives[1].path, QStringLiteral("/discs/setup.iso"));
    EXPECT_EQ(drives[1].capacity, 0);

    EXPECT_EQ(drives[2].kind, QStringLiteral("floppy"));
    EXPECT_TRUE(drives[2].image.isEmpty());
    EXPECT_TRUE(drives[2].path.isEmpty());
}

/* An install disc goes in the first CD-ROM drive, a floppy image in the
   first floppy drive; a machine without such a drive takes none */
TEST(MachineDrives, PutsAnInstallImageInTheDriveThatTakesIt)
{
    const QString config = QStringLiteral("[Machine]\nmachine = ax6bc\n\n[Floppy and CD-ROM drives]\nfdd_01_type = 35_2hd\n"
                                          "fdd_02_type = none\ncdrom_01_parameters = 1, atapi\n\n[Sound]\nsndcard = sb16\n");

    const QString withDisc = MachineDrives::withImage(config, QStringLiteral("/discs/Win98 SE.iso"));
    const auto    cd       = MachineDrives::read(MachineDrives::parse(withDisc), QDir());
    ASSERT_EQ(names(cd), QStringList({ "CD-ROM", "Floppy" }));
    EXPECT_EQ(cd[0].image, QStringLiteral("/discs/Win98 SE.iso"));
    EXPECT_TRUE(cd[1].image.isEmpty());
    EXPECT_TRUE(withDisc.contains(QStringLiteral("sndcard = sb16")));

    const auto floppy = MachineDrives::read(MachineDrives::parse(MachineDrives::withImage(config, QStringLiteral("/disks/boot.img"))), QDir());
    EXPECT_TRUE(floppy[0].image.isEmpty());
    EXPECT_EQ(floppy[1].image, QStringLiteral("/disks/boot.img"));

    const QString noCd = QStringLiteral("[Floppy and CD-ROM drives]\nfdd_01_type = 35_2hd\n");
    EXPECT_TRUE(MachineDrives::withImage(noCd, QStringLiteral("/discs/setup.iso")).isEmpty());
}

/* Each drive has the id a running machine's strip gives it, and an image
   goes in the drive with that id */
/* A hard disk image by its kind; a raw image only when it is larger than
   any floppy, as one dropped on the Library's Drives is told apart */
TEST(MachineDrives, TellsAHardDiskImageByItsKindAndSize)
{
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const auto make = [&dir](const char *name, qint64 bytes) {
        QFile file(dir.filePath(QString::fromLatin1(name)));
        EXPECT_TRUE(file.open(QIODevice::WriteOnly));
        file.resize(bytes);
        return file.fileName();
    };
    for (const char *name : { "games.vhd", "pc98.HDI", "pc98.hdx", "old.nhd", "c.hdd" })
        EXPECT_TRUE(MachineDrives::isHardDiskImage(make(name, 1024))) << name;
    EXPECT_TRUE(MachineDrives::isHardDiskImage(make("raw.img", 64 * 1024 * 1024)));
    for (const char *name : { "boot.img", "setup.iso", "disk1.ima", "notes.txt" })
        EXPECT_FALSE(MachineDrives::isHardDiskImage(make(name, 1474560))) << name;
}

TEST(MachineDrives, AnImageGoesInTheDriveNamedByItsId)
{
    const QString config = QStringLiteral("[Floppy and CD-ROM drives]\nfdd_01_type = 35_2hd\nfdd_02_type = 35_2hd\n"
                                          "cdrom_01_parameters = 1, atapi\n");
    QStringList   ids;
    for (const auto &drive : MachineDrives::read(MachineDrives::parse(config), QDir()))
        ids << drive.id;
    EXPECT_EQ(ids, QStringList({ "cd:0", "floppy:0", "floppy:1" }));

    const auto second = MachineDrives::read(MachineDrives::parse(MachineDrives::withImage(config, QStringLiteral("/disks/b.img"), QStringLiteral("floppy:1"))), QDir());
    EXPECT_TRUE(second[1].image.isEmpty());
    EXPECT_EQ(second[2].image, QStringLiteral("/disks/b.img"));
    EXPECT_TRUE(MachineDrives::withImage(config, QStringLiteral("/disks/b.img"), QStringLiteral("floppy:5")).isEmpty());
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

/* The hard disks hold what their shapes say, together; other drives add
   nothing */
TEST(MachineDrives, AddsUpTheHardDisks)
{
    const Config config {
        { "Hard disks",               { { "hdd_01_parameters", "17, 4, 615, 0, ide" }, { "hdd_02_parameters", "63, 16, 1015, 0, ide" } } },
        { "Floppy and CD-ROM drives", { { "fdd_01_type", "35_2hd" }, { "cdrom_01_parameters", "1, atapi" } }                             },
    };

    EXPECT_EQ(MachineDrives::hardDiskBytes(MachineDrives::read(config, QDir())), (17LL * 4 * 615 + 63LL * 16 * 1015) * 512);
    EXPECT_EQ(MachineDrives::hardDiskBytes({}), 0);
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

/* A bus tag reads in the Hardware page's words */
TEST(MachineParts, BusTagsReadInWords)
{
    const auto sound = MachineParts::tagged(QStringLiteral("Sound"),
                                            { QStringLiteral("[ISA16] Sound Blaster 16 PnP"), QStringLiteral("[VLB] Some card") });
    EXPECT_EQ(sound.value, QStringLiteral("Sound Blaster 16 PnP, Some card"));
    EXPECT_EQ(sound.detail, QStringLiteral("16-bit ISA, VESA local bus"));
}

/* A machine's folder is named after the name it shows, without what a folder
   name cannot hold, and numbered when that is taken */
TEST(MachineFolders, NamesTheFolderAfterTheMachine)
{
    const QStringList taken { QStringLiteral("Windows 98"), QStringLiteral("Windows 98 2") };
    const auto        free = [&taken](const QString &wanted) {
        return MachineFolders::freeName(wanted, [&taken](const QString &name) { return taken.contains(name); });
    };

    EXPECT_EQ(free(QStringLiteral("DOS games")), QStringLiteral("DOS games"));
    EXPECT_EQ(free(QStringLiteral("Windows 98")), QStringLiteral("Windows 98 3"));
    EXPECT_EQ(free(QStringLiteral("DOS/Windows 3.1")), QStringLiteral("DOS-Windows 3.1"));
    EXPECT_EQ(free(QStringLiteral("  Up to 3.1...  ")), QStringLiteral("Up to 3.1"));
    EXPECT_EQ(free(QStringLiteral("..")), QStringLiteral("Machine"));
    EXPECT_EQ(free(QString()), QStringLiteral("Machine"));
}

/* Wiping the NVRAM deletes the nvr folder and nothing else of the machine */
TEST(MachineFolders, WipingTheNvramLeavesTheRest)
{
    QTemporaryDir machine;
    ASSERT_TRUE(machine.isValid());
    const QDir folder(machine.path());
    ASSERT_TRUE(folder.mkpath(QStringLiteral("nvr/sub")));
    for (const char *name : { "86box.cfg", "nvr/ibmat.nvr", "nvr/sub/flash.bin" }) {
        QFile file(folder.filePath(QLatin1String(name)));
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    }

    EXPECT_TRUE(MachineFolders::wipeNvram(machine.path()));
    EXPECT_FALSE(folder.exists(QStringLiteral("nvr")));
    EXPECT_TRUE(folder.exists(QStringLiteral("86box.cfg")));
    /* With no NVRAM there is nothing to wipe */
    EXPECT_TRUE(MachineFolders::wipeNvram(machine.path()));
}

/* A CPU table entry's name starts with its speed */
TEST(MachineParts, SpeedComesFromTheCpuName)
{
    EXPECT_EQ(MachineParts::speed(QStringLiteral("450")), QStringLiteral("450"));
    EXPECT_EQ(MachineParts::speed(QStringLiteral("66 (P54C)")), QStringLiteral("66"));
    EXPECT_EQ(MachineParts::speed(QStringLiteral("33/66")), QStringLiteral("33"));
    EXPECT_EQ(MachineParts::speed(QStringLiteral("4.77")), QStringLiteral("4.77"));
}

/* A part misses ROMs when a device its keys name is not found, said once
   however many of its devices miss theirs. "none", "internal" and keys
   not there name no device. */
TEST(MachineParts, FindsThePartsMissingRoms)
{
    const MachineParts::Config config {
        { "Machine", { { "machine", "board" } }                                                   },
        { "Video",   { { "gfxcard", "card-without-rom" }, { "gfxcard_2", "second-without-rom" } } },
        { "Sound",   { { "sndcard", "none" }, { "sndcard2", "sound-without-rom" } }               },
        { "Network", { { "net_01_card", "internal" } }                                            },
    };
    const auto                         found = [](const QByteArray &device) { return device == "board"; };
    const QList<MachineParts::RomSlot> romSlots {
        { QStringLiteral("Board"),    QStringLiteral("Machine"), { QStringLiteral("machine") },                                                         found },
        { QStringLiteral("Graphics"), QStringLiteral("Video"),   { QStringLiteral("gfxcard"), QStringLiteral("gfxcard_2") },                            found },
        { QStringLiteral("Sound"),    QStringLiteral("Sound"),   { QStringLiteral("sndcard"), QStringLiteral("sndcard2"), QStringLiteral("sndcard3") }, found },
        { QStringLiteral("Network"),  QStringLiteral("Network"), { QStringLiteral("net_01_card"), QStringLiteral("net_02_card") },                      found },
    };

    EXPECT_EQ(MachineParts::partsMissingRoms(config, romSlots), QStringList({ QStringLiteral("Graphics"), QStringLiteral("Sound") }));
}

/* A set is known by its machines folder, in the folder picked or in one
   folder down, such as an archive's top folder */
TEST(RomFolder, FindsTheSetInTheFolderOrOneInside)
{
    QTemporaryDir root;
    const QDir    top(root.path());
    put(top, QStringLiteral("own/machines/a.bin"), "a");
    put(top, QStringLiteral("parent/86Box-roms-v6.0/machines/a.bin"), "a");
    put(top, QStringLiteral("parent/other/b.bin"), "b");
    put(top, QStringLiteral("none/video/b.bin"), "b");

    EXPECT_EQ(RomFolder::setIn(top.filePath(QStringLiteral("own"))), top.filePath(QStringLiteral("own")));
    EXPECT_EQ(RomFolder::setIn(top.filePath(QStringLiteral("parent"))), top.filePath(QStringLiteral("parent/86Box-roms-v6.0")));
    EXPECT_EQ(RomFolder::setIn(top.filePath(QStringLiteral("none"))), QString());
}

/* Every file lands in the same place in the target, replacing what is
   there; copying leaves the source as it was, moving takes the files */
TEST(RomFolder, PutsEveryFileInPlace)
{
    for (const bool move : { false, true }) {
        QTemporaryDir root;
        const QDir    from(root.filePath(QStringLiteral("from")));
        const QDir    to(root.filePath(QStringLiteral("to")));
        put(from, QStringLiteral("machines/a.bin"), "new");
        put(from, QStringLiteral("video/deep/b.bin"), "b");
        put(to, QStringLiteral("machines/a.bin"), "old");
        put(to, QStringLiteral("mine.bin"), "kept");

        QList<QPair<int, int>> steps;
        QString                error;
        const auto             note = [&](int done, int total) {
            steps.append({ done, total });
            return true;
        };
        ASSERT_TRUE(RomFolder::install(from.path(), to.path(), move, note, &error)) << error.toStdString();

        EXPECT_EQ(read(to, QStringLiteral("machines/a.bin")), "new");
        EXPECT_EQ(read(to, QStringLiteral("video/deep/b.bin")), "b");
        EXPECT_EQ(read(to, QStringLiteral("mine.bin")), "kept");
        EXPECT_EQ(QFile::exists(from.filePath(QStringLiteral("machines/a.bin"))), !move);
        EXPECT_EQ(steps.last(), qMakePair(2, 2));
    }
}

TEST(RomFolder, StopsWhenAsked)
{
    QTemporaryDir root;
    const QDir    from(root.filePath(QStringLiteral("from")));
    put(from, QStringLiteral("machines/a.bin"), "a");

    QString error;
    EXPECT_FALSE(RomFolder::install(from.path(), root.filePath(QStringLiteral("to")), false, [](int, int) { return false; }, &error));
    EXPECT_FALSE(error.isEmpty());
}
