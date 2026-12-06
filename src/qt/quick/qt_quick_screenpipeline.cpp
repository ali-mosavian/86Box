/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ScreenPipeline: the registry of pipelines by graphics API, and
 *          ImagePipeline, which uploads frames as they are.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_screenpipeline.hpp"

#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QQuickWindow>
#include <QSGTexture>

namespace {

struct Registry {
    QMutex                                                          lock;
    QHash<QSGRendererInterface::GraphicsApi, ScreenPipeline::Maker> makers;
};

Registry &
registry()
{
    static Registry instance;
    return instance;
}

}

ScreenPipeline::~ScreenPipeline() = default;

void
ScreenPipeline::add(QSGRendererInterface::GraphicsApi api, Maker maker)
{
    QMutexLocker locked(&registry().lock);
    registry().makers.insert(api, std::move(maker));
}

std::unique_ptr<ScreenPipeline>
ScreenPipeline::make(QSGRendererInterface::GraphicsApi api)
{
    Maker maker;
    {
        QMutexLocker locked(&registry().lock);
        maker = registry().makers.value(api);
    }
    if (maker) {
        if (auto pipeline = maker())
            return pipeline;
    }
    return std::make_unique<ImagePipeline>();
}

ImagePipeline::~ImagePipeline() = default;

void
ImagePipeline::prepare(QQuickWindow *window, const QImage &frame, const QSize &, bool)
{
    if (frame.isNull())
        return;
    /* The node still points at the texture it drew last until it is given
       the new one, so that one goes on the next frame */
    retired = std::move(current);
    current.reset(window->createTextureFromImage(frame));
}
