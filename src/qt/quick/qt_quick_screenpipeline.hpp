/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ScreenPipeline, how a guest's frame becomes the texture that
 *          GuestScreen draws, chosen by the graphics API Qt Quick draws
 *          with. ImagePipeline uploads the frame as it is and works on
 *          every API; pipelines with shaders register for their API.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_SCREENPIPELINE_HPP
#define QT_QUICK_SCREENPIPELINE_HPP

#include <QImage>
#include <QSGRendererInterface>
#include <QSize>

#include <functional>
#include <memory>

class QQuickWindow;
class QSGTexture;

/* Turns a guest's frames into a texture on Qt Quick's render thread. A
   pipeline lives in GuestScreen's scene graph node and goes with it, on the
   render thread. A pipeline that runs shader passes on the window's own
   device works in prepare(): it can reach the device through the window's
   QSGRendererInterface, record its passes when the window emits
   beforeRendering, and hand the result over as a texture made with
   QNativeInterface's fromNative(). */
class ScreenPipeline {
public:
    virtual ~ScreenPipeline();

    /* On the render thread, before each frame of the window: the newest
       frame (a null image when it hasn't changed since the last call), the
       size in pixels the picture is drawn at, and whether it is drawn
       smooth or sharp */
    virtual void prepare(QQuickWindow *window, const QImage &frame, const QSize &target, bool smooth) = 0;
    /* The texture the picture is drawn from, owned by the pipeline; null
       until there is a frame */
    virtual QSGTexture *texture() const = 0;
    /* Whether the scene graph should filter the texture as it scales it, or
       draw it at the target size as it is because the pipeline scaled it */
    virtual bool scaledByScene() const { return true; }

    using Maker = std::function<std::unique_ptr<ScreenPipeline>()>;

    /* Makes the pipelines for an API; a later registration replaces one */
    static void add(QSGRendererInterface::GraphicsApi api, Maker maker);
    /* A pipeline for the API, or an ImagePipeline when none is registered */
    static std::unique_ptr<ScreenPipeline> make(QSGRendererInterface::GraphicsApi api);
};

/* Uploads each frame as a texture as it is; the scene graph scales it */
class ImagePipeline : public ScreenPipeline {
public:
    ~ImagePipeline() override;

    void        prepare(QQuickWindow *window, const QImage &frame, const QSize &target, bool smooth) override;
    QSGTexture *texture() const override { return current.get(); }

private:
    std::unique_ptr<QSGTexture> current;
    std::unique_ptr<QSGTexture> retired;
};

#endif
