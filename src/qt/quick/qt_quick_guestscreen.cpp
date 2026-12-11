/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          GuestScreen: placing and drawing a monitor's frames, and passing
 *          on the input aimed at them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_guestscreen.hpp"

#include <QKeyEvent>
#include <QQuickWindow>
#include <QSGImageNode>
#include <QSGRendererInterface>
#include <QSGTransformNode>

#include <cmath>
#include <memory>

#include "qt_quick_lagmeter.hpp"
#include "qt_quick_screenpipeline.hpp"
#include "qt_quick_screenpresents.hpp"
#include "qt_quick_windowupdate.hpp"

namespace {

/* How long a new frame is held at most while the screen has yet to show the
   last, in milliseconds: three refreshes of a 60 Hz display */
constexpr int heldAtMost = 50;

/* The node that draws the picture: it owns the pipeline, so both go
   together on the render thread. A transform node, as the software
   renderer places a child added later by its parent's state, which it keeps
   for transform nodes and not for plain ones. */
class ScreenNode : public QSGTransformNode {
public:
    explicit ScreenNode(QQuickWindow *window)
        : pipeline(ScreenPipeline::make(window->rendererInterface()->graphicsApi()))
    {
    }

    std::unique_ptr<ScreenPipeline> pipeline;
    QSGImageNode                   *image = nullptr;
    qint64                          shown = 0;
};
}

GuestScreen::GuestScreen(QQuickItem *parent)
    : QQuickItem(parent)
{
    setFlag(ItemHasContents);
    setAcceptedMouseButtons(Qt::AllButtons);
    setAcceptHoverEvents(true);
    setActiveFocusOnTab(true);
    connect(this, &QQuickItem::smoothChanged, this, &QQuickItem::update);
    clock.start();
    paceTimer.setSingleShot(true);
    connect(&paceTimer, &QTimer::timeout, this, &GuestScreen::showFrame);
    heldFrame.setSingleShot(true);
    heldFrame.setInterval(heldAtMost);
    connect(&heldFrame, &QTimer::timeout, this, &GuestScreen::drawFrame);
}

void
GuestScreen::setFramesPerSecond(int framesPerSecond)
{
    if (pace.framesPerSecond() == std::max(framesPerSecond, 0))
        return;
    pace.setFramesPerSecond(framesPerSecond);
    emit framesPerSecondChanged();
}

void
GuestScreen::setDrawsAtOnce(bool drawsAtOnce)
{
    if (atOnce == drawsAtOnce)
        return;
    atOnce = drawsAtOnce;
    emit drawsAtOnceChanged();
}

void
GuestScreen::frameArrived()
{
    const qint64 wait = pace.wait(clock.elapsed());
    if (!wait)
        showFrame();
    else if (!paceTimer.isActive())
        paceTimer.start(int(wait));
}

void
GuestScreen::showFrame()
{
    if (LagMeter *meter = LagMeter::active(); meter && window() && meter->watches(frames))
        meter->watchWindow(window());
    /* While the screen has yet to show the last frame, new ones are held
       and the newest is drawn as it catches up: drawn at once or at the
       window's own update, frames would queue for a busy display. Should
       the system never tell, the newest is drawn after a while anyway. */
    if (atOnce && screenBehind()) {
        if (!heldFrame.isActive())
            heldFrame.start();
        return;
    }
    drawFrame();
}

void
GuestScreen::drawFrame()
{
    heldFrame.stop();
    pace.shown(clock.elapsed());
    update();
    if (atOnce)
        WindowUpdate::sendNow(window());
}

bool
GuestScreen::screenBehind()
{
    QQuickWindow *shownIn = window();
    if (!shownIn)
        return false;
    if (!presents || (presents->parent() != shownIn)) {
        if (presents)
            disconnect(presents, nullptr, this, nullptr);
        presents = ScreenPresents::of(shownIn);
        connect(presents, &ScreenPresents::caughtUp, this, &GuestScreen::screenCaughtUp);
    }
    return presents->behind();
}

void
GuestScreen::screenCaughtUp()
{
    if (heldFrame.isActive())
        drawFrame();
}

void
GuestScreen::setSource(FrameSource *source)
{
    if (frames == source)
        return;
    if (frames)
        disconnect(frames, nullptr, this, nullptr);
    frames = source;
    if (frames) {
        /* frameReady comes on the emulator's thread; update() is for this one */
        connect(frames, &FrameSource::frameReady, this, &GuestScreen::frameArrived, Qt::QueuedConnection);
        connect(frames, &FrameSource::sizeChanged, this, &GuestScreen::replace, Qt::QueuedConnection);
        connect(frames, &FrameSource::pictureWanted, this, &GuestScreen::answerPicture);
    }
    replace();
    update();
    emit sourceChanged();
}

void
GuestScreen::setInput(GuestInput *input)
{
    if (guestInput == input)
        return;
    guestInput = input;
    emit inputChanged();
}

void
GuestScreen::setEffects(ScreenEffects *effects)
{
    if (screenEffects == effects)
        return;
    if (screenEffects)
        disconnect(screenEffects, nullptr, this, nullptr);
    screenEffects = effects;
    if (screenEffects)
        connect(screenEffects, &ScreenEffects::chainChanged, this, &QQuickItem::update);
    update();
    emit effectsChanged();
}

void
GuestScreen::setFill(ScreenFit::Fill fill)
{
    if (fillMode == fill)
        return;
    fillMode = fill;
    replace();
    emit fillChanged();
}

void
GuestScreen::setShape(qreal shape)
{
    if (qFuzzyCompare(shapeRatio, shape))
        return;
    shapeRatio = shape;
    replace();
    emit shapeChanged();
}

void
GuestScreen::setSnap(int snap)
{
    if (snapPixels == snap)
        return;
    snapPixels = snap;
    replace();
    emit snapChanged();
}

void
GuestScreen::setLargest(const QSizeF &largest)
{
    if (largestRoom == largest)
        return;
    largestRoom = largest;
    replace();
    emit largestChanged();
}

qreal
GuestScreen::pixelRatio() const
{
    return window() ? window()->effectiveDevicePixelRatio() : 1.0;
}

QRectF
GuestScreen::placeFrame(const QSize &frame) const
{
    const qreal ratio = pixelRatio();
    const QSize area(int(std::round(width() * ratio)), int(std::round(height() * ratio)));
    const QSize largest(int(std::round(largestRoom.width() * ratio)), int(std::round(largestRoom.height() * ratio)));
    const QRect placed = ScreenFit::place(area, frame, fillMode, shapeRatio, snapPixels, largest);
    return QRectF(placed.x() / ratio, placed.y() / ratio, placed.width() / ratio, placed.height() / ratio);
}

void
GuestScreen::replace()
{
    const QRectF placed = frames ? placeFrame(frames->size()) : QRectF();
    if (placed != picture) {
        picture = placed;
        update();
        emit pictureRectChanged();
    }
    if (frames && !picture.isEmpty())
        frames->setShownSize(picture.size());
}

QImage
GuestScreen::grabPicture()
{
    if (!frames)
        return {};
    const QImage frame = frames->frame();
    if (frame.isNull())
        return frame;
    const QRectF placed = placeFrame(frame.size());
    const qreal  ratio  = pixelRatio();
    const QSize  size(int(std::round(placed.width() * ratio)), int(std::round(placed.height() * ratio)));
    return frame.scaled(size, Qt::IgnoreAspectRatio, smooth() ? Qt::SmoothTransformation : Qt::FastTransformation);
}

void
GuestScreen::answerPicture(int tag)
{
    if (frames)
        frames->takePicture(grabPicture(), tag);
}

QSGNode *
GuestScreen::updatePaintNode(QSGNode *old, UpdatePaintNodeData *)
{
    auto *node = static_cast<ScreenNode *>(old);
    if (!frames || !window()) {
        delete node;
        return nullptr;
    }
    if (!node)
        node = new ScreenNode(window());

    quint64      number = 0;
    const QImage frame  = frames->frame(&number);
    const bool   fresh  = !frame.isNull() && frame.cacheKey() != node->shown;
    const QRectF placed = frame.isNull() ? picture : placeFrame(frame.size());
    const qreal  ratio  = pixelRatio();
    const QSize  target(int(std::round(placed.width() * ratio)), int(std::round(placed.height() * ratio)));

    /* The GUI thread waits while the scene graph syncs, so the effects can
       be read here; what kept them from showing goes back to it */
    node->pipeline->setEffects(screenEffects ? screenEffects->chain() : EffectChain());
    node->pipeline->prepare(window(), fresh ? frame : QImage(), target, smooth());
    if (fresh) {
        node->shown = frame.cacheKey();
        if (LagMeter *meter = LagMeter::active(); meter && meter->watches(frames))
            meter->taken(number, LagMeter::now());
    }
    const QHash<QString, QString> problems = node->pipeline->takeProblems();
    if (!problems.isEmpty()) {
        QMetaObject::invokeMethod(
            this, [this, problems] {
                if (screenEffects)
                    screenEffects->setProblems(problems);
            },
            Qt::QueuedConnection);
    }

    QSGTexture *texture = node->pipeline->texture();
    if (!texture) {
        if (node->image) {
            node->removeChildNode(node->image);
            delete node->image;
            node->image = nullptr;
        }
        return node;
    }
    const bool added = !node->image;
    if (added) {
        node->image = window()->createImageNode();
        node->image->setOwnsTexture(false);
    }
    node->image->setTexture(texture);
    node->image->setRect(placed);
    node->image->setFiltering(smooth() && node->pipeline->scaledByScene() ? QSGTexture::Linear : QSGTexture::Nearest);
    node->image->setTextureCoordinatesTransform(node->pipeline->upsideDown() ? QSGImageNode::MirrorVertically : QSGImageNode::NoTransform);
    /* Only with its texture: a renderer may draw a node the moment it joins */
    if (added)
        node->appendChildNode(node->image);
    return node;
}

void
GuestScreen::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry)
{
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size())
        replace();
}

void
GuestScreen::itemChange(ItemChange change, const ItemChangeData &value)
{
    QQuickItem::itemChange(change, value);
    if (change == ItemDevicePixelRatioHasChanged || change == ItemSceneChange)
        replace();
}

bool
GuestScreen::event(QEvent *event)
{
    if (event->type() == QEvent::ShortcutOverride && guestInput
        && guestInput->takesShortcut(static_cast<QKeyEvent *>(event))) {
        event->accept();
        return true;
    }
    return QQuickItem::event(event);
}

void
GuestScreen::keyPressEvent(QKeyEvent *event)
{
    event->setAccepted(guestInput && guestInput->key(event));
}

void
GuestScreen::keyReleaseEvent(QKeyEvent *event)
{
    event->setAccepted(guestInput && guestInput->key(event));
}

void
GuestScreen::focusOutEvent(QFocusEvent *event)
{
    if (guestInput)
        guestInput->keyboardLost();
    QQuickItem::focusOutEvent(event);
}

bool
GuestScreen::sendPointer(GuestPointer::Kind kind, const QPointF &at, Qt::MouseButton button,
                         Qt::MouseButtons buttons, Qt::KeyboardModifiers modifiers)
{
    if (!guestInput)
        return false;
    GuestPointer pointer;
    pointer.kind      = kind;
    pointer.source    = frames;
    pointer.item      = this;
    pointer.position  = picture.isEmpty() ? QPointF()
                                          : QPointF((at.x() - picture.x()) / picture.width(),
                                                    (at.y() - picture.y()) / picture.height());
    pointer.windowPosition = mapToScene(at);
    pointer.button         = button;
    pointer.buttons        = buttons;
    pointer.modifiers      = modifiers;
    return guestInput->pointer(pointer);
}

void
GuestScreen::mousePressEvent(QMouseEvent *event)
{
    /* A click on the screen gives it the keyboard */
    if (!hasActiveFocus())
        forceActiveFocus(Qt::MouseFocusReason);
    sendPointer(GuestPointer::Press, event->position(), event->button(), event->buttons(), event->modifiers());
    /* Taken either way, so the release comes here too */
    event->accept();
}

void
GuestScreen::mouseReleaseEvent(QMouseEvent *event)
{
    sendPointer(GuestPointer::Release, event->position(), event->button(), event->buttons(), event->modifiers());
    event->accept();
}

void
GuestScreen::mouseMoveEvent(QMouseEvent *event)
{
    event->setAccepted(sendPointer(GuestPointer::Move, event->position(), Qt::NoButton, event->buttons(),
                                   event->modifiers()));
}

void
GuestScreen::hoverEnterEvent(QHoverEvent *event)
{
    sendPointer(GuestPointer::Enter, event->position(), Qt::NoButton, Qt::NoButton, event->modifiers());
}

void
GuestScreen::hoverMoveEvent(QHoverEvent *event)
{
    sendPointer(GuestPointer::Move, event->position(), Qt::NoButton, Qt::NoButton, event->modifiers());
}

void
GuestScreen::hoverLeaveEvent(QHoverEvent *event)
{
    sendPointer(GuestPointer::Leave, event->position(), Qt::NoButton, Qt::NoButton, event->modifiers());
}

void
GuestScreen::wheelEvent(QWheelEvent *event)
{
    if (!guestInput) {
        event->ignore();
        return;
    }
    GuestPointer pointer;
    pointer.kind       = GuestPointer::Wheel;
    pointer.source     = frames;
    pointer.item       = this;
    pointer.buttons    = event->buttons();
    pointer.modifiers  = event->modifiers();
    pointer.windowPosition = mapToScene(event->position());
    pointer.angleDelta     = event->angleDelta();
    pointer.inverted       = event->inverted();
    event->setAccepted(guestInput->pointer(pointer));
}
