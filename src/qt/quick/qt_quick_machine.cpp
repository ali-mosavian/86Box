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
MachineScreen::setPlacing(ScreenFit::Fill fill, qreal ratio, int snap, bool keepsSize)
{
    if (fillMode == fill && shapeRatio == ratio && snapPixels == snap && keepsWanted == keepsSize)
        return;
    fillMode    = fill;
    shapeRatio  = ratio;
    snapPixels  = snap;
    keepsWanted = keepsSize;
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
    scaleTo(scale);
    emit sizePicked();
}

void
MachineScreen::fitWindow()
{
    fitToWindow();
    emit sizePicked();
}

void
MachineScreen::setExactSize(int width, int height, bool locked)
{
    sizeExactly(width, height, locked);
    emit sizePicked();
}

void
MachineScreen::scaleTo(int scale)
{
    showSizing(Scaled, scale, exact, false);
}

void
MachineScreen::fitToWindow()
{
    showSizing(FitWindow, scaleStep, exact, true);
}

void
MachineScreen::sizeExactly(int width, int height, bool locked)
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
MachineScreen::showFrames(int framesPerSecond, bool drawsAtOnce)
{
    if ((perSecond == framesPerSecond) && (atOnce == drawsAtOnce))
        return;
    perSecond = framesPerSecond;
    atOnce    = drawsAtOnce;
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

void
Machine::restart()
{
    pressResetButton();
    if (asked) {
        asked = false;
        emit powerAskedChanged();
    }
}

void
Machine::shutDown()
{
    pressPowerButton();
    if (!asked) {
        asked = true;
        emit powerAskedChanged();
    }
}
