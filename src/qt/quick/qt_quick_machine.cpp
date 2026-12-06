/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Machine and MachineScreen: what every machine shares, whatever
 *          runs it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_machine.hpp"

MachineScreen::MachineScreen(int index, FrameSource *frames, QObject *parent)
    : QObject(parent)
    , number(index)
    , source(frames)
    , isShown(index == 0)
{
    if (source)
        connect(source, &FrameSource::sizeChanged, this, &MachineScreen::sizeChanged, Qt::QueuedConnection);
}

void
MachineScreen::setShown(bool shown)
{
    if (isShown == shown || number == 0)
        return;
    isShown = shown;
    emit shownChanged();
}

void
MachineScreen::setFullScreen(bool fullScreen)
{
    if (isFullScreen == fullScreen)
        return;
    isFullScreen = fullScreen;
    emit fullScreenChanged();
}

void
MachineScreen::setMaximized(bool maximized)
{
    if (isMaximized == maximized)
        return;
    isMaximized = maximized;
    emit maximizedChanged();
}

void
MachineScreen::setCard(const QString &card)
{
    if (cardName == card)
        return;
    cardName = card;
    emit cardChanged();
}

void
MachineScreen::setWantedSize(const QSize &size)
{
    if (wanted == size)
        return;
    wanted = size;
    emit wantedSizeChanged();
}

void
MachineScreen::setPlacing(ScreenFit::Fill fill, qreal ratio, int snap)
{
    if (fillMode == fill && shapeRatio == ratio && snapPixels == snap)
        return;
    fillMode   = fill;
    shapeRatio = ratio;
    snapPixels = snap;
    emit placingChanged();
}

void
MachineScreen::setSmooth(bool smooth)
{
    showPicture(smooth, shapeMode, monitorShapeText);
}

void
MachineScreen::setShape(Shape shape)
{
    showPicture(isSmooth, shape, monitorShapeText);
}

void
MachineScreen::setScale(int scale)
{
    showSizing(Scaled, scale, exact, false);
}

void
MachineScreen::fitWindow()
{
    showSizing(FitWindow, scaleStep, exact, true);
}

void
MachineScreen::setExactSize(int width, int height, bool locked)
{
    showSizing(Exact, scaleStep, QSize(width, height), !locked);
}

void
MachineScreen::showSizing(Sizing sizing, int scale, const QSize &exactSize, bool resizable)
{
    if (sizingMode == sizing && scaleStep == scale && exact == exactSize && isResizable == resizable)
        return;
    sizingMode  = sizing;
    scaleStep   = scale;
    exact       = exactSize;
    isResizable = resizable;
    emit sizingChanged();
}

void
MachineScreen::showPicture(bool smooth, Shape shape, const QString &monitorShape)
{
    if (isSmooth == smooth && shapeMode == shape && monitorShapeText == monitorShape)
        return;
    isSmooth         = smooth;
    shapeMode        = shape;
    monitorShapeText = monitorShape;
    emit pictureChanged();
}

void
MachineScreen::setRate(const QString &rate)
{
    if (rateText == rate)
        return;
    rateText = rate;
    emit rateChanged();
}

Machine::Machine(QObject *parent)
    : QObject(parent)
{
}

QVariantList
Machine::keyCombinations() const
{
    const auto combination = [](const char *name, const QString &text) {
        return QVariantMap {
            { QStringLiteral("name"), QString::fromLatin1(name) },
            { QStringLiteral("text"), text                      }
        };
    };
    return { combination("ctrl_alt_del", QStringLiteral("Ctrl+Alt+Del")),
             combination("ctrl_alt_esc", QStringLiteral("Ctrl+Alt+Esc")),
             combination("alt_tab", QStringLiteral("Alt+Tab")),
             combination("alt_f4", QStringLiteral("Alt+F4")),
             combination("alt_enter", QStringLiteral("Alt+Enter")),
             combination("print_screen", tr("Print Screen")) };
}
