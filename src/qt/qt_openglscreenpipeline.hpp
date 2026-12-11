/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          OpenGLScreenPipeline, the Qt Quick screen's pipeline when Qt
 *          Quick draws with OpenGL: it draws the guest's picture through
 *          the machine's screen effects with a ShaderChain into a texture
 *          of the size the picture is shown at, and hands the plain
 *          picture to an ImagePipeline while there are none.
 *          MachineWindowHost registers it for OpenGL.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_OPENGLSCREENPIPELINE_HPP
#define QT_OPENGLSCREENPIPELINE_HPP

#include "qt_quick_screenpipeline.hpp"

#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>

#include <memory>

class ShaderChain;

class OpenGLScreenPipeline : public ScreenPipeline {
public:
    OpenGLScreenPipeline();
    ~OpenGLScreenPipeline() override;

    void                    prepare(QQuickWindow *window, const QImage &frame, const QSize &target, bool smooth) override;
    QSGTexture             *texture() const override;
    bool                    scaledByScene() const override { return !drawing; }
    bool                    upsideDown() const override { return drawing; }
    void                    setEffects(const EffectChain &effects) override;
    QHash<QString, QString> takeProblems() override;

private:
    /* Loads the presets asked for, leaving out each that fails */
    void build(bool smooth);
    void giveValues();
    /* The texture the effects draw into, at size */
    void makeTarget(QOpenGLExtraFunctions &functions, QQuickWindow *window, const QSize &size);
    void dropTarget(QOpenGLExtraFunctions &functions);
    void drawEffects(QQuickWindow *window, const QSize &target, bool smooth);

    ImagePipeline                plain;
    EffectChain                  wanted;
    /* The effects the chain was loaded with, and which of them it has */
    EffectChain                  built;
    QList<int>                   loaded;
    bool                         valuesChanged = false;
    std::unique_ptr<ShaderChain> chain;
    QOpenGLContext              *context = nullptr;
    QHash<QString, QString>      problems;
    QString                      reported;
    /* The newest frame, kept for when the effects come and go */
    QImage                       last;
    bool                         uploaded = false;
    unsigned                     framebuffer = 0;
    unsigned                     drawn       = 0;
    QSize                        drawnSize;
    bool                         drawnSmooth = false;
    std::unique_ptr<QSGTexture>  current;
    std::unique_ptr<QSGTexture>  retired;
    int                          count   = 0;
    bool                         drawing = false;
};

#endif
