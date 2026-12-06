/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          RendererWindow, the old renderers' window; see
 *          qt_rendererwindow.hpp. Also the screen a widget is on, which only
 *          they ask for.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_rendererwindow.hpp"
#include "qt_util.hpp"

#include <QScreen>

extern "C" {
#include <86box/ui.h>
}

RendererWindow *main_window = nullptr;

void
RendererWindow::showMessage(int flags, const QString &header, const QString &message, bool)
{
    QByteArray headerText  = header.toUtf8();
    QByteArray messageText = message.toUtf8();
    ui_msgbox_header(flags, headerText.data(), messageText.data());
}

QString
RendererWindow::getTitle() const
{
    return windowTitle();
}

void
RendererWindow::reloadAllRenderers()
{
    reloadRenderers = true;
}

namespace util {
QScreen *
screenOfWidget(QWidget *widget)
{
    return widget->screen();
}
}
