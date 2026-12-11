/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of MachineStrip, the device strip's end of the
 *          emulator's hooks, on stand-in drives and a fake machine: what
 *          a hook asks runs on the GUI thread once the hook has returned,
 *          on the machine's devices, and the sound panel follows the
 *          machine.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "machine_devices_stubs.hpp"
#include "machine_drives_stubs.hpp"
#include "machine_fakes.hpp"
#include "qstring_print.hpp"
#include "qt_machine_devicemenus.hpp"
#include "qt_machine_devices.hpp"
#include "qt_machine_drives.hpp"
#include "qt_machine_strip.hpp"
#include "qt_quick_phrases.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>

#include <cstring>
#include <thread>

extern "C" {
#include <stdint.h>
#include <stdio.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/timer.h>
#include <86box/cassette.h>
#include <86box/cdrom.h>
#include <86box/fdd.h>
#include <86box/hdd.h>
#include <86box/indicator.h>
#include <86box/network.h>
#include <86box/scsi_device.h>
#include <86box/rdisk.h>
#include <86box/sound.h>

extern volatile int fdcinited;
}

namespace {

/* A machine with no drives until a test gives it some, as the strip first
   reads it */
struct BareMachine {
    BareMachine()
    {
        stubs::reset();
        stubs::resetDevices();
        cassette_enable   = 0;
        cassette_fname[0] = '\0';
        sound_muted       = 0;
        for (cdrom_t &drive : cdrom)
            drive.bus_type = 0;
        usr_path[0]       = '\0';
        open_dir_usr_path = 0;
    }
};

class MachineStripTest : public ::testing::Test {
protected:
    /* Runs a hook as the emulator does, on a thread of its own */
    static void fromEmulator(const std::function<void()> &hook)
    {
        std::thread emulator(hook);
        emulator.join();
    }

    BareMachine     bare;
    FakeMachine     machine;
    MachineStrip    strip { &machine };
    MachineDevices *devices = qobject_cast<MachineDevices *>(strip.devices());
};

}

TEST_F(MachineStripTest, DevicesGoWithTheMachine)
{
    ASSERT_NE(devices, nullptr);
    EXPECT_EQ(devices->parent(), &machine);
}

TEST_F(MachineStripTest, TextShowsOnTheGuiThreadOnceTheHookReturns)
{
    QThread *ranOn = nullptr;
    QObject::connect(devices, &Devices::statusTextChanged, devices, [&] { ranOn = QThread::currentThread(); });

    fromEmulator([this] { strip.textChanged(QStringLiteral("Formatting, 40%")); });
    EXPECT_EQ(devices->statusText(), QString());

    QCoreApplication::processEvents();
    EXPECT_EQ(devices->statusText(), QStringLiteral("Formatting, 40%"));
    EXPECT_EQ(ranOn, QCoreApplication::instance()->thread());
}

/* A device that came, as after a hard reset, shows once the GUI thread
   gets to it */
TEST_F(MachineStripTest, ChangedDevicesAreReadAgain)
{
    const int before = devices->count();
    cassette_enable  = 1;

    fromEmulator([this] { strip.devicesChanged(); });
    EXPECT_EQ(devices->count(), before);

    QCoreApplication::processEvents();
    EXPECT_EQ(devices->count(), before + 1);
    EXPECT_GE(devices->find(QStringLiteral("cassette:0")), 0);
}

/* A light that changed shows once the GUI thread gets to it */
TEST_F(MachineStripTest, ChangedIndicatorsAreReadAgain)
{
    cassette_enable = 1;
    std::strcpy(cassette_fname, "tape.cas");
    devices->refresh();
    const int row = devices->find(QStringLiteral("cassette:0"));
    ASSERT_GE(row, 0);
    EXPECT_EQ(devices->row(row).value(QStringLiteral("light")).toInt(), int(Devices::Idle));

    stubs::indicators[{ IND_CASSETTE, 0 }] = IND_READ;
    fromEmulator([this] { strip.indicatorsChanged(); });
    EXPECT_EQ(devices->row(row).value(QStringLiteral("light")).toInt(), int(Devices::Idle));

    QCoreApplication::processEvents();
    EXPECT_EQ(devices->row(row).value(QStringLiteral("light")).toInt(), int(Devices::Reading));
}

/* The machine's mute shows in the sound panel, and the panel's in the
   machine */
TEST_F(MachineStripTest, SoundFollowsTheMachine)
{
    Sound *sound = devices->sound();
    ASSERT_NE(sound, nullptr);
    EXPECT_FALSE(sound->muted());

    sound_muted = 1;
    emit machine.soundChanged();
    EXPECT_TRUE(sound->muted());

    int changes = 0;
    QObject::connect(&machine, &Machine::soundChanged, &machine, [&] { changes++; });
    sound->setMuted(false);
    EXPECT_EQ(sound_muted, 0);
    EXPECT_GE(changes, 1);
}

/* A hard disk bus says where each disk sits and its geometry, as the old
   status bar's tooltip did */
TEST_F(MachineStripTest, HardDisksShowTheirPlaceAndGeometry)
{
    hdd[0].bus_type = HDD_BUS_SCSI;
    hdd[0].channel  = 0x12;
    hdd[0].tracks   = 1024;
    hdd[0].hpc      = 16;
    hdd[0].spt      = 63;
    std::strcpy(hdd[0].fn, "/vm/win98.vhd");
    devices->refresh();

    const int row = devices->find(QStringLiteral("hdd:scsi"));
    ASSERT_GE(row, 0);
    const QVariantMap bus  = devices->row(row);
    const QString     size = DeviceMenus::diskSize(1024ull * 16 * 63 * 512);
    EXPECT_EQ(bus.value(QStringLiteral("detail")).toString(), QStringLiteral("win98.vhd · %1 · 1:02 · C:H:S 1024:16:63").arg(size));
    EXPECT_TRUE(bus.value(QStringLiteral("tip")).toString().contains(QStringLiteral("\n1:02: win98.vhd (C:H:S = 1024:16:63, %1)").arg(size)))
        << qPrintable(bus.value(QStringLiteral("tip")).toString());
}

/* The network menu's title names the connection, as the old menu's title
   did; the card's name, which can be long, goes under it */
TEST_F(MachineStripTest, NetworkMenuNamesTheConnection)
{
    stubs::networkCards        = 1;
    net_cards_conf[0].net_type = NET_TYPE_SLIRP;
    devices->refresh();
    const int  row    = devices->find(QStringLiteral("net:0"));
    const auto header = [this, row] { return devices->row(row).value(QStringLiteral("menu")).toList().value(0).toMap(); };
    ASSERT_GE(row, 0);
    EXPECT_EQ(header().value(QStringLiteral("kind")).toString(), QStringLiteral("header"));
    EXPECT_EQ(header().value(QStringLiteral("text")).toString(), QStringLiteral("Network 1 · SLiRP"));
    EXPECT_EQ(header().value(QStringLiteral("subtext")).toString(), QStringLiteral("Novell NE2000"));

    net_cards_conf[0].net_type = NET_TYPE_NLSWITCH;
    devices->refresh();
    EXPECT_EQ(header().value(QStringLiteral("text")).toString(), QStringLiteral("Network 1 · Local Switch"));
}

/* A hard disk's and a network card's Hardware entries name the Hardware
   page's sections, which it opens at */
TEST_F(MachineStripTest, HardwareEntriesNameTheHardwarePagesSections)
{
    hdd[0].bus_type = HDD_BUS_SCSI;
    hdd[0].channel  = 0x12;
    std::strcpy(hdd[0].fn, "/vm/win98.vhd");
    stubs::networkCards        = 1;
    net_cards_conf[0].net_type = NET_TYPE_SLIRP;
    devices->refresh();

    QSignalSpy wanted(devices, &Devices::hardwareWanted);
    for (const char *id : { "hdd:scsi", "net:0" }) {
        const int row = devices->find(QString::fromLatin1(id));
        ASSERT_GE(row, 0) << id;
        devices->invoke(row, QStringLiteral("hardware"));
    }
    ASSERT_EQ(wanted.count(), 2);
    EXPECT_EQ(wanted.at(0).at(0).toString(), QStringLiteral("storage"));
    EXPECT_EQ(wanted.at(1).at(0).toString(), QStringLiteral("network"));
}

/* One phrase for one act: every drive's menu, tape, cartridge, flash and
   card too, begins with Insert an image…, and the network card's way to
   its hardware reads Change hardware…, as everywhere else */
TEST_F(MachineStripTest, EveryDriveInsertsAnImageAndHardwareIsChangedByOnePhrase)
{
    for (const DriveKind &kind : driveKinds()) {
        const QVariantList menu = DeviceMenus::driveMenu(kind.menu, {});
        ASSERT_FALSE(menu.isEmpty()) << qPrintable(kind.id);
        EXPECT_EQ(menu.first().toMap().value(QStringLiteral("text")).toString(), Phrases::insertImage()) << qPrintable(kind.id);
    }

    stubs::networkCards        = 1;
    net_cards_conf[0].net_type = NET_TYPE_SLIRP;
    devices->refresh();
    const QVariantList menu = devices->row(devices->find(QStringLiteral("net:0"))).value(QStringLiteral("menu")).toList();
    QStringList        texts;
    for (const QVariant &entry : menu)
        texts << entry.toMap().value(QStringLiteral("text")).toString();
    EXPECT_TRUE(texts.contains(Phrases::changeHardware())) << texts.join(", ").toStdString();
}

/* Making an image over a file asks first, as the old flash dialog did,
   and makes it over the old one once the user says so */
TEST_F(MachineStripTest, MakingOverAFileAsksToReplaceIt)
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("tape.cas"));
    {
        QFile old(path);
        ASSERT_TRUE(old.open(QIODevice::WriteOnly));
        old.write("old tape");
    }
    cassette_enable = 1;
    devices->refresh();
    const int row = devices->find(QStringLiteral("cassette:0"));
    ASSERT_GE(row, 0);
    QSignalSpy asked(devices, &Devices::imageExists);
    QSignalSpy made(devices, &Devices::made);
    QSignalSpy problems(devices, &Devices::problem);

    devices->makeImage(row, QStringLiteral("new"), {
                                                       { QStringLiteral("name"), path }
    });
    ASSERT_EQ(asked.count(), 1);
    EXPECT_EQ(asked.at(0).at(0).toString(), QStringLiteral("tape.cas"));
    EXPECT_EQ(problems.count(), 0);
    EXPECT_EQ(made.count(), 0);
    EXPECT_EQ(QFileInfo(path).size(), 8);

    devices->makeImage(row, QStringLiteral("new"), {
                                                       { QStringLiteral("name"),    path },
                                                       { QStringLiteral("replace"), true }
    });
    ASSERT_TRUE(made.count() > 0 || made.wait(5000));
    EXPECT_TRUE(made.at(0).at(0).toBool());
    EXPECT_EQ(QFileInfo(path).size(), 0);
    EXPECT_EQ(asked.count(), 1);
}

/* The image in the drive is not made over while it is in */
TEST_F(MachineStripTest, MakingOverTheDrivesOwnImageIsRefused)
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("tape.cas"));
    {
        QFile old(path);
        ASSERT_TRUE(old.open(QIODevice::WriteOnly));
        old.write("old tape");
    }
    cassette_enable = 1;
    std::strcpy(cassette_fname, path.toUtf8().constData());
    devices->refresh();
    const int row = devices->find(QStringLiteral("cassette:0"));
    ASSERT_GE(row, 0);
    QSignalSpy made(devices, &Devices::made);
    QSignalSpy problems(devices, &Devices::problem);

    devices->makeImage(row, QStringLiteral("new"), {
                                                       { QStringLiteral("name"),    path },
                                                       { QStringLiteral("replace"), true }
    });
    ASSERT_EQ(problems.count(), 1);
    EXPECT_TRUE(problems.at(0).at(0).toString().contains(QStringLiteral("Eject it first")));
    ASSERT_EQ(made.count(), 1);
    EXPECT_FALSE(made.at(0).at(0).toBool());
    EXPECT_EQ(QFileInfo(path).size(), 8);
}

/* The drives that read an archive as a folder take every kind the old
   media menu took, dropped or chosen; their chooser lists them with the
   images and on their own */
TEST_F(MachineStripTest, DrivesTakeEveryArchiveTheOldMenuTook)
{
    const QStringList archives { "7z", "cab", "cpio", "lha", "lzh", "rar", "tar", "taz", "tb2", "tbz", "tbz2", "tgz", "tlz",
                                 "txz", "tz2", "tzst", "xar", "zip", "tar.bz2", "tar.gz", "tar.lz", "tar.lzma", "tar.xz", "tar.z", "tar.zst" };

    cdrom[0].bus_type  = CDROM_BUS_SCSI;
    other_scsi_present = 1;
    devices->refresh();
    other_scsi_present = 0;
    const int row      = devices->find(QStringLiteral("cd:0"));
    ASSERT_GE(row, 0);
    for (const QString &archive : archives)
        EXPECT_TRUE(devices->accepts(row, QUrl::fromLocalFile(QStringLiteral("/discs/game.") + archive))) << qPrintable(archive);
    EXPECT_TRUE(devices->accepts(row, QUrl::fromLocalFile(QStringLiteral("/discs/GAME.TAR.GZ"))));
    EXPECT_TRUE(devices->accepts(row, QUrl::fromLocalFile(QStringLiteral("/discs/game.iso"))));
    EXPECT_FALSE(devices->accepts(row, QUrl::fromLocalFile(QStringLiteral("/discs/notes.gz"))));

    for (const char *id : { "floppy", "cd", "rdisk", "mo", "usb" }) {
        const DriveKind *kind = driveKind(QLatin1String(id));
        ASSERT_NE(kind, nullptr) << id;
        const QStringList alone = kind->menu.filters.filter(QStringLiteral("Archives ("));
        ASSERT_EQ(alone.size(), 1) << id;
        for (const QString &archive : archives) {
            const QString pattern = QStringLiteral("*.") + archive;
            EXPECT_TRUE(kind->accepts.contains(pattern)) << id << " " << qPrintable(pattern);
            EXPECT_TRUE(kind->menu.filters.first().split(QRegularExpression(QStringLiteral("[ ()]"))).contains(pattern)) << id << " " << qPrintable(pattern);
            EXPECT_TRUE(alone.first().split(QRegularExpression(QStringLiteral("[ ()]"))).contains(pattern)) << id << " " << qPrintable(pattern);
        }
    }
}

/* The drives take every type their old chooser took, dropped on them or
   chosen: the floppy's numbered, d?? and cq? images and plain .bin dumps,
   the removable disk's .sdi. The CD takes a .bin as a disc image of its
   own; the floppy, and any other drive, reads one only as a plain dump. */
TEST_F(MachineStripTest, DrivesTakeEveryTypeTheirOldChooserTook)
{
    const QList<std::pair<const char *, QStringList>> old {
        { "floppy", { "0??", "1??", "??0", "86f", "bin", "cq?", "d??", "flp", "hdm", "im?", "json", "td0", "*fd?", "mfm", "xdf" } },
        { "cd",     { "iso", "cue", "toc", "ccd", "mds", "mdx", "b5t", "b6t", "nrg", "aaruf", "aaruformat", "aif", "chd" }        },
        { "rdisk",  { "im?", "rdi", "sdi", "zdi" }                                                                                },
        { "mo",     { "im?", "mdi" }                                                                                              },
        { "usb",    { "img", "ima", "bin", "raw" }                                                                                },
    };
    for (const auto &[id, suffixes] : old) {
        const DriveKind *kind = driveKind(QLatin1String(id));
        ASSERT_NE(kind, nullptr) << id;
        const QStringList chosen = kind->menu.filters.first().split(QRegularExpression(QStringLiteral("[ ()]")));
        for (const QString &suffix : suffixes) {
            const QString pattern = QStringLiteral("*.") + suffix;
            EXPECT_TRUE(kind->accepts.contains(pattern)) << id << " " << qPrintable(pattern);
            EXPECT_TRUE(chosen.contains(pattern)) << id << " " << qPrintable(pattern);
        }
    }

    cdrom[0].bus_type  = CDROM_BUS_SCSI;
    other_scsi_present = 1;
    devices->refresh();
    const int cd = devices->find(QStringLiteral("cd:0"));
    ASSERT_GE(cd, 0);
    const QVariantMap row = devices->row(cd);
    other_scsi_present    = 0;
    EXPECT_TRUE(devices->accepts(cd, QUrl::fromLocalFile(QStringLiteral("/discs/GAME.BIN"))));
    EXPECT_FALSE(row.value(QStringLiteral("dumps")).toStringList().contains(QStringLiteral("*.bin")));
    EXPECT_TRUE(row.value(QStringLiteral("dumps")).toStringList().contains(QStringLiteral("*.zip")));
    for (const char *id : { "floppy", "usb", "pccard" })
        EXPECT_TRUE(driveKind(QLatin1String(id))->dumps.contains(QStringLiteral("*.bin"))) << id;
}

/* A drive shows an archive's name without the whole of its suffix, such
   as .tar.gz, and an image's without its last one */
TEST_F(MachineStripTest, DriveNamesAnArchiveWithoutItsWholeSuffix)
{
    cdrom[0].bus_type  = CDROM_BUS_SCSI;
    other_scsi_present = 1;
    devices->refresh();
    const int row = devices->find(QStringLiteral("cd:0"));
    ASSERT_GE(row, 0);
    const auto shown = [this, row](const char *image) {
        std::snprintf(cdrom[0].image_path, sizeof(cdrom[0].image_path), "%s", image);
        devices->refresh();
        return devices->row(row).value(QStringLiteral("image")).toString();
    };

    EXPECT_EQ(shown("/discs/tools.tar.gz"), QStringLiteral("tools"));
    EXPECT_EQ(shown("/discs/TOOLS.TAR.XZ"), QStringLiteral("TOOLS"));
    EXPECT_EQ(shown("/discs/tools.tgz"), QStringLiteral("tools"));
    EXPECT_EQ(shown("/discs/game.disc.1.iso"), QStringLiteral("game.disc.1"));
    cdrom[0].image_path[0] = '\0';
    other_scsi_present     = 0;
}

namespace {

/* A field of a new image form, by its id */
QVariantMap
formField(const QVariantMap &form, const QString &id)
{
    for (const QVariant &field : form.value(QStringLiteral("fields")).toList()) {
        if (field.toMap().value(QStringLiteral("id")).toString() == id)
            return field.toMap();
    }
    return {};
}

QList<int>
optionValues(const QVariantMap &field)
{
    QList<int> values;
    for (const QVariant &option : field.value(QStringLiteral("options")).toList())
        values.append(option.toMap().value(QStringLiteral("value")).toInt());
    return values;
}

}

/* A new floppy can be any size the old dialog offered; the sizes a 3.5 inch
   1.44 MB drive reads come first, and 86F keeps its spin speeds */
TEST_F(MachineStripTest, NewFloppyOffersEverySizeTheDrivesFirst)
{
    stubs::floppy          = { 80, false, true, false, true };
    const QVariantMap form = driveKind(QStringLiteral("floppy"))->form(0, QStringLiteral("new"));
    const QVariantMap size = formField(form, QStringLiteral("size"));

    EXPECT_EQ(optionValues(size), (QList<int> { 0, 1, 2, 3, 4, 5, 8, 9, 10, 6, 7, 11 }));
    EXPECT_EQ(size.value(QStringLiteral("value")).toInt(), 8);
    EXPECT_EQ(formField(form, QStringLiteral("rpm")).value(QStringLiteral("options")).toList().size(), 4);
}

/* So can a removable disk: the types its drive takes come first, and the
   one it takes by default is picked */
TEST_F(MachineStripTest, NewRemovableDiskOffersEveryTypeTheDrivesFirst)
{
    int type = 0;
    while ((type < KNOWN_RDISK_DRIVE_TYPES)
           && std::all_of(std::begin(rdisk_drive_types[type].supported_media), std::end(rdisk_drive_types[type].supported_media),
                          [](int8_t takes) { return takes != 0; }))
        type++;
    ASSERT_LT(type, KNOWN_RDISK_DRIVE_TYPES);
    rdisk_drives[0].type     = type;
    const QVariantMap size   = formField(driveKind(QStringLiteral("rdisk"))->form(0, QStringLiteral("new")), QStringLiteral("size"));
    const QList<int>  values = optionValues(size);
    rdisk_drives[0].type     = 0;

    ASSERT_EQ(values.size(), KNOWN_RDISK_TYPES);
    const auto takes = [type](int medium) { return rdisk_drive_types[type].supported_media[medium] != 0; };
    EXPECT_TRUE(std::is_partitioned(values.begin(), values.end(), takes));
    EXPECT_TRUE(takes(values.first()));
    EXPECT_FALSE(takes(values.last()));
    EXPECT_EQ(size.value(QStringLiteral("value")).toInt(), rdisk_drive_types[type].default_media);
}

/* Used-lately images named relative to the machine's folder are found
   there, write-protected or not, as the old history found them; those gone
   are left out */
TEST_F(MachineStripTest, UsedLatelyImagesResolveInTheMachinesFolder)
{
    QTemporaryDir dir;
    ASSERT_TRUE(QDir(dir.path()).mkdir(QStringLiteral("disks")));
    for (const char *name : { "disks/a.img", "disks/b.img" }) {
        QFile disk(dir.filePath(QLatin1String(name)));
        ASSERT_TRUE(disk.open(QIODevice::WriteOnly));
    }
    std::snprintf(usr_path, sizeof(usr_path), "%s/", qPrintable(dir.path()));
    char kept[3][MAX_IMAGE_PATH_LEN] = { "disks/a.img", "wp://disks/b.img", "disks/gone.img" };
    for (int i = 0; i < 3; i++)
        drives[0].image_history[i] = kept[i];

    const QStringList images = driveKind(QStringLiteral("floppy"))->history(0).images();
    for (char *&slot : drives[0].image_history)
        slot = nullptr;
    usr_path[0] = '\0';

    ASSERT_EQ(images.size(), 2) << qPrintable(images.join(QStringLiteral(", ")));
    EXPECT_EQ(QFileInfo(images.at(0)).canonicalFilePath(), QFileInfo(dir.filePath(QStringLiteral("disks/a.img"))).canonicalFilePath());
    EXPECT_TRUE(images.at(1).startsWith(QStringLiteral("wp://")));
    EXPECT_EQ(QFileInfo(images.at(1).mid(5)).canonicalFilePath(), QFileInfo(dir.filePath(QStringLiteral("disks/b.img"))).canonicalFilePath());
}

/* The image chooser starts where Preferences say: in the machine's folder,
   the folder Beigebox was started from, or the one used last */
TEST_F(MachineStripTest, ImageChooserStartsWherePreferencesSay)
{
    QTemporaryDir dir;
    std::snprintf(usr_path, sizeof(usr_path), "%s/", qPrintable(dir.path()));
    open_dir_usr_path = 1;
    EXPECT_EQ(QFileInfo(devices->imageFolder()).canonicalFilePath(), QFileInfo(dir.path()).canonicalFilePath());
    open_dir_usr_path = 2;
    EXPECT_EQ(devices->imageFolder(), QDir::currentPath());

    open_dir_usr_path = 0;
    EXPECT_EQ(devices->imageFolder(), QString());
    cassette_enable = 1;
    devices->refresh();
    const int row = devices->find(QStringLiteral("cassette:0"));
    ASSERT_GE(row, 0);
    devices->invoke(row, QStringLiteral("insert"), {
                                                       { QStringLiteral("file"), QUrl::fromLocalFile(QStringLiteral("/tapes/side a.cas")) }
    });
    EXPECT_EQ(devices->imageFolder(), QStringLiteral("/tapes"));
}

/* Fast forward plays no sound: the sound row greys, as the old icon did,
   and a mute still shows as one */
TEST_F(MachineStripTest, SoundGreysDuringFastForward)
{
    const int  row  = devices->find(QStringLiteral("sound"));
    const auto mark = [this, row] { return devices->row(row).value(QStringLiteral("mark")).toInt(); };
    ASSERT_GE(row, 0);
    EXPECT_EQ(mark(), int(Devices::NoMark));

    machine.setFastForward(true);
    EXPECT_EQ(mark(), int(Devices::Silenced));
    EXPECT_EQ(devices->row(row).value(QStringLiteral("status")).toString(), QStringLiteral("Silent"));

    devices->sound()->setMuted(true);
    EXPECT_EQ(mark(), int(Devices::Muted));
    devices->sound()->setMuted(false);
    EXPECT_EQ(mark(), int(Devices::Silenced));

    machine.setFastForward(false);
    EXPECT_EQ(mark(), int(Devices::NoMark));
}


/* A machine with nothing to start from, a hard disk without a boot record
   and no image in any drive, offers its first CD drive for an install
   disc, a floppy drive when it has no CD drive. Once an image is in, it
   restarts once, by itself, to start from it; it says so until that drive
   changes. */
TEST_F(MachineStripTest, NothingToStartFromOffersADriveAndRestartsOnceFromIt)
{
    QSignalSpy changed(devices, &Devices::startChanged);
    hdd[0].bus_type = HDD_BUS_IDE;
    stubs::bootRecords.insert(0, false);
    fdcinited          = 1;
    stubs::floppy.type = 1;
    devices->refresh();
    EXPECT_EQ(devices->startRow(), devices->find(QStringLiteral("floppy:0")));

    cdrom[0].bus_type  = CDROM_BUS_SCSI;
    other_scsi_present = 1;
    devices->refresh();
    const int cd = devices->find(QStringLiteral("cd:0"));
    ASSERT_GE(cd, 0);
    EXPECT_EQ(devices->startRow(), cd);
    EXPECT_GT(changed.count(), 0);
    EXPECT_FALSE(machine.calls.contains(QStringLiteral("restart")));

    // The disc goes in, from the menu, a drop or the manager: the hook
    // reads the strip again
    std::snprintf(cdrom[0].image_path, sizeof(cdrom[0].image_path), "%s", "/discs/win98.iso");
    devices->refresh();
    EXPECT_EQ(devices->startRow(), -1);
    EXPECT_EQ(machine.calls.count(QStringLiteral("restart")), 1);
    EXPECT_EQ(devices->restartedFrom(), devices->row(cd).value(QStringLiteral("label")).toString());
    devices->refresh();
    EXPECT_EQ(machine.calls.count(QStringLiteral("restart")), 1);

    // Out again, after the install: the disk starts now
    stubs::bootRecords.insert(0, true);
    cdrom[0].image_path[0] = '\0';
    devices->refresh();
    EXPECT_EQ(devices->startRow(), -1);
    EXPECT_EQ(devices->restartedFrom(), QString());
    EXPECT_EQ(machine.calls.count(QStringLiteral("restart")), 1);

    other_scsi_present = 0;
    fdcinited          = 0;
}

/* An image put in from the strip itself, by its menu, a drop or the
   Library's ask, restarts the machine as well */
TEST_F(MachineStripTest, AnImagePutInFromTheStripRestartsTheMachine)
{
    hdd[0].bus_type = HDD_BUS_IDE;
    stubs::bootRecords.insert(0, false);
    cdrom[0].bus_type  = CDROM_BUS_SCSI;
    other_scsi_present = 1;
    devices->refresh();
    const int cd = devices->find(QStringLiteral("cd:0"));
    ASSERT_EQ(devices->startRow(), cd);

    ASSERT_TRUE(devices->insert(cd, QUrl::fromLocalFile(QStringLiteral("/discs/win98.iso"))));
    EXPECT_EQ(devices->startRow(), -1);
    EXPECT_EQ(machine.calls.count(QStringLiteral("restart")), 1);
    cdrom[0].image_path[0] = '\0';
    other_scsi_present     = 0;
}

/* A disk the machine has not opened yet, as before its first reset, may
   start it: nothing is said until it can be read */
TEST_F(MachineStripTest, ADiskNotOpenedYetMayStartTheMachine)
{
    hdd[0].bus_type    = HDD_BUS_IDE;
    cdrom[0].bus_type  = CDROM_BUS_SCSI;
    other_scsi_present = 1;
    devices->refresh();
    EXPECT_EQ(devices->startRow(), -1);
    other_scsi_present = 0;
}

int
main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
