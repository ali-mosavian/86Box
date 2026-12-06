/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the machine's own media changes while the Qt Quick
 *          window runs it: the emulator's media callbacks, through the
 *          drive descriptors, on stand-in drives. What the drive does,
 *          what the machine and the device strip hear, and that the
 *          settings are saved.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_drives.hpp"
#include "qt_machine_host.hpp"
#include "machine_drives_stubs.hpp"
#include "qstring_print.hpp"

#include <gtest/gtest.h>

#include <QFile>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>

#include <cstring>

extern "C" {
#include <stdint.h>
#include <stdio.h>
#include <86box/86box.h>
#include <86box/config.h>
#include <86box/cdrom.h>
#include <86box/scsi_device.h>
#include <86box/rdisk.h>
#include <86box/mo.h>
#include <86box/scsi_tape.h>
#include <86box/md.h>
#include <86box/pcmcia.h>
#include <86box/plat.h>
#include <86box/ui.h>
}

namespace {

QString
tagged(const char *what, int tag)
{
    return QStringLiteral("%1 %2").arg(QLatin1String(what)).arg(tag, 0, 16);
}

class RecordingStrip final : public StripSink {
public:
    void devicesChanged() override { }
    void tipChanged(int) override { }
    void textChanged(const QString &) override { }
    void indicatorsChanged() override { }
    void mediaChanged(int tag, const QString &before) override { changes << qMakePair(tag, before); }

    QList<QPair<int, QString>> changes;
};

class StripHost final : public MachineHost {
public:
    int        box(int, const QString &, const QString &) override { return 0; }
    bool       confirmUnsupported(const ui_unsupported_hardware_t *, int, bool) override { return false; }
    void       wait(const QString &, int, int (*)(void *), void *) override { }
    void       blit(int, int, int, int, int) override { }
    void       resize(int, int, int) override { }
    void       monitorAdded(int) override { }
    void       monitorRemoved(int) override { }
    void       captureMouse(bool) override { }
    void       runStateChanged() override { }
    void       speedChanged() override { }
    void       hardResetCompleted() override { }
    void       poweredOff() override { }
    WId        windowId() const override { return 0; }
    StripSink *strip() override { return &recording; }

    RecordingStrip recording;
};

class MachineMediaTest : public testing::Test {
protected:
    void SetUp() override
    {
        stubs::reset();
        MachineHost::install(&host);
    }

    void TearDown() override { MachineHost::install(nullptr); }

    StripHost host;
};

}

TEST_F(MachineMediaTest, AGuestThatEjectsADiskLetsGoOfItsImage)
{
    rdisk_t disk {};
    rdisk_drives[0].priv     = &disk;
    rdisk_drives[0].bus_type = RDISK_BUS_ATAPI;
    strcpy(rdisk_drives[0].image_path, "zip.img");

    rdisk_eject(0);

    EXPECT_EQ(stubs::asked, QStringList({ "rdisk close", "rdisk insert", tagged("state", SB_RDISK) + " 1", tagged("tip", SB_RDISK) }));
    EXPECT_STREQ(rdisk_drives[0].image_path, "");
    ASSERT_EQ(host.recording.changes.size(), 1);
    EXPECT_EQ(host.recording.changes[0], qMakePair(int(SB_RDISK), QStringLiteral("zip.img")));
    EXPECT_EQ(stubs::saved, 1);
}

/* As on the widget window, the disk taken out for another stays among the
   used lately, so the user can go back to it */
TEST_F(MachineMediaTest, ADiskSwappedForAnotherStaysAmongTheUsedLately)
{
    /* Used lately leaves out files that are gone, so these are real */
    QTemporaryDir    dir;
    const QByteArray first  = dir.filePath(QStringLiteral("first.img")).toUtf8();
    QByteArray       second = dir.filePath(QStringLiteral("second.img")).toUtf8();
    QFile(QString::fromUtf8(first)).open(QIODevice::WriteOnly);
    QFile(QString::fromUtf8(second)).open(QIODevice::WriteOnly);

    char    kept[2][MAX_IMAGE_PATH_LEN] = {};
    rdisk_t disk {};
    disk.drv                         = &rdisk_drives[0];
    rdisk_drives[0].priv             = &disk;
    rdisk_drives[0].bus_type         = RDISK_BUS_ATAPI;
    rdisk_drives[0].image_history[0] = kept[0];
    rdisk_drives[0].image_history[1] = kept[1];
    strcpy(rdisk_drives[0].image_path, first.constData());

    rdisk_mount(0, second.data(), 0);

    EXPECT_STREQ(rdisk_drives[0].image_path, second.constData());
    EXPECT_STREQ(kept[0], second.constData());
    EXPECT_STREQ(kept[1], first.constData());
    rdisk_drives[0].image_history[0] = nullptr;
    rdisk_drives[0].image_history[1] = nullptr;
}

/* A PC Card socket's menu opens naming what is in it, as on the board:
   nothing, a card from the list, or a CompactFlash card's image */
TEST_F(MachineMediaTest, ASocketsMenuSaysWhatIsInIt)
{
    stubs::slotsActive    = true;
    stubs::cardNames      = { QString(), QStringLiteral("TRENDnet TE100-PC16"), QStringLiteral("CompactFlash") };
    stubs::cfType         = 2;
    const DriveKind *kind = driveKind(QStringLiteral("pccard"));
    ASSERT_NE(kind, nullptr);
    const auto header = [kind](int socket) { return kind->state(socket).first.value(0).toMap(); };

    pcmcia_card_type[0] = 0;
    EXPECT_EQ(header(0).value("kind").toString(), QStringLiteral("header"));
    EXPECT_EQ(header(0).value("text").toString(), QStringLiteral("PC Card socket 1"));
    EXPECT_EQ(header(0).value("subtext").toString(), QStringLiteral("Empty"));

    pcmcia_card_type[1] = 1;
    EXPECT_EQ(header(1).value("subtext").toString(), QStringLiteral("TRENDnet TE100-PC16"));

    pcmcia_card_type[0] = 2;
    stubs::cfImage      = QStringLiteral("/cards/cf-64mb.img");
    EXPECT_EQ(header(0).value("subtext").toString(), QStringLiteral("CompactFlash card, cf-64mb.img"));
    pcmcia_card_type[0] = 0;
    pcmcia_card_type[1] = 0;
}

TEST_F(MachineMediaTest, ADriveWithoutItsDeviceIsLeftAlone)
{
    mo_drives[1].priv     = nullptr;
    mo_drives[1].bus_type = MO_BUS_SCSI;
    strcpy(mo_drives[1].image_path, "disk.mo");

    mo_eject(1);

    EXPECT_FALSE(stubs::asked.contains(QStringLiteral("mo close")));
    EXPECT_FALSE(stubs::asked.contains(QStringLiteral("mo insert")));
    EXPECT_STREQ(mo_drives[1].image_path, "disk.mo");
}

TEST_F(MachineMediaTest, ACdromThatLetsGoOfItsImageTellsTheStrip)
{
    char slot[MAX_IMAGE_PATH_LEN] = {};
    cdrom[1].image_history[0]     = slot;
    cdrom[1].image_path[0]        = '\0';
    strcpy(cdrom[1].prev_image_path, "/games/game.iso");

    plat_cdrom_ui_update(1, 0);

    EXPECT_EQ(stubs::asked, QStringList({ tagged("state", SB_CDROM | 1) + " 1", tagged("tip", SB_CDROM | 1) }));
    ASSERT_EQ(host.recording.changes.size(), 1);
    EXPECT_EQ(host.recording.changes[0], qMakePair(int(SB_CDROM | 1), QStringLiteral("/games/game.iso")));
    // Among the used lately, which the emulator saves itself
    EXPECT_STREQ(slot, "/games/game.iso");
    EXPECT_EQ(stubs::saved, 0);
    cdrom[1].image_history[0] = nullptr;
}

TEST_F(MachineMediaTest, ATapeOnTheFloppyControllerGetsItsTapeBack)
{
    tape_drives[0].bus_type  = TAPE_BUS_FDC;
    tape_drives[0].read_only = 1;
    strcpy(tape_drives[0].image_path, "backup.tap");

    tape_reload(0);

    EXPECT_EQ(stubs::asked.value(0), QStringLiteral("tape mount 0 wp://backup.tap 1"));
    EXPECT_TRUE(stubs::asked.contains(tagged("wp", SB_TAPE) + " 1"));
    EXPECT_EQ(stubs::saved, 1);
}

TEST_F(MachineMediaTest, WithoutAHostTheDriveStillLetsGo)
{
    MachineHost::install(nullptr);
    md_t disk {};
    md_drives[0].priv     = &disk;
    md_drives[0].bus_type = 0;
    strcpy(md_drives[0].image_path, "album.md");

    md_eject(0);

    EXPECT_EQ(stubs::asked.value(0), QStringLiteral("md close"));
    EXPECT_FALSE(stubs::asked.contains(QStringLiteral("md insert")));
    EXPECT_STREQ(md_drives[0].image_path, "");
    EXPECT_EQ(stubs::saved, 1);
}
