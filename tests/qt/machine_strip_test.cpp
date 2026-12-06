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
#include "qt_machine_devices.hpp"
#include "qt_machine_strip.hpp"

#include <QCoreApplication>
#include <QGuiApplication>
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
#include <86box/indicator.h>
#include <86box/sound.h>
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

int
main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
