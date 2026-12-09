/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          OpenGLScreenPipeline: the screen effects drawn with OpenGL on
 *          Qt Quick's render thread, in its own context, between
 *          beginExternalCommands() and endExternalCommands().
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_openglscreenpipeline.hpp"
#include "qt_shaderchain.hpp"

#include <QCoreApplication>
#include <QQuickWindow>
#include <QSGTexture>
#include <QtQuick/qsgtexture_platform.h>

#include <utility>

extern "C" {
#include <86box/86box.h>
#include <86box/video.h>
}

namespace {

QString
tr(const char *text)
{
    return QCoreApplication::translate("OpenGLScreenPipeline", text);
}

/* The state Qt Quick's last draw left OpenGL in, such as blending by a
   text's colour, a clip or a colour mask: cleared for the effects and put
   back after them, as its renderer binds its vertex array once */
class SavedState {
public:
    explicit SavedState(QOpenGLExtraFunctions &gl)
        : gl(gl)
    {
        gl.glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawBuffer);
        gl.glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readBuffer);
        gl.glGetIntegerv(GL_VIEWPORT, viewport);
        gl.glGetIntegerv(GL_CURRENT_PROGRAM, &program);
        gl.glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vertexArray);
        gl.glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &arrayBuffer);
        gl.glGetIntegerv(GL_ACTIVE_TEXTURE, &unit);
        gl.glActiveTexture(GL_TEXTURE0);
        gl.glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
        gl.glGetBooleanv(GL_COLOR_WRITEMASK, mask);
        for (int i = 0; i < switches; i++) {
            on[i] = gl.glIsEnabled(names[i]);
            gl.glDisable(names[i]);
        }
        gl.glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    }
    ~SavedState()
    {
        gl.glColorMask(mask[0], mask[1], mask[2], mask[3]);
        for (int i = 0; i < switches; i++) {
            if (on[i])
                gl.glEnable(names[i]);
            else
                gl.glDisable(names[i]);
        }
        gl.glActiveTexture(GL_TEXTURE0);
        gl.glBindTexture(GL_TEXTURE_2D, GLuint(texture));
        gl.glActiveTexture(GLenum(unit));
        gl.glBindBuffer(GL_ARRAY_BUFFER, GLuint(arrayBuffer));
        gl.glBindVertexArray(GLuint(vertexArray));
        gl.glUseProgram(GLuint(program));
        gl.glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
        gl.glBindFramebuffer(GL_READ_FRAMEBUFFER, GLuint(readBuffer));
        gl.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, GLuint(drawBuffer));
    }

private:
    static constexpr int    switches       = 6;
    static constexpr GLenum names[switches] = { GL_BLEND, GL_SCISSOR_TEST, GL_DEPTH_TEST, GL_STENCIL_TEST, GL_CULL_FACE, GL_FRAMEBUFFER_SRGB };

    QOpenGLExtraFunctions &gl;
    GLint                  drawBuffer  = 0;
    GLint                  readBuffer  = 0;
    GLint                  viewport[4] = {};
    GLint                  program     = 0;
    GLint                  vertexArray = 0;
    GLint                  arrayBuffer = 0;
    GLint                  unit        = GL_TEXTURE0;
    GLint                  texture     = 0;
    GLboolean              on[switches] = {};
    GLboolean              mask[4]      = {};
};

}

OpenGLScreenPipeline::OpenGLScreenPipeline() = default;

OpenGLScreenPipeline::~OpenGLScreenPipeline()
{
    /* Qt Quick drops its scene graph with its context current; were it not,
       the context and what the effects made in it are already gone */
    if (context && (QOpenGLContext::currentContext() == context)) {
        dropTarget(*context->extraFunctions());
        chain.reset();
    } else
        (void) chain.release();
}

QSGTexture *
OpenGLScreenPipeline::texture() const
{
    return drawing ? current.get() : plain.texture();
}

void
OpenGLScreenPipeline::setEffects(const EffectChain &effects)
{
    if (effects == wanted)
        return;
    wanted        = effects;
    valuesChanged = true;
}

QHash<QString, QString>
OpenGLScreenPipeline::takeProblems()
{
    return std::exchange(problems, {});
}

void
OpenGLScreenPipeline::prepare(QQuickWindow *window, const QImage &frame, const QSize &target, bool smooth)
{
    if (!frame.isNull()) {
        last     = frame;
        uploaded = false;
    }
    if (!wanted.isEmpty() && !last.isNull() && !target.isEmpty()) {
        drawEffects(window, target, smooth);
        return;
    }
    /* Back from the effects, the plain picture is out of date */
    const bool back = drawing;
    drawing         = false;
    plain.prepare(window, frame.isNull() && back ? last : frame, target, smooth);
}

void
OpenGLScreenPipeline::drawEffects(QQuickWindow *window, const QSize &target, bool smooth)
{
    QOpenGLContext *now = QOpenGLContext::currentContext();
    if (!now) {
        for (const EffectChain::Effect &effect : wanted.effects)
            problems.insert(effect.path, tr("Qt Quick is not drawing with OpenGL."));
        return;
    }
    if (now != context) {
        (void) chain.release();
        context     = now;
        framebuffer = drawn = 0;
        drawnSize   = QSize();
        built       = EffectChain();
        uploaded    = false;
        chain       = std::make_unique<ShaderChain>(*context->extraFunctions(), [this](const QString &, const QString &text) {
            reported = text;
        });
    }
    QOpenGLExtraFunctions &gl = *context->extraFunctions();

    window->beginExternalCommands();
    {
        SavedState saved(gl);
        bool       redraw = false;
        if (built.isEmpty() || !wanted.sameRun(built) || (smooth != drawnSmooth)) {
            build(smooth);
            valuesChanged = redraw = true;
        }
        if (valuesChanged) {
            giveValues();
            valuesChanged = false;
            redraw        = true;
        }
        if (!uploaded) {
            const QImage picture = (last.format() == QImage::Format_RGB32) ? last : last.convertToFormat(QImage::Format_RGB32);
            chain->upload(picture.constBits(), picture.size(), int(picture.bytesPerLine() / 4));
            uploaded = redraw = true;
        }
        if (target != drawnSize) {
            makeTarget(gl, window, target);
            redraw = true;
        }
        if (redraw) {
            ShaderChain::Frame each;
            each.scene    = ShaderChain::sceneSize(last.size(), built.scale, built.tube ? FULLSCR_SCALE_43 : FULLSCR_SCALE_FULL);
            each.viewport = QRect(QPoint(0, 0), target);
            each.target   = framebuffer;
            each.count    = count++;
            each.linear   = smooth;
            gl.glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
            gl.glViewport(0, 0, target.width(), target.height());
            gl.glClearColor(0, 0, 0, 1);
            gl.glClear(GL_COLOR_BUFFER_BIT);
            chain->draw(each);
        }
    }
    window->endExternalCommands();
    drawing = true;
}

void
OpenGLScreenPipeline::build(bool smooth)
{
    built       = wanted;
    drawnSmooth = smooth;
    QList<int> trying;
    for (int i = 0; i < wanted.effects.size(); i++) {
        trying.append(i);
        problems.insert(wanted.effects.at(i).path, QString());
    }
    /* A preset that fails empties the chain, so the rest load again
       without it */
    for (;;) {
        QStringList presets;
        for (const int i : trying)
            presets.append(wanted.effects.at(i).path);
        reported.clear();
        chain->load(presets, smooth);
        const int failed = chain->failed();
        if (failed < 0)
            break;
        problems.insert(wanted.effects.at(trying.at(failed)).path, reported.isEmpty() ? tr("This effect could not be loaded.") : reported);
        trying.removeAt(failed);
    }
    loaded = trying;
}

void
OpenGLScreenPipeline::giveValues()
{
    chain->resetParameters();
    for (int preset = 0; preset < loaded.size(); preset++) {
        const EffectChain::Effect &effect = wanted.effects.at(loaded.at(preset));
        for (auto value = effect.values.cbegin(); value != effect.values.cend(); ++value)
            chain->setParameter(preset, value.key().toUtf8(), float(value.value()));
    }
}

void
OpenGLScreenPipeline::makeTarget(QOpenGLExtraFunctions &gl, QQuickWindow *window, const QSize &size)
{
    dropTarget(gl);
    gl.glGenTextures(1, &drawn);
    gl.glBindTexture(GL_TEXTURE_2D, drawn);
    gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, size.width(), size.height(), 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl.glGenFramebuffers(1, &framebuffer);
    gl.glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    gl.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, drawn, 0);
    drawnSize = size;
    /* The node still points at the texture it drew last until it is given
       this one, so that one goes on the next frame */
    retired = std::move(current);
    current.reset(QNativeInterface::QSGOpenGLTexture::fromNative(drawn, window, size));
}

void
OpenGLScreenPipeline::dropTarget(QOpenGLExtraFunctions &gl)
{
    if (framebuffer)
        gl.glDeleteFramebuffers(1, &framebuffer);
    if (drawn)
        gl.glDeleteTextures(1, &drawn);
    framebuffer = drawn = 0;
    drawnSize           = QSize();
}
