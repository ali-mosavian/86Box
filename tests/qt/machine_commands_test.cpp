/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the emulator's 21 bindings as a machine's window
 *          takes them: its own commands' keys, with the Library's left to
 *          the program in the machine.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include <QKeyEvent>
#include <QStringList>

#include "qt_machine_shortcuts.hpp"

extern "C" {
#include <86box/86box.h>
}

namespace {

QStringList
names(const QList<Accelerator> &table)
{
    QStringList list;
    for (const Accelerator &accelerator : table)
        list << accelerator.name;
    return list;
}

}

TEST(MachineCommands, TheWindowTakesItsOwnBindingsOnly)
{
    const QList<Accelerator> table = MachineShortcuts::machineWindowTable(def_acc_keys, NUM_ACCELS);

    QStringList own;
    for (const accelKey &binding : def_acc_keys)
        if (binding.where == ACCEL_MACHINE_WINDOW)
            own << QString::fromUtf8(binding.name);
    EXPECT_EQ(own.size(), NUM_ACCELS - 3);
    EXPECT_EQ(names(table).join(", ").toStdString(), own.join(", ").toStdString());
}

TEST(MachineCommands, TheLibrarysKeysGiveNoCommand)
{
    const MachineShortcuts shortcuts(MachineShortcuts::machineWindowTable(def_acc_keys, NUM_ACCELS));

    // Ctrl with K, E and Page Down
    for (const int key : { Qt::Key_K, Qt::Key_E, Qt::Key_PageDown }) {
        const QKeyEvent press(QEvent::KeyPress, key, Qt::ControlModifier);
        EXPECT_EQ(shortcuts.command(&press).toStdString(), "") << key;
    }
    const QKeyEvent pause(QEvent::KeyPress, Qt::Key_P, Qt::ControlModifier | Qt::ShiftModifier);
    EXPECT_EQ(shortcuts.command(&pause).toStdString(), "pause");

    const QVariantMap shown = shortcuts.shown();
    for (const char *name : { "command_palette", "change_hardware", "next_disk" })
        EXPECT_FALSE(shown.contains(QLatin1String(name))) << name;
}
