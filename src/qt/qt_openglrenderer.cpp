/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          OpenGL renderer for Qt, mostly ported over from PCem.
 *
 * Authors: Teemu Korhonen
 *          Cacodemon345
 *          bit
 *          Sarah Walker
 *
 *          Copyright 2022 Teemu Korhonen
 *          Copyright 2025 Cacodemon345
 *          Copyright 2017 Bit
 *          Copyright 2017-2020 Sarah Walker
 */
#include "qt_renderercommon.hpp"
#include "qt_rendererwindow.hpp"
#include "qt_util.hpp"

#include <QCoreApplication>
#include <QMessageBox>
#include <QWindow>
#include <QPainter>
#include <QWidget>
#include <QEvent>
#include <QApplication>
#include <QString>
#include <QByteArray>

#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QOpenGLExtraFunctions>
#include <QOpenGLTexture>
#include <QOpenGLDebugLogger>

#include <QImage>

#include <cmath>
#include <cstdarg>
#define HAVE_STDARG_H

#include "qt_machine_effects.hpp"
#include "qt_openglrenderer.hpp"
#include "qt_openglshadermanagerdialog.hpp"
#include "qt_osd.hpp"
#include "osd_core.hpp"

#include "qt_defs.hpp"

extern "C" {
#include <86box/86box.h>
#include <86box/plat.h>
#include <86box/ui.h>
#include <86box/video.h>
#include <86box/path.h>
#include <86box/ini.h>
#include <86box/config.h>
#include <86box/qt_glslp_parser.h>

char        gl3_shader_file[MAX_USER_SHADERS][512];
/* Those kept in the list but not drawn */
int         gl3_shader_off[MAX_USER_SHADERS];
/* Whether the machine has a list of its own, even an empty one */
int         gl3_shaders_own;
extern bool cpu_thread_running;
}

const GLenum buffers[]{ GL_BACK_LEFT, GL_BACK_RIGHT };

extern int video_filter_method;
extern int video_vsync;
extern int video_focus_dim;
extern int video_refresh_rate;

#ifdef ENABLE_OGL3_LOG
int ogl3_do_log = ENABLE_OGL3_LOG;

static void
ogl3_log(const char *fmt, ...)
{
    va_list ap;

    if (ogl3_do_log) {
        va_start(ap, fmt);
        pclog_ex(fmt, ap);
        va_end(ap);
    }
}
#else
#    define ogl3_log(fmt, ...)
#endif

void
OpenGLRenderer::read_shader_config()
{
    glsl_t *active_shader = chain->shaders();
    char    s[512];
    for (int i = 0; i < active_shader->num_shaders; ++i) {
        struct glsl_shader *shader = &active_shader->shaders[i];
        char               *name   = shader->name;
        snprintf(s, sizeof(s) - 1, "GL3 Shaders - %s", name);
        for (int j = 0; j < shader->num_parameters; ++j) {
            struct shader_parameter *param = &shader->parameters[j];
            param->value                   = config_get_double(s, param->id, param->default_value);
        }
    }
}

OpenGLRenderer::OpenGLRenderer(QWidget *parent)
    : QWindow((QWindow*)nullptr)
    , renderTimer(new QTimer(this))
    , osdRenderTimer(new QTimer(this))
{
    // Force a cleanup of ImGui OSD.
    qt_osd_shutdown();

    connect(renderTimer, &QTimer::timeout, this, [this]() { this->render(); });
    connect(osdRenderTimer, &QTimer::timeout, this, [this]() {
        if (video_framerate == -1 && dopause && qt_osd_is_visible())
            this->render();

        if (video_framerate == -1 && !qt_osd_is_visible() && was_osd_visible)
            this->render();

        was_osd_visible = qt_osd_is_visible();
    });
    imagebufs[0] = std::unique_ptr<uint8_t>(new uint8_t[2048 * 2048 * 4]);
    imagebufs[1] = std::unique_ptr<uint8_t>(new uint8_t[2048 * 2048 * 4]);

    buf_usage = std::vector<std::atomic_flag>(2);
    buf_usage[0].clear();
    buf_usage[1].clear();

    QSurfaceFormat format;

    setSurfaceType(QWindow::OpenGLSurface);

#ifdef Q_OS_MACOS
    format.setVersion(4, 1);
#else
    format.setVersion(3, 2);
#endif
    format.setProfile(QSurfaceFormat::OpenGLContextProfile::CoreProfile);
    format.setRenderableType(QSurfaceFormat::OpenGL);
    format.setSwapInterval(video_vsync ? 1 : 0);
    format.setAlphaBufferSize(0);

    setFormat(format);

    parentWidget = parent;

    source.setRect(0, 0, 100, 100);
    isInitialized = false;
    isFinalized   = false;
    context       = nullptr;
}

OpenGLRenderer::~OpenGLRenderer() { finalize(); }

void
OpenGLRenderer::initialize()
{
    try {
        context = new QOpenGLContext(this);

        context->setFormat(format());

        if (!context->create())
            throw opengl_init_error(tr("Couldn't create OpenGL context."));

        if (!context->makeCurrent(this))
            throw opengl_init_error(tr("Couldn't switch to OpenGL context."));

        auto version = context->format().version();

        if (version.first < 3)
            throw opengl_init_error(tr("OpenGL version 3.0 or greater is required. Current version is %1.%2").arg(version.first).arg(version.second));

        glw.initializeOpenGLFunctions();

        int draw_buffer = GL_NONE;
        glw.glGetIntegerv(GL_DRAW_BUFFER, &draw_buffer);
        if (draw_buffer == GL_NONE)
            glw.glDrawBuffers(2, buffers);

        glw.glClearColor(0, 0, 0, 1);

        glw.glClear(GL_COLOR_BUFFER_BIT);

        ogl3_log("OpenGL information: [%s] %s (%s)\n", glw.glGetString(GL_VENDOR), glw.glGetString(GL_RENDERER), glw.glGetString(GL_VERSION));
        gl_version[0] = gl_version[1] = -1;
        glw.glGetIntegerv(GL_MAJOR_VERSION, &gl_version[0]);
        glw.glGetIntegerv(GL_MINOR_VERSION, &gl_version[1]);
        if (gl_version[0] < 3) {
            throw opengl_init_error(tr("OpenGL version 3.0 or greater is required. Current version is %1.%2").arg(gl_version[0]).arg(gl_version[1]));
        }
        ogl3_log("Using OpenGL %s\n", glw.glGetString(GL_VERSION));
        ogl3_log("Using Shading Language %s\n", glw.glGetString(GL_SHADING_LANGUAGE_VERSION));

        glslVersion = reinterpret_cast<const char *>(glw.glGetString(GL_SHADING_LANGUAGE_VERSION));
        glslVersion.truncate(4);
        glslVersion.remove('.');
        glslVersion.prepend("#version ");
        if (QOpenGLContext::openGLModuleType() == QOpenGLContext::LibGLES)
            glslVersion.append(" es");
        else if (context->format().profile() == QSurfaceFormat::CoreProfile)
            glslVersion.append(" core");

        glw.glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_texture_size);
        ogl3_log("Max texture size: %dx%d\n", max_texture_size, max_texture_size);

        glw.glEnable(GL_TEXTURE_2D);

        // renderTimer->start(75);
        if (video_framerate != -1) {
            renderTimer->start(ceilf(1000.f / (float) video_framerate));
        }

        osdRenderTimer->start(16);

        chain = std::make_unique<ShaderChain>(glw, [](const QString &title, const QString &text) {
            main_window->showMessage(MBX_ERROR, title, text, false);
        });
        chain->load(EmulatorEffectsStore::drawn(), video_filter_method);
        read_shader_config();

        isInitialized = true;
        isFinalized   = false;

        emit initialized();

        context->swapBuffers(this);
    } catch (const opengl_init_error &e) {
        /* Mark all buffers as in use */
        for (auto &flag : buf_usage)
            flag.test_and_set();

        /* Set these before the message box: its event loop can deliver
           another expose event, which would otherwise call us again. */
        context->doneCurrent();
        isFinalized   = true;
        isInitialized = true;

        main_window->showMessage(MBX_ERROR, QString(), tr("Error initializing OpenGL.") + QStringLiteral("\n") + e.what() + QStringLiteral("\n") + tr("Falling back to software rendering."), false);

        emit errorInitializing();
    }
}

void
OpenGLRenderer::finalize()
{
    if (isFinalized || !context)
        return;

    context->makeCurrent(this);

    int draw_buffer = GL_NONE;
    glw.glGetIntegerv(GL_DRAW_BUFFER, &draw_buffer);
    if (draw_buffer == GL_NONE)
        glw.glDrawBuffers(2, buffers);

    chain.reset();

    qt_osd_shutdown();

    context->doneCurrent();

    context = nullptr;

    isFinalized = true;
}

extern void take_screenshot_clipboard_monitor(int sx, int sy, int sw, int sh, int i);

void
OpenGLRenderer::onBlit(int buf_idx, int x, int y, int w, int h)
{
    if (notReady())
        return;

    context->makeCurrent(this);

    int draw_buffer = GL_NONE;
    glw.glGetIntegerv(GL_DRAW_BUFFER, &draw_buffer);
    if (draw_buffer == GL_NONE)
        glw.glDrawBuffers(2, buffers);

    chain->upload(imagebufs[buf_idx].get() + (2048 * 4 * y + x * 4), QSize(w, h), 2048);

    buf_usage[buf_idx].clear();
    source.setRect(x, y, w, h);
    this->pixelRatio = devicePixelRatio();
    onResize(this->width(), this->height());

#ifdef Q_OS_MACOS
    glw.glViewport(
        destination.x(),
        destinationGLY(),
        destination.width(),
        destination.height());
#endif

    if (video_framerate == -1)
        render();

    if (monitors[r_monitor_index].mon_screenshots_raw_clipboard) {
        take_screenshot_clipboard_monitor(x, y, w, h, r_monitor_index);
    }
}

std::vector<std::tuple<uint8_t *, std::atomic_flag *>>
OpenGLRenderer::getBuffers()
{
    std::vector<std::tuple<uint8_t *, std::atomic_flag *>> buffers;

    buffers.push_back(std::make_tuple(imagebufs[0].get(), &buf_usage[0]));
    buffers.push_back(std::make_tuple(imagebufs[1].get(), &buf_usage[1]));

    return buffers;
}

void
OpenGLRenderer::exposeEvent(QExposeEvent *event)
{
    Q_UNUSED(event);

    if (!isInitialized)
        initialize();

    this->pixelRatio = devicePixelRatio();
    onResize(size().width(), size().height());
}

void
OpenGLRenderer::resizeEvent(QResizeEvent *event)
{
    Q_UNUSED(event);

    this->pixelRatio = devicePixelRatio();
    onResize(event->size().width(), event->size().height());

    if (notReady())
        return;

    context->makeCurrent(this);

    int draw_buffer = GL_NONE;
    glw.glGetIntegerv(GL_DRAW_BUFFER, &draw_buffer);
    if (draw_buffer == GL_NONE)
        glw.glDrawBuffers(2, buffers);

    glw.glViewport(
        destination.x(),
        destinationGLY(),
        destination.width(),
        destination.height());

    if (video_framerate == -1)
        render();
}

bool
OpenGLRenderer::event(QEvent *event)
{
    if (qt_osd_is_visible()) {
        switch (event->type()) {
            case QEvent::MouseButtonPress:
            case QEvent::MouseMove:
            case QEvent::MouseButtonRelease: {
                auto *me = static_cast<QMouseEvent *>(event);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
                const QPointF pos = me->position();
#else
                const QPointF pos(me->x(), me->y());
#endif
                qt_osd_mouse_pos((float) pos.x(), (float) pos.y());
                if (event->type() == QEvent::MouseButtonPress)
                    qt_osd_mouse_button(me->button(), true);
                else if (event->type() == QEvent::MouseButtonRelease)
                    qt_osd_mouse_button(me->button(), false);
                return true;
            }
            case QEvent::Wheel: {
                auto *we = static_cast<QWheelEvent *>(event);
                qt_osd_mouse_wheel((float) we->angleDelta().x() / 120.0f,
                                   (float) we->angleDelta().y() / 120.0f);
                return true;
            }
            default:
                break;
        }
    }

    bool res = false;
    if (!eventDelegate(event, res))
        return QWindow::event(event);
    return res;
}

QDialog *
OpenGLRenderer::getOptions(QWidget *parent)
{
    return new OpenGLShaderManagerDialog(parent);
}

/* The destination is measured from the top of the window, but GL measures viewports from the bottom. */
int
OpenGLRenderer::destinationGLY() const
{
    return output_size.height() - destination.y() - destination.height();
}

QRect
OpenGLRenderer::sceneRenderRect() const
{
    return QRect(QPoint(0, 0), ShaderChain::sceneSize(source.size(), video_gl_input_scale, video_gl_input_scale_mode));
}

void
OpenGLRenderer::render()
{
    if (!context)
        return;

    if (notReady())
        return;

    /* The timer-driven callers reach here with no context current, and each monitor has its own
       context, so the frame would otherwise be drawn into whichever window drew last. */
    if (!context->makeCurrent(this))
        return;

    /* The image can extend past the window edges, so the offsets can be negative. */
    struct {
        int32_t  x;
        int32_t  y;
        uint32_t w;
        uint32_t h;
    } window_rect;

    window_rect.x = destination.x();
    window_rect.y = destinationGLY();
    window_rect.w = destination.width();
    window_rect.h = destination.height();

    ShaderChain::Frame frame;
    frame.scene    = sceneRenderRect().size();
    frame.viewport = QRect(window_rect.x, window_rect.y, window_rect.w, window_rect.h);
    frame.target   = context->defaultFramebufferObject();
    frame.count    = frameCounter;
    frame.linear   = video_filter_method;
    chain->draw(frame);

    /* Screenshots only cover the part of the image that is inside the window. */
    const QRect read_rect = QRect(window_rect.x, window_rect.y, window_rect.w, window_rect.h).intersected(QRect(QPoint(0, 0), output_size));

    if (monitors[r_monitor_index].mon_screenshots) {
        int  width = read_rect.width(), height = read_rect.height();
        char path[1024];
        char fn[256];

        memset(fn, 0, sizeof(fn));
        memset(path, 0, sizeof(path));

        path_append_filename(path, usr_path, SCREENSHOT_PATH);

        if (!plat_dir_check(path))
            plat_dir_create(path);

        path_slash(path);
        strcat(path, "Monitor_");
        snprintf(&path[strlen(path)], 42, "%d_", r_monitor_index + 1);

        plat_tempfile(fn, NULL, (char *) ".png");
        strcat(path, fn);

        unsigned char *rgb = (unsigned char *) calloc(1, (size_t) width * height * 4);

        glw.glFinish();
        glw.glReadPixels(read_rect.x(), read_rect.y(), width, height, GL_RGB, GL_UNSIGNED_BYTE, rgb);

        int pitch_adj = (4 - ((width * 3) & 3)) & 3;
        QImage image((uchar*)rgb, width, height, (width * 3) + pitch_adj, QImage::Format_RGB888);
        image.IMG_FLIPPED.save(path, "png");
        monitors[r_monitor_index].mon_screenshots--;
        free(rgb);
    }
    if (monitors[r_monitor_index].mon_screenshots_clipboard) {
        int  width = read_rect.width(), height = read_rect.height();

        unsigned char *rgb = (unsigned char *) calloc(1, (size_t) width * height * 4);

        glw.glFinish();
        glw.glReadPixels(read_rect.x(), read_rect.y(), width, height, GL_RGB, GL_UNSIGNED_BYTE, rgb);

        int pitch_adj = (4 - ((width * 3) & 3)) & 3;
        QImage image((uchar*)rgb, width, height, (width * 3) + pitch_adj, QImage::Format_RGB888);
        util::copyImageToClipboard(image.IMG_FLIPPED);
        monitors[r_monitor_index].mon_screenshots_clipboard--;
        free(rgb);
    }

    /* Draw the OSD crisp on top of the shaded image, in the default
       framebuffer at full window resolution. */
    if (qt_osd_needs_render()) {
        glw.glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glw.glViewport(window_rect.x, window_rect.y, window_rect.w, window_rect.h);
        qt_osd_set_layout_scale_hint(osdLayoutScaleHint());
        qt_osd_render(width(), height(), devicePixelRatio());
    }

    frameCounter++;
    context->swapBuffers(this);
}

