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
#include <QMap>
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

/* The keys every command has until the user sets others, as the All
   shortcuts list was approved: Ctrl reads as Command on macOS. Keys the
   list leaves "Not set" are none, and a command the list does not have is
   none of the app's. Mute has none: Ctrl M is the guest's, Enter to DOS
   programs and a WordStar key. */
TEST(MachineCommands, TheDefaultsAreTheApprovedKeys)
{
    const QMap<QString, QString> approved = {
        { "fullscreen",           "Ctrl+Alt+Return" },
        { "toggle_ui_fullscreen", "Ctrl+Alt+M"      },
        { "pause",                "Ctrl+Alt+P"      },
        { "release_mouse",        "Ctrl+End"        },
        { "send_ctrl_alt_del",    "Ctrl+Alt+Home"   },
        { "send_ctrl_alt_esc",    ""                },
        { "screenshot",           "Ctrl+F11"        },
        { "raw_screenshot",       "Ctrl+Shift+F11"  },
        { "copy_screenshot",      ""                },
        { "copy_raw_screenshot",  ""                },
        { "paste_as_typing",      "Ctrl+Shift+V"    },
        { "hard_reset",           ""                },
        { "mute",                 ""                },
        { "fast_forward",         "Ctrl+F12"        },
        { "force_interpretation", ""                },
        { "nmi",                  ""                },
        { "exit",                 ""                },
        { "next_disk",            "Ctrl+PgDown"     },
        { "command_palette",      "Ctrl+K"          },
        { "change_hardware",      "Ctrl+E"          },
    };
    int found = 0;
    for (const accelKey &binding : def_acc_keys) {
        const QString name = QString::fromUtf8(binding.name);
        EXPECT_TRUE(approved.contains(name)) << binding.name << " is not on the list";
        if (approved.contains(name)) {
            found++;
            EXPECT_EQ(QKeySequence(QString::fromUtf8(binding.seq)), QKeySequence(approved.value(name))) << binding.name << " has " << binding.seq;
        }
    }
    EXPECT_EQ(found, approved.size());
}

TEST(MachineCommands, TheWindowTakesItsOwnBindingsOnly)
{
    const QList<Accelerator> table = MachineShortcuts::machineWindowTable(def_acc_keys, NUM_ACCELS, Host::System::Other);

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
    const QKeyEvent pause(QEvent::KeyPress, Qt::Key_P, Qt::ControlModifier | Qt::AltModifier);
    EXPECT_EQ(shortcuts.command(&pause).toStdString(), "pause");

    const QVariantMap shown = shortcuts.shown();
    for (const char *name : { "command_palette", "change_hardware", "next_disk" })
        EXPECT_FALSE(shown.contains(QLatin1String(name))) << name;
}

/* macOS's own key for full screen, Control Command F, works in a machine's
   window as in any Mac app, besides the keys the user set, which stay the
   ones shown */
TEST(MachineCommands, MacOSsOwnFullScreenKeyWorksToo)
{
    // Qt's Control is the Command key on macOS, and its Meta the Control key
    const QKeyEvent own(QEvent::KeyPress, Qt::Key_F, Qt::ControlModifier | Qt::MetaModifier);
    const QKeyEvent set(QEvent::KeyPress, Qt::Key_Return, Qt::ControlModifier | Qt::AltModifier);
    const QString   setShown = MachineShortcuts::text(QKeySequence(QStringLiteral("Ctrl+Alt+Return")));

    const MachineShortcuts mac(MachineShortcuts::machineWindowTable(def_acc_keys, NUM_ACCELS, Host::System::MacOS));
    EXPECT_EQ(mac.command(&own).toStdString(), "fullscreen");
    EXPECT_EQ(mac.command(&set).toStdString(), "fullscreen");
    EXPECT_EQ(mac.shown(QStringLiteral("fullscreen")), setShown);
    EXPECT_EQ(mac.shown().value(QStringLiteral("fullscreen")).toString(), setShown);

    for (const Host::System system : { Host::System::Windows, Host::System::Other }) {
        const MachineShortcuts other(MachineShortcuts::machineWindowTable(def_acc_keys, NUM_ACCELS, system));
        EXPECT_EQ(other.command(&own).toStdString(), "") << int(system);
    }
}

/* Keys the user gave another command keep it */
TEST(MachineCommands, TheUsersKeysComeBeforeTheSystems)
{
    const accelKey table[] = {
        { "pause",      "Pause",       "Meta+Ctrl+F",   ACCEL_MACHINE_WINDOW },
        { "fullscreen", "Full screen", "Ctrl+Alt+PgUp", ACCEL_MACHINE_WINDOW },
    };
    const MachineShortcuts mac(MachineShortcuts::machineWindowTable(table, 2, Host::System::MacOS));
    const QKeyEvent        own(QEvent::KeyPress, Qt::Key_F, Qt::ControlModifier | Qt::MetaModifier);
    EXPECT_EQ(mac.command(&own).toStdString(), "pause");
}

/* Menus the system draws, as the macOS menu bar, get each command's first
   keys in Qt's portable text: the user's before the system's, and none for
   the Library's commands */
TEST(MachineCommands, SystemMenusGetTheKeysTheUserSet)
{
    const MachineShortcuts mac(MachineShortcuts::machineWindowTable(def_acc_keys, NUM_ACCELS, Host::System::MacOS));
    const QVariantMap      keys = mac.sequences();
    EXPECT_EQ(keys.value(QStringLiteral("fullscreen")).toString().toStdString(), "Ctrl+Alt+Return");
    EXPECT_EQ(keys.value(QStringLiteral("pause")).toString().toStdString(), "Ctrl+Alt+P");
    EXPECT_EQ(keys.value(QStringLiteral("send_ctrl_alt_del")).toString().toStdString(), "Ctrl+Alt+Home");
    for (const char *name : { "command_palette", "change_hardware", "next_disk" })
        EXPECT_FALSE(keys.contains(QLatin1String(name))) << name;
}
