/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of MachineMedia, the machine's own media changes while
 *          the Qt Quick window runs it, on stand-in drives: what the drive
 *          does, what the machine and the device strip hear, and that the
 *          settings are saved.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_host.hpp"
#include "qt_machine_media.hpp"

#include <gtest/gtest.h>

#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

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
#include <86box/ui.h>
}

namespace {

/* What the stand-in drives and hooks were asked, in order */
QStringList asked;
int         saved = 0;

QString
tagged(const char *what, int tag)
{
    return QStringLiteral("%1 %2").arg(QLatin1String(what)).arg(tag, 0, 16);
}

}

extern "C" {
rdisk_drive_t rdisk_drives[RDISK_NUM];
mo_drive_t    mo_drives[MO_NUM];
tape_drive_t  tape_drives[TAPE_NUM];
md_drive_t    md_drives[MD_NUM];
cdrom_t       cdrom[CDROM_NUM];

void
rdisk_disk_close(const rdisk_t *)
{
    asked << QStringLiteral("rdisk close");
}

void
rdisk_disk_reload(const rdisk_t *)
{
    asked << QStringLiteral("rdisk reload");
}

void
rdisk_insert(rdisk_t *)
{
    asked << QStringLiteral("rdisk insert");
}

void
mo_disk_close(const mo_t *)
{
    asked << QStringLiteral("mo close");
}

void
mo_disk_reload(const mo_t *)
{
    asked << QStringLiteral("mo reload");
}

void
mo_insert(mo_t *)
{
    asked << QStringLiteral("mo insert");
}

void
tape_disk_close(const tape_t *)
{
    asked << QStringLiteral("tape close");
}

void
tape_disk_reload(const tape_t *)
{
    asked << QStringLiteral("tape reload");
}

void
tape_insert(tape_t *)
{
    asked << QStringLiteral("tape insert");
}

void
md_disk_close(const md_t *)
{
    asked << QStringLiteral("md close");
}

void
md_disk_reload(const md_t *)
{
    asked << QStringLiteral("md reload");
}

void
md_insert(md_t *)
{
    asked << QStringLiteral("md insert");
}

int
tape_drive_mount(int i, const char *path, int read_only)
{
    asked << QStringLiteral("tape mount %1 %2 %3").arg(i).arg(QString::fromUtf8(path)).arg(read_only);
    return 0;
}

void
tape_drive_eject(int i)
{
    asked << QStringLiteral("tape eject %1").arg(i);
}

void
config_save(void)
{
    ++saved;
}

void
ui_sb_update_icon_state(int tag, int state)
{
    asked << tagged("state", tag) + QStringLiteral(" %1").arg(state);
}

void
ui_sb_update_icon_wp(int tag, int state)
{
    asked << tagged("wp", tag) + QStringLiteral(" %1").arg(state);
}

void
ui_sb_update_tip(int tag)
{
    asked << tagged("tip", tag);
}
}

namespace {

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
        asked.clear();
        saved = 0;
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

    MachineMedia::rdiskEject(0);

    EXPECT_EQ(asked, QStringList({ "rdisk close", "rdisk insert", tagged("state", SB_RDISK) + " 1", tagged("tip", SB_RDISK) }));
    EXPECT_STREQ(rdisk_drives[0].image_path, "");
    ASSERT_EQ(host.recording.changes.size(), 1);
    EXPECT_EQ(host.recording.changes[0], qMakePair(int(SB_RDISK), QStringLiteral("zip.img")));
    EXPECT_EQ(saved, 1);
}

TEST_F(MachineMediaTest, ADriveWithoutItsDeviceIsLeftAlone)
{
    mo_drives[1].priv = nullptr;
    strcpy(mo_drives[1].image_path, "disk.mo");

    MachineMedia::moEject(1);

    EXPECT_TRUE(asked.isEmpty());
    EXPECT_STREQ(mo_drives[1].image_path, "disk.mo");
    EXPECT_EQ(saved, 0);
}

TEST_F(MachineMediaTest, ACdromThatLetsGoOfItsImageTellsTheStrip)
{
    cdrom[1].image_path[0] = '\0';
    strcpy(cdrom[1].prev_image_path, "game.iso");

    MachineMedia::cdromChanged(1);

    EXPECT_EQ(asked, QStringList({ tagged("state", SB_CDROM | 1) + " 1", tagged("tip", SB_CDROM | 1) }));
    ASSERT_EQ(host.recording.changes.size(), 1);
    EXPECT_EQ(host.recording.changes[0], qMakePair(int(SB_CDROM | 1), QStringLiteral("game.iso")));
    // The emulator saves the settings itself
    EXPECT_EQ(saved, 0);
}

TEST_F(MachineMediaTest, ATapeOnTheFloppyControllerGetsItsTapeBack)
{
    tape_drives[0].bus_type  = TAPE_BUS_FDC;
    tape_drives[0].read_only = 1;
    strcpy(tape_drives[0].image_path, "backup.tap");

    MachineMedia::tapeReload(0);

    EXPECT_EQ(asked.value(0), QStringLiteral("tape mount 0 wp://backup.tap 1"));
    EXPECT_TRUE(asked.contains(tagged("wp", SB_TAPE) + " 1"));
    EXPECT_EQ(saved, 1);
}

TEST_F(MachineMediaTest, WithoutAHostTheDriveStillLetsGo)
{
    MachineHost::install(nullptr);
    md_t disk {};
    md_drives[0].priv     = &disk;
    md_drives[0].bus_type = 0;
    strcpy(md_drives[0].image_path, "album.md");

    MachineMedia::mdEject(0);

    EXPECT_EQ(asked.value(0), QStringLiteral("md close"));
    EXPECT_FALSE(asked.contains(QStringLiteral("md insert")));
    EXPECT_STREQ(md_drives[0].image_path, "");
    EXPECT_EQ(saved, 1);
}
