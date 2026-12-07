/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          GuestScreen, the item that shows a guest monitor's frames,
 *          placed by ScreenFit and drawn by a ScreenPipeline through the
 *          machine's ScreenEffects, and hands the keys and the pointer
 *          aimed at it to GuestInput. The machine's windows show their
 *          screens with it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_GUESTSCREEN_HPP
#define QT_QUICK_GUESTSCREEN_HPP

#include <QElapsedTimer>
#include <QPointer>
#include <QQuickItem>
#include <QRectF>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include "qt_quick_framepace.hpp"
#include "qt_quick_framesource.hpp"
#include "qt_quick_guestinput.hpp"
#include "qt_quick_screeneffects.hpp"
#include "qt_quick_screenfit.hpp"

class ScreenPresents;

/* Shows the frames of a FrameSource. The picture fills the item as fill
   and shape say; the item's smooth decides whether it is scaled smooth or
   sharp. Nothing is drawn around it: put it on black. */
class GuestScreen : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(FrameSource *source READ source WRITE setSource NOTIFY sourceChanged)
    Q_PROPERTY(GuestInput *input READ input WRITE setInput NOTIFY inputChanged)
    /* The effects the picture is drawn through, where the pipeline can */
    Q_PROPERTY(ScreenEffects *effects READ effects WRITE setEffects NOTIFY effectsChanged)
    Q_PROPERTY(ScreenFit::Fill fill READ fill WRITE setFill NOTIFY fillChanged)
    /* The width over the height to keep, or 0 for the picture's own */
    Q_PROPERTY(qreal shape READ shape WRITE setShape NOTIFY shapeChanged)
    /* How many device pixels larger than the picture the item may be and
       still show it at its own size; see ScreenFit::place() */
    Q_PROPERTY(int snap READ snap WRITE setSnap NOTIFY snapChanged)
    /* The largest the picture's room may be, centred in the item, or empty
       for all of it; see ScreenFit::place() */
    Q_PROPERTY(QSizeF largest READ largest WRITE setLargest NOTIFY largestChanged)
    /* Where the picture is drawn, in the item */
    Q_PROPERTY(QRectF pictureRect READ pictureRect NOTIFY pictureRectChanged)
    /* At most this many new frames a second, or 0 for each as it comes */
    Q_PROPERTY(int framesPerSecond READ framesPerSecond WRITE setFramesPerSecond NOTIFY framesPerSecondChanged)
    /* Whether the window's update for a new frame is sent as soon as the
       frame is shown, instead of when the window's system sends it; while
       the screen has yet to show the last frame (qt_quick_screenpresents),
       new ones are held. For a system that sends the update on the
       display's refresh and skips it once sent (qt_quick_windowupdate). */
    Q_PROPERTY(bool drawsAtOnce READ drawsAtOnce WRITE setDrawsAtOnce NOTIFY drawsAtOnceChanged)

public:
    explicit GuestScreen(QQuickItem *parent = nullptr);

    FrameSource    *source() const { return frames; }
    void            setSource(FrameSource *source);
    GuestInput     *input() const { return guestInput; }
    void            setInput(GuestInput *input);
    ScreenEffects  *effects() const { return screenEffects; }
    void            setEffects(ScreenEffects *effects);
    ScreenFit::Fill fill() const { return fillMode; }
    void            setFill(ScreenFit::Fill fill);
    qreal           shape() const { return shapeRatio; }
    void            setShape(qreal shape);
    int             snap() const { return snapPixels; }
    void            setSnap(int snap);
    QSizeF          largest() const { return largestRoom; }
    void            setLargest(const QSizeF &largest);
    QRectF          pictureRect() const { return picture; }
    int             framesPerSecond() const { return pace.framesPerSecond(); }
    void            setFramesPerSecond(int framesPerSecond);
    bool            drawsAtOnce() const { return atOnce; }
    void            setDrawsAtOnce(bool drawsAtOnce);

    /* The newest frame scaled and placed as the item draws it */
    Q_INVOKABLE QImage grabPicture();

signals:
    void sourceChanged();
    void inputChanged();
    void effectsChanged();
    void fillChanged();
    void shapeChanged();
    void snapChanged();
    void largestChanged();
    void pictureRectChanged();
    void framesPerSecondChanged();
    void drawsAtOnceChanged();

protected:
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *data) override;
    void     geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;
    void     itemChange(ItemChange change, const ItemChangeData &value) override;
    bool     event(QEvent *event) override;
    void     keyPressEvent(QKeyEvent *event) override;
    void     keyReleaseEvent(QKeyEvent *event) override;
    void     focusOutEvent(QFocusEvent *event) override;
    void     mousePressEvent(QMouseEvent *event) override;
    void     mouseReleaseEvent(QMouseEvent *event) override;
    void     mouseMoveEvent(QMouseEvent *event) override;
    void     hoverEnterEvent(QHoverEvent *event) override;
    void     hoverMoveEvent(QHoverEvent *event) override;
    void     hoverLeaveEvent(QHoverEvent *event) override;
    void     wheelEvent(QWheelEvent *event) override;

private:
    qreal pixelRatio() const;
    /* Where a frame of that size goes, in the item */
    QRectF placeFrame(const QSize &frame) const;
    void   replace();
    /* A new frame is there: shown now, or when the pace allows */
    void   frameArrived();
    /* The newest frame is drawn, or held while the screen is behind */
    void   showFrame();
    void   drawFrame();
    /* Whether the window's last frame has yet to reach the screen */
    bool   screenBehind();
    void   screenCaughtUp();
    void   answerPicture(int tag);
    bool   sendPointer(GuestPointer::Kind kind, const QPointF &at, Qt::MouseButton button,
                       Qt::MouseButtons buttons, Qt::KeyboardModifiers modifiers);

    QPointer<FrameSource> frames;
    QPointer<GuestInput>  guestInput;
    /* The window's, while drawn at once */
    QPointer<ScreenPresents> presents;
    QPointer<ScreenEffects>  screenEffects;
    ScreenFit::Fill       fillMode   = ScreenFit::Stretch;
    qreal                 shapeRatio = 0;
    int                   snapPixels = 0;
    QSizeF                largestRoom;
    QRectF                picture;
    FramePace             pace;
    QElapsedTimer         clock;
    QTimer                paceTimer;
    /* Running while a new frame is held for the screen */
    QTimer                heldFrame;
    bool                  atOnce = false;
};

#endif
