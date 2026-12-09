/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Header file for OpenGL renderer
 *
 * Authors: Teemu Korhonen
 *          Cacodemon345
 *
 *          Copyright 2022 Teemu Korhonen
 *          Copyright 2025 Cacodemon345
 */
#ifndef QT_OpenGLRenderer_HPP
#define QT_OpenGLRenderer_HPP

#if defined Q_OS_MACOS || __arm__
#    define NO_BUFFER_STORAGE
#endif

#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QResizeEvent>
#include <QTimer>
#include <QWidget>
#include <QWindow>
#if !defined NO_BUFFER_STORAGE && !(QT_VERSION >= QT_VERSION_CHECK(6, 0, 0))
#    include <QtOpenGLExtensions/QOpenGLExtensions>
#endif

#include <array>
#include <memory>
#include <atomic>
#include <stdexcept>
#include <tuple>
#include <vector>

#include "qt_renderercommon.hpp"
#include "qt_shaderchain.hpp"

extern "C" {
#include <86box/qt_glslp_parser.h>
}


class OpenGLRenderer : public QWindow, public RendererCommon {
    Q_OBJECT

public:
    QOpenGLContext *context;

    OpenGLRenderer(QWidget *parent = nullptr);
    ~OpenGLRenderer();

    std::vector<std::tuple<uint8_t *, std::atomic_flag *>> getBuffers() override;

    void     finalize() override final;
    bool     hasOptions() const override { return true; }
    QDialog *getOptions(QWidget *parent) override;
    bool     reloadRendererOption() override { return true; }

signals:
    void initialized();
    void errorInitializing();

public slots:
    void onBlit(int buf_idx, int x, int y, int w, int h);

protected:
    void exposeEvent(QExposeEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    bool event(QEvent *event) override;

private:
    std::array<std::unique_ptr<uint8_t>, 2> imagebufs;

    QTimer *renderTimer;
    QTimer *osdRenderTimer;
    bool was_osd_visible = false;

    QString glslVersion = "";

    bool isInitialized = false;
    bool isFinalized   = false;

    int max_texture_size = 65536;
    int frameCounter     = 0;
    int gl_version[2]    = { 0, 0 };

    QOpenGLExtraFunctions        glw;
    std::unique_ptr<ShaderChain> chain;

    void *unpackBuffer = nullptr;

    void initialize();
    void initializeExtensions();
    void initializeBuffers();
    void applyOptions();

    bool  notReady() const { return !isInitialized || isFinalized; }
    void  read_shader_config();
    QRect sceneRenderRect() const;
    int   destinationGLY() const;

private slots:
    void render();
};

class opengl_init_error : public std::runtime_error {
public:
    opengl_init_error(const QString &what)
        : std::runtime_error(what.toStdString())
    {
    }
};

#endif
