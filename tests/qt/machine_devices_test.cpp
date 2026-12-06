/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the running machine's devices that need no emulator:
 *          the used-lately lists, the blank images each format writes,
 *          the drive menus by kind and state, and lights from flags.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "qt_machine_devicemenus.hpp"
#include "qt_machine_disksets.hpp"
#include "qt_machine_history.hpp"
#include "qt_machine_images.hpp"
#include "qt_machine_lights.hpp"
#include "qt_machine_rate.hpp"
#include "qt_quick_devices.hpp"
#include "qt_quick_format.hpp"
#include "qstring_print.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtEndian>

extern "C" {
#include <86box/86box.h>
#include <86box/indicator.h>
#include <86box/scsi_device.h>
#include <86box/mo.h>
#include <86box/rdisk.h>
#include <86box/scsi_tape.h>
}

namespace {

/* Settings in memory, as the configuration keeps them */
struct Settings {
    QMap<QString, QString> values;
    DiskSets               sets { [this](const QString &key) { return values.value(key); },
                    [this](const QString &key, const QString &value) {
                        if (value.isEmpty())
                            values.remove(key);
                        else
                            values.insert(key, value);
                    } };
};

const QStringList setupDisks { "/m/Windows 3.1 setup/DISK1.IMG", "/m/Windows 3.1 setup/DISK2.IMG",
                               "/m/Windows 3.1 setup/DISK3.IMG" };

/* Ten slots in memory, as the configuration keeps them */
struct Slots {
    QString      slot[10];
    MediaHistory history { 10, [this](int i) { return slot[i]; },
                           [this](int i, const QString &image) { slot[i] = image; } };
};

QString
touch(const QTemporaryDir &dir, const QString &name)
{
    const QString path = dir.filePath(name);
    QFile         file(path);
    file.open(QIODevice::WriteOnly);
    return path;
}

QByteArray
contents(const QString &path)
{
    QFile file(path);
    file.open(QIODevice::ReadOnly);
    return file.readAll();
}

uint32_t
le32(const QByteArray &bytes, int at)
{
    return qFromLittleEndian<uint32_t>(bytes.constData() + at);
}

uint16_t
le16(const QByteArray &bytes, int at)
{
    return qFromLittleEndian<uint16_t>(bytes.constData() + at);
}

/* The ids of a menu's entries, kinds where an entry has none */
QStringList
ids(const QVariantList &menu)
{
    QStringList found;
    for (const QVariant &item : menu) {
        const QVariantMap entry = item.toMap();
        found.append(entry.value(QStringLiteral("id"), entry.value(QStringLiteral("kind"))).toString());
    }
    return found;
}

QVariantMap
entryOf(const QVariantList &menu, const QString &id)
{
    for (const QVariant &item : menu) {
        const QVariantMap entry = item.toMap();
        if (entry.value(QStringLiteral("id")) == id)
            return entry;
        const QVariantMap inner = entryOf(entry.value(QStringLiteral("entries")).toList(), id);
        if (!inner.isEmpty())
            return inner;
    }
    return {};
}

bool
enabled(const QVariantMap &entry)
{
    return entry.value(QStringLiteral("enabled"), true).toBool();
}

DeviceMenus::Drive
floppy()
{
    DeviceMenus::Drive drive;
    drive.insertText = QStringLiteral("Insert a disk image…");
    drive.iconName   = QStringLiteral("floppy");
    drive.features   = DeviceMenus::InsertProtected | DeviceMenus::NewImage | DeviceMenus::Folder | DeviceMenus::ProtectToggle
        | DeviceMenus::ExactCopy | DeviceMenus::History;
    return drive;
}

DeviceMenus::Drive
cdrom()
{
    DeviceMenus::Drive drive;
    drive.insertText = QStringLiteral("Insert a disc image…");
    drive.features   = DeviceMenus::HostDrive | DeviceMenus::BlankDisc | DeviceMenus::CdAudio | DeviceMenus::History;
    drive.hostText   = QStringLiteral("Use a drive of this computer");
    return drive;
}

} // namespace

TEST(MediaHistory, PutsTheNewestFirstOnce)
{
    QTemporaryDir dir;
    Slots         kept;
    const QString a = touch(dir, "a.img"), b = touch(dir, "b.img");

    kept.history.add(a);
    kept.history.add(b);
    kept.history.add(a);

    EXPECT_EQ(kept.history.images(), (QStringList { a, b }));
}

TEST(MediaHistory, KeepsAWriteProtectedFileOnce)
{
    QTemporaryDir dir;
    Slots         kept;
    const QString a = touch(dir, "a.img");

    kept.history.add(a);
    kept.history.add(QStringLiteral("wp://") + a);

    EXPECT_EQ(kept.history.images(), QStringList { QStringLiteral("wp://") + a });
    EXPECT_EQ(MediaHistory::fileOf(QStringLiteral("wp://") + a), a);
}

TEST(MediaHistory, KeepsTheTenNewest)
{
    QTemporaryDir dir;
    Slots         kept;
    for (int i = 0; i < 12; i++)
        kept.history.add(touch(dir, QStringLiteral("%1.img").arg(i)));

    const QStringList images = kept.history.images();
    ASSERT_EQ(images.size(), 10);
    EXPECT_EQ(images.first(), dir.filePath("11.img"));
    EXPECT_EQ(images.last(), dir.filePath("2.img"));
}

TEST(MediaHistory, LeavesOutFilesThatAreGoneButNotHostDrives)
{
    QTemporaryDir dir;
    Slots         kept;
    const QString a = touch(dir, "a.img"), b = touch(dir, "b.img");
    kept.history.add(a);
    kept.history.add(QStringLiteral("ioctl:///dev/sr0"));
    kept.history.add(b);

    QFile::remove(a);

    EXPECT_EQ(kept.history.images(), (QStringList { b, QStringLiteral("ioctl:///dev/sr0") }));
}

TEST(MediaHistory, ClearEmptiesEverySlot)
{
    QTemporaryDir dir;
    Slots         kept;
    kept.history.add(touch(dir, "a.img"));

    kept.history.clear();

    EXPECT_TRUE(kept.history.images().isEmpty());
    for (const QString &slot : kept.slot)
        EXPECT_TRUE(slot.isEmpty());
}

TEST(DiskSets, KeepsTheDisksInOrderNamedAfterTheirFolder)
{
    Settings settings;
    settings.sets.make("floppy:0", setupDisks);

    const DiskSets::Set set = settings.sets.of("floppy:0");
    EXPECT_EQ(set.images, setupDisks);
    EXPECT_EQ(set.name, "Windows 3.1 setup");
    EXPECT_EQ(set.at, 0);
    EXPECT_EQ(settings.values.value("floppy_0_disk_02"), setupDisks[1]);
    EXPECT_FALSE(settings.sets.of("floppy:1").valid());
}

TEST(DiskSets, OneImageMakesNoSet)
{
    Settings settings;
    settings.sets.make("floppy:0", { setupDisks[0] });
    EXPECT_FALSE(settings.sets.of("floppy:0").valid());
    EXPECT_TRUE(settings.values.isEmpty());
}

TEST(DiskSets, NextGivesTheFollowingDiskUntilTheLast)
{
    Settings settings;
    settings.sets.make("floppy:0", setupDisks);

    EXPECT_EQ(settings.sets.next("floppy:0"), setupDisks[1]);
    EXPECT_EQ(settings.sets.next("floppy:0"), setupDisks[2]);
    EXPECT_FALSE(settings.sets.of("floppy:0").hasNext());
    EXPECT_EQ(settings.sets.next("floppy:0"), QString());
    EXPECT_EQ(settings.sets.of("floppy:0").at, 2);
}

TEST(DiskSets, FollowsADiskOfTheSetAndEndsOnAnother)
{
    Settings settings;
    settings.sets.make("floppy:0", setupDisks);

    settings.sets.follow("floppy:0", setupDisks[2]);
    EXPECT_EQ(settings.sets.of("floppy:0").at, 2);
    /* Write-protected, it is the same disk */
    settings.sets.follow("floppy:0", "wp://" + setupDisks[1]);
    EXPECT_EQ(settings.sets.of("floppy:0").at, 1);

    settings.sets.follow("floppy:0", "/m/games/KEEN.IMG");
    EXPECT_FALSE(settings.sets.of("floppy:0").valid());
    EXPECT_TRUE(settings.values.isEmpty()) << qPrintable(settings.values.keys().join(", "));
}

TEST(DiskSets, AddPutsNewImagesAtTheEndOnce)
{
    Settings settings;
    settings.sets.make("floppy:0", setupDisks.mid(0, 2));
    settings.sets.next("floppy:0");

    settings.sets.add("floppy:0", { setupDisks[1], setupDisks[2] });

    const DiskSets::Set set = settings.sets.of("floppy:0");
    EXPECT_EQ(set.images, setupDisks);
    EXPECT_EQ(set.at, 1);
}

TEST(DiskSets, EndingRemovesEverySetting)
{
    Settings settings;
    settings.sets.make("floppy:0", setupDisks);
    settings.sets.make("cd:0", setupDisks.mid(0, 2));

    settings.sets.end("floppy:0");

    EXPECT_FALSE(settings.sets.of("floppy:0").valid());
    EXPECT_TRUE(settings.sets.of("cd:0").valid());
    for (const QString &key : settings.values.keys())
        EXPECT_TRUE(key.startsWith("cd_0_")) << qPrintable(key);
}

TEST(ImageWriter, PlainFloppyIsItsSizeWithABootSector)
{
    QTemporaryDir dir;
    const QString file = dir.filePath("a.img");

    ASSERT_TRUE(ImageWriter::createSectorImage(file, disk_sizes[8], ImageWriter::FileType::Img));

    const QByteArray bytes = contents(file);
    ASSERT_EQ(bytes.size(), 1474560);
    EXPECT_EQ(uint8_t(bytes[0]), 0xEB);
    EXPECT_EQ(bytes.mid(3, 8), QByteArray("86BOX5.0"));
    EXPECT_EQ(le16(bytes, 0x0B), 512);
    EXPECT_EQ(uint8_t(bytes[0x15]), 0xF0);
    EXPECT_EQ(le16(bytes, 0x1FE), 0xAA55);
}

TEST(ImageWriter, FdiHasItsHeaderBeforeTheSectors)
{
    QTemporaryDir dir;
    const QString file = dir.filePath("a.fdi");

    ASSERT_TRUE(ImageWriter::createSectorImage(file, disk_sizes[5], ImageWriter::FileType::Fdi));

    const QByteArray bytes = contents(file);
    ASSERT_EQ(bytes.size(), 0x1000 + 737280);
    EXPECT_EQ(le32(bytes, 0x08), 0x1000u);
    EXPECT_EQ(le32(bytes, 0x0C), 737280u);
    EXPECT_EQ(le16(bytes, 0x10), 512);
    EXPECT_EQ(uint8_t(bytes[0x14]), 9);
    EXPECT_EQ(uint8_t(bytes[0x18]), 2);
    EXPECT_EQ(uint8_t(bytes[0x1C]), 80);
    EXPECT_EQ(le16(bytes, 0x1000 + 0x1FE), 0xAA55);
}

TEST(ImageWriter, SurfaceImageHasEveryTrack)
{
    QTemporaryDir dir;
    const QString file = dir.filePath("a.86f");

    ASSERT_TRUE(ImageWriter::create86f(file, disk_sizes[8], 0));

    const QByteArray bytes = contents(file);
    EXPECT_EQ(le32(bytes, 0), 0x46423638u);
    EXPECT_EQ(le16(bytes, 4), 0x020C);
    /* Header, the track offsets of two sides, then 160 tracks of a flag
       word, an index hole position and 25000 bytes of surface */
    ASSERT_EQ(bytes.size(), 8 + 2048 + 160 * 25006);
    EXPECT_EQ(le32(bytes, 8), uint32_t(8 + 2048));
    EXPECT_EQ(le32(bytes, 8 + 4), uint32_t(8 + 2048 + 25006));
}

TEST(ImageWriter, ZipImageHasItsHeaderAndPartitionTable)
{
    QTemporaryDir dir;
    const QString file = dir.filePath("a.zdi");
    ImageProgress progress;

    ASSERT_TRUE(ImageWriter::createRDiskSectorImage(file, ZIP_SECTORS, 512, ImageWriter::FileType::Zdi, progress));

    const QByteArray bytes = contents(file);
    ASSERT_EQ(bytes.size(), 0x1000 + qint64(ZIP_SECTORS) * 512);
    EXPECT_EQ(le32(bytes, 0x0C), uint32_t(ZIP_SECTORS * 512));
    EXPECT_EQ(le16(bytes, 0x1000 + 0x1FE), 0xAA55);
    EXPECT_EQ(progress.done, progress.maximum);
}

TEST(ImageWriter, MagnetoOpticalImageIsItsMediumsSize)
{
    QTemporaryDir dir;
    ImageProgress plain, withHeader;

    ASSERT_TRUE(ImageWriter::createMoSectorImage(dir.filePath("a.im"), 0, ImageWriter::FileType::Img, plain));
    ASSERT_TRUE(ImageWriter::createMoSectorImage(dir.filePath("a.mdi"), 3, ImageWriter::FileType::Mdi, withHeader));

    EXPECT_EQ(contents(dir.filePath("a.im")).size(), qint64(mo_types[0].sectors) * mo_types[0].bytes_per_sector);
    const QByteArray bytes = contents(dir.filePath("a.mdi"));
    ASSERT_EQ(bytes.size(), 0x1000 + qint64(mo_types[3].sectors) * mo_types[3].bytes_per_sector);
    EXPECT_EQ(le16(bytes, 0x10), 2048);
}

TEST(ImageWriter, TapeIsAnEndOfDataMarkOrNothingForFloppyTapes)
{
    QTemporaryDir dir;
    ImageProgress progress;

    ASSERT_TRUE(ImageWriter::createTapeSectorImage(dir.filePath("a.tap"), 0, progress));
    ASSERT_TRUE(ImageWriter::createTapeSectorImage(dir.filePath("b.tap"), 7, progress));

    const QByteArray bytes = contents(dir.filePath("a.tap"));
    ASSERT_EQ(bytes.size(), 4);
    EXPECT_EQ(le32(bytes, 0), uint32_t(TAPE_SIMH_EOD));
    EXPECT_EQ(contents(dir.filePath("b.tap")).size(), 0);
}

TEST(ImageWriter, StopsWhenCancelled)
{
    QTemporaryDir dir;
    ImageProgress progress;
    progress.cancelled = true;

    EXPECT_FALSE(ImageWriter::createRDiskSectorImage(dir.filePath("a.zip"), ZIP_SECTORS, 512, ImageWriter::FileType::Img,
                                                     progress));
}

TEST(ImageJob, MakesOnAThreadAndSaysHowFar)
{
    QTemporaryDir dir;
    const QString file = dir.filePath("a.zip");
    ImageJob      job;
    QSignalSpy    progress(&job, &ImageJob::progress);
    QSignalSpy    finished(&job, &ImageJob::finished);

    ASSERT_TRUE(job.start(file, [file](ImageProgress &p) {
        return ImageWriter::createRDiskSectorImage(file, ZIP_SECTORS, 512, ImageWriter::FileType::Img, p);
    }));
    EXPECT_TRUE(job.busy());
    ASSERT_TRUE(finished.wait(20000));

    EXPECT_TRUE(finished.first().at(0).toBool());
    EXPECT_FALSE(job.busy());
    EXPECT_GT(progress.size(), 1);
    EXPECT_EQ(QFile(file).size(), qint64(ZIP_SECTORS) * 512);
}

TEST(ImageJob, CancelledImageIsRemoved)
{
    QTemporaryDir dir;
    const QString file = dir.filePath("a.zip");
    ImageJob      job;
    QSignalSpy    finished(&job, &ImageJob::finished);

    job.start(file, [file](ImageProgress &p) {
        p.cancelled = true;
        return ImageWriter::createRDiskSectorImage(file, ZIP_SECTORS, 512, ImageWriter::FileType::Img, p);
    });
    ASSERT_TRUE(finished.wait(20000));

    EXPECT_FALSE(finished.first().at(0).toBool());
    EXPECT_FALSE(QFile::exists(file));
}

TEST(DeviceMenus, EmptyFloppyOffersInsertingAndMakingOnly)
{
    const QVariantList menu = DeviceMenus::driveMenu(floppy(), {});

    EXPECT_EQ(ids(menu), (QStringList { "insert", "insertProtected", "separator", "new", "folder", "separator", "protect", "export", "separator", "eject" }));
    EXPECT_FALSE(enabled(entryOf(menu, "eject")));
    EXPECT_FALSE(enabled(entryOf(menu, "protect")));
    EXPECT_FALSE(enabled(entryOf(menu, "export")));
    EXPECT_EQ(entryOf(menu, "new").value("ask"), "image");
    EXPECT_EQ(entryOf(menu, "folder").value("ask"), "folder");
    EXPECT_EQ(entryOf(menu, "export").value("ask"), "save");
}

TEST(DeviceMenus, LoadedFloppyShowsItsProtectionAndHistory)
{
    DeviceMenus::State state;
    state.empty          = false;
    state.writeProtected = true;
    state.history        = { "wp:///disks/b.img", "/disks/a.img" };

    const QVariantList menu = DeviceMenus::driveMenu(floppy(), state);

    EXPECT_EQ(ids(menu).mid(0, 3), (QStringList { "insert", "insertProtected", "history" }));
    const QVariantList items = entryOf(menu, "history").value("items").toList();
    ASSERT_EQ(items.size(), 2);
    EXPECT_EQ(items[0].toMap().value("text"), "b.img");
    EXPECT_EQ(items[0].toMap().value("file"), "wp:///disks/b.img");
    EXPECT_EQ(entryOf(menu, "history").value("clear").toMap().value("ask"), "confirm");
    EXPECT_TRUE(enabled(entryOf(menu, "eject")));
    EXPECT_TRUE(entryOf(menu, "protect").value("checked").toBool());
    EXPECT_TRUE(enabled(entryOf(menu, "export")));
}

TEST(DeviceMenus, CdOffersHostDrivesAndBlankDiscsOnlyWhenEmpty)
{
    DeviceMenus::State state;
    state.hostDrives = { "ioctl:///dev/sr0" };
    state.audio      = true;

    const QVariantList empty = DeviceMenus::driveMenu(cdrom(), state);
    EXPECT_EQ(entryOf(empty, "host").value("args").toMap().value("file"), "ioctl:///dev/sr0");
    EXPECT_TRUE(enabled(entryOf(empty, "blankCdr")));
    EXPECT_TRUE(enabled(entryOf(empty, "blankCdrw")));
    EXPECT_TRUE(entryOf(empty, "audio").value("checked").toBool());

    state.empty               = false;
    state.hostDrives          = {};
    const QVariantList loaded = DeviceMenus::driveMenu(cdrom(), state);
    EXPECT_TRUE(entryOf(loaded, "host").isEmpty());
    EXPECT_FALSE(enabled(entryOf(loaded, "blankCdr")));
    EXPECT_TRUE(enabled(entryOf(loaded, "eject")));
}

TEST(DeviceMenus, CassetteDeckShowsItsModeAndWindsOnlyATape)
{
    DeviceMenus::Drive deck;
    deck.features = DeviceMenus::Deck | DeviceMenus::NewImage;
    DeviceMenus::State state;
    state.recording = true;

    const QVariantList menu = DeviceMenus::driveMenu(deck, state);

    EXPECT_EQ(entryOf(menu, "mode").value("current"), 1);
    EXPECT_FALSE(enabled(entryOf(menu, "rewind")));
    EXPECT_FALSE(enabled(entryOf(menu, "end")));
}

/* A PC Card socket chooses its card first; an empty USB port plugs in a
   device last; a port with a mouse in it offers only the mouse */
TEST(DeviceMenus, PortsAddTheirOwnEntriesFirstLastOrOnly)
{
    DeviceMenus::Drive port;
    port.features = DeviceMenus::NewImage;
    DeviceMenus::State state;
    state.first = {
        QVariantMap { { "kind", "submenu" }, { "text", "Choose a card" } }
    };
    state.last = { DeviceMenus::entry("plug", "Wheel mouse") };

    EXPECT_EQ(ids(DeviceMenus::driveMenu(port, state)),
              (QStringList { "submenu", "insert", "separator", "new", "separator", "plug", "separator", "eject" }));

    state.only = { DeviceMenus::entry("unplugDevice", "Unplug Wheel mouse") };
    EXPECT_EQ(ids(DeviceMenus::driveMenu(port, state)), QStringList { "unplugDevice" });
}

/* A hard disk's size reads as in the Library: the 4 GB disk of 8322
   cylinders, 16 heads and 63 sectors is not 3 GB */
TEST(DeviceMenus, DiskSizesReadAsInTheLibrary)
{
    Format::setLocale(QLocale(QLocale::English, QLocale::UnitedKingdom));
    const quint64 squeeze = quint64(8322) * 16 * 63 * 512;
    EXPECT_EQ(DeviceMenus::diskSize(squeeze), Format::bytes(qint64(squeeze)));
    EXPECT_EQ(DeviceMenus::diskSize(squeeze), "4.0 GB");
}

TEST(DeviceMenus, LightsFromIndicatorFlags)
{
    EXPECT_EQ(DeviceMenus::light(IND_EMPTY), Devices::Empty);
    EXPECT_EQ(DeviceMenus::light(0), Devices::Idle);
    EXPECT_EQ(DeviceMenus::light(IND_WRITE_PROTECT), Devices::Idle);
    EXPECT_EQ(DeviceMenus::light(IND_READ), Devices::Reading);
    EXPECT_EQ(DeviceMenus::light(IND_READ | IND_WRITE), Devices::Writing);
    EXPECT_EQ(DeviceMenus::word(Devices::Reading), "Reading");
}

/* A USB port's traffic has no direction: it shows as activity, in a light
   and word of its own, unless a medium behind it says it reads or writes */
TEST(DeviceMenus, PlainActivityIsNeitherReadingNorWriting)
{
    EXPECT_EQ(DeviceMenus::light(IND_ACTIVE), Devices::Active);
    EXPECT_EQ(DeviceMenus::word(Devices::Active), "Active");
    EXPECT_EQ(DeviceMenus::light(IND_ACTIVE | IND_READ), Devices::Reading);
    EXPECT_EQ(DeviceMenus::light(IND_ACTIVE | IND_WRITE), Devices::Writing);
}

/* Indicators as the emulator keeps them: taking clears the activity */
struct FakeIndicators {
    uint32_t        flags[2] {};
    int             reads = 0;
    IndicatorLights lights { [this](int, int index, bool take) {
        reads++;
        const uint32_t now = flags[index];
        if (take)
            flags[index] &= ~uint32_t(IND_ACCESS);
        return now;
    } };
};

TEST(IndicatorLights, SaysOnlyWhichLightsChanged)
{
    FakeIndicators fake;
    fake.lights.watch(0, 0, false);
    fake.lights.watch(0, 1, false);
    EXPECT_TRUE(fake.lights.poll().isEmpty());

    fake.flags[1] = IND_READ;
    EXPECT_EQ(fake.lights.poll(), QList<int> { 1 });
    EXPECT_EQ(fake.lights.flags(1), uint32_t(IND_READ));
    EXPECT_TRUE(fake.lights.poll().isEmpty());
}

TEST(IndicatorLights, ShowsLatchedActivityOnceThenGoesOut)
{
    FakeIndicators fake;
    fake.lights.watch(0, 0, true);

    /* A write too short to be seen between two looks still lights it once */
    fake.flags[0] = IND_WRITE;
    EXPECT_EQ(fake.lights.poll(), QList<int> { 0 });
    EXPECT_EQ(fake.lights.flags(0), uint32_t(IND_WRITE));
    EXPECT_EQ(fake.lights.poll(), QList<int> { 0 });
    EXPECT_EQ(fake.lights.flags(0), 0u);
    EXPECT_TRUE(fake.lights.poll().isEmpty());
}

TEST(IndicatorLights, SaysWhenAMediumOrItsProtectionChanged)
{
    FakeIndicators fake;
    fake.flags[0] = IND_EMPTY;
    fake.lights.watch(0, 0, false);
    fake.lights.watch(0, 1, false);

    QList<int> medium;
    fake.flags[0] = 0;
    fake.flags[1] = IND_READ;
    EXPECT_EQ(fake.lights.poll(&medium), (QList<int> { 0, 1 }));
    EXPECT_EQ(medium, QList<int> { 0 });

    medium.clear();
    fake.flags[1] |= IND_WRITE_PROTECT;
    fake.lights.poll(&medium);
    EXPECT_EQ(medium, QList<int> { 1 });
}

TEST(IndicatorLights, ReadsNothingOnceCleared)
{
    FakeIndicators fake;
    fake.lights.watch(0, 0, false);
    fake.lights.clear();
    const int reads = fake.reads;
    fake.lights.poll();
    EXPECT_EQ(fake.reads, reads);
}

/* A USB port lights with its traffic while USB activity is shown; while it
   is off the activity is still taken, so turning it on shows none old */
TEST(IndicatorLights, UsbActivityShowsOnlyWhileItIsOn)
{
    FakeIndicators fake;
    fake.lights.watch(IND_USB, 0, true);
    fake.lights.watch(IND_FLOPPY, 1, true);

    fake.flags[0] = IND_READ;
    EXPECT_EQ(fake.lights.poll(), QList<int> { 0 });
    EXPECT_EQ(fake.lights.flags(0), uint32_t(IND_READ));

    fake.lights.hideActivity(IND_USB, true);
    fake.flags[0] = IND_WRITE | IND_ACTIVE;
    fake.flags[1] = IND_READ;
    fake.lights.poll();
    EXPECT_EQ(fake.lights.flags(0), 0u);
    EXPECT_EQ(fake.flags[0], 0u);
    /* Other lights go on as before */
    EXPECT_EQ(fake.lights.flags(1), uint32_t(IND_READ));

    fake.lights.hideActivity(IND_USB, false);
    fake.lights.poll();
    EXPECT_EQ(fake.lights.flags(0), 0u);
    fake.flags[0] = IND_WRITE;
    fake.lights.poll();
    EXPECT_EQ(fake.lights.flags(0), uint32_t(IND_WRITE));
}

TEST(IndicatorLights, ActivityShowsOnlyWhileTheIconsUpdate)
{
    FakeIndicators fake;
    fake.lights.watch(IND_FLOPPY, 0, false);
    fake.lights.watch(IND_CDROM, 1, true);

    fake.lights.hideAllActivity(true);
    fake.flags[0] = IND_READ | IND_EMPTY;
    fake.flags[1] = IND_WRITE;
    QList<int> medium;
    fake.lights.poll(&medium);
    EXPECT_EQ(fake.lights.flags(0), uint32_t(IND_EMPTY));
    EXPECT_EQ(fake.lights.flags(1), 0u);
    /* A disk going out still shows */
    EXPECT_EQ(medium, QList<int> { 0 });
    /* Latched activity is still taken */
    EXPECT_EQ(fake.flags[1], 0u);

    fake.lights.hideAllActivity(false);
    fake.flags[1] = IND_READ;
    fake.lights.poll();
    EXPECT_EQ(fake.lights.flags(0), uint32_t(IND_READ | IND_EMPTY));
    EXPECT_EQ(fake.lights.flags(1), uint32_t(IND_READ));
}

/* The settings as Preferences keeps them */
extern "C" {
int color_scheme = 0;
}
/* The machine's own settings, which follow the app's Preferences unless the
   machine keeps its own */
extern "C" {
int update_icons = 1;
int usb_activity = 1;
}
int default_update_icons = 1;
int show_usb_activity    = 0;

/* The lights follow the machine's settings, as the old status bar icons
   did: drive lights follow activity, and USB activity shows only while it
   is on. The app's defaults reach them through the machine. */
TEST(IndicatorLights, ActivityShowsAsTheMachineHasIt)
{
    FakeIndicators fake;
    fake.lights.watch(IND_FLOPPY, 0, false);
    fake.lights.watch(IND_USB, 1, false);
    fake.flags[0] = IND_READ;
    fake.flags[1] = IND_READ;

    /* The app's defaults say otherwise; the machine's settings decide */
    default_update_icons = 0;
    show_usb_activity    = 1;
    update_icons         = 1;
    usb_activity         = 0;
    showActivityAsSet(fake.lights);
    fake.lights.poll();
    EXPECT_EQ(fake.lights.flags(0), uint32_t(IND_READ));
    EXPECT_EQ(fake.lights.flags(1), 0u);

    usb_activity = 1;
    showActivityAsSet(fake.lights);
    fake.lights.poll();
    EXPECT_EQ(fake.lights.flags(1), uint32_t(IND_READ));

    update_icons = 0;
    showActivityAsSet(fake.lights);
    fake.lights.poll();
    EXPECT_EQ(fake.lights.flags(0), 0u);
    EXPECT_EQ(fake.lights.flags(1), 0u);
}

/* The rate shows once two seconds agree, as 70 and 71 do */
TEST(SteadyRate, ShowsARateOnceTwoReadingsAgree)
{
    SteadyRate rate;
    EXPECT_FALSE(rate.take(70));
    EXPECT_EQ(rate.rate(), 0);
    EXPECT_TRUE(rate.take(70));
    EXPECT_EQ(rate.rate(), 70);
    /* A second's frames go one up or down; the rate stays put */
    EXPECT_FALSE(rate.take(71));
    EXPECT_FALSE(rate.take(70));
    EXPECT_EQ(rate.rate(), 70);
}

/* While the BIOS switches modes the readings jump about; the last steady
   rate stays until a new one holds */
TEST(SteadyRate, KeepsTheLastSteadyRateWhileModesChange)
{
    SteadyRate rate;
    rate.take(70);
    rate.take(70);
    EXPECT_FALSE(rate.take(13));
    EXPECT_FALSE(rate.take(42));
    EXPECT_EQ(rate.rate(), 70);
    EXPECT_FALSE(rate.take(60));
    EXPECT_TRUE(rate.take(60));
    EXPECT_EQ(rate.rate(), 60);
}

/* A reset leaves the screen without frames for seconds; that is no
   reading, so the last steady rate stays */
TEST(SteadyRate, KeepsTheLastSteadyRateWhileNoFramesCome)
{
    SteadyRate rate;
    rate.take(70);
    rate.take(70);
    EXPECT_FALSE(rate.take(0));
    EXPECT_FALSE(rate.take(0));
    EXPECT_FALSE(rate.take(0));
    EXPECT_EQ(rate.rate(), 70);
    EXPECT_FALSE(rate.take(60));
    EXPECT_TRUE(rate.take(60));
    EXPECT_EQ(rate.rate(), 60);
}

int
main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
