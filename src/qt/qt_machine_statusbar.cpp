/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The emulator's status bar hooks, for the device strip: a
 *          machine whose devices changed has them read again, and the
 *          emulator's words go to the line beside the strip. The hooks
 *          come from any thread; the work is done on the listener's. The
 *          light hooks are the indicators in indicator.c, which the strip
 *          reads.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_statusbar.hpp"

#include <QMetaObject>
#include <QObject>
#include <QString>

#include <atomic>

extern "C" {
#include <86box/86box.h>
#include <86box/plat.h>
#include <86box/ui.h>
}

namespace {

std::atomic<QObject *> listener { nullptr };

void
refresh()
{
    if (QObject *devices = listener.load())
        QMetaObject::invokeMethod(devices, "refresh", Qt::QueuedConnection);
}

void
showText(const char *source, const char *text)
{
    if (QObject *devices = listener.load())
        QMetaObject::invokeMethod(devices, "setEmulatorText", Qt::QueuedConnection, Q_ARG(QString, QString::fromLatin1(source)),
                                  Q_ARG(QString, text ? QString::fromUtf8(text) : QString()));
}

} // namespace

void
machineStatusListen(QObject *devices)
{
    listener = devices;
}

extern "C" {

void
ui_sb_update_panes(void)
{
    refresh();
}

void
ui_sb_update_tip(int)
{
    refresh();
}

/* The words show as they come */
void
ui_sb_update_text(void)
{
}

void
ui_sb_set_text(char *str)
{
    showText("text", str);
}

void
ui_sb_bugui(char *str)
{
    showText("bugui", str);
}

void
ui_sb_mt32lcd(char *str)
{
    showText("mt32", str);
}

void
ui_sb_set_ready(int ready)
{
    if (ready == 0) {
        ui_sb_bugui(nullptr);
        ui_sb_set_text(nullptr);
    } else {
        refresh();
    }
}
}
