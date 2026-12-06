/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          RendererWindow, what the old renderers and shader dialogs ask of
 *          the window they drew in, now that the Qt Widgets main window is
 *          gone. They keep building until the shader pipeline moves to the
 *          Qt Quick machine window; nothing creates one, so main_window
 *          stays null.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_RENDERERWINDOW_HPP
#define QT_RENDERERWINDOW_HPP

#include <QWidget>

class RendererWindow : public QWidget {
    Q_OBJECT

public:
    using QWidget::QWidget;

    /* A message box by the emulator's MBX_* flags, as ui_msgbox_header
       shows it */
    void    showMessage(int flags, const QString &header, const QString &message, bool richText);
    QString getTitle() const;
    /* The renderers take their options again on their next frame */
    void reloadAllRenderers();

    bool reloadRenderers = false;
};

extern RendererWindow *main_window;

#endif
