/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ShaderChain, GLSL shader presets (.glslp, as RetroArch keeps
 *          them) run over a guest's picture with OpenGL 3: it loads and
 *          compiles them, keeps their framebuffers and draws each frame
 *          through their passes into a framebuffer. The OpenGL renderer
 *          draws with one into its window, the Qt Quick screen's OpenGL
 *          pipeline into a texture.
 *
 * Authors: Teemu Korhonen
 *          Cacodemon345
 *          bit
 *          Sarah Walker
 *          Ali Mosavian
 *
 *          Copyright 2022 Teemu Korhonen
 *          Copyright 2025 Cacodemon345
 *          Copyright 2017 Bit
 *          Copyright 2017-2020 Sarah Walker
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_SHADERCHAIN_HPP
#define QT_SHADERCHAIN_HPP

#include <QOpenGLExtraFunctions>
#include <QRect>
#include <QSize>
#include <QString>
#include <QStringList>

#include <functional>

extern "C" {
#include <86box/qt_glslp_parser.h>
}

struct render_data;

/* Lives on one OpenGL context and is used and destroyed with it current */
class ShaderChain {
public:
    /* Says what went wrong, as a title and a text */
    using Report = std::function<void(const QString &title, const QString &text)>;

    /* What one frame is drawn at */
    struct Frame {
        /* The size the picture is given to the presets at */
        QSize scene;
        /* Where the result goes in the target, in OpenGL's pixels: from its
           bottom left */
        QRect viewport;
        /* The framebuffer the result goes in, such as the window's own */
        GLuint target = 0;
        /* How many frames were drawn before, for presets that move */
        int count = 0;
        /* Smooth where a preset says nothing of its filtering */
        bool linear = false;
    };

    ShaderChain(QOpenGLExtraFunctions &functions, Report report);
    ~ShaderChain();

    ShaderChain(const ShaderChain &)            = delete;
    ShaderChain &operator=(const ShaderChain &) = delete;

    /* Loads presets, run in their order, in place of those it had. When
       one of them fails, it runs none and failed() says which. */
    bool load(const QStringList &presets, bool linear);
    /* The preset that failed to load last, or -1 */
    int failed() const { return failedPreset; }
    /* The presets loaded, with their parameters; null before load() */
    glsl_t *shaders() const { return active_shader; }
    /* Gives the parameter id of the preset at index a value */
    void setParameter(int preset, const QByteArray &id, float value);
    /* Every preset's settings back to the values they come with */
    void resetParameters();

    /* Takes the guest's picture, 32-bit BGRA pixels in rows of rowLength
       pixels */
    void upload(const void *pixels, const QSize &size, int rowLength);
    /* Draws the picture taken last through the presets */
    void draw(const Frame &frame);

    /* The size a picture is given to the presets at: its size times
       scale, shaped by mode, one of FULLSCR_SCALE_* */
    static QSize sceneSize(const QSize &picture, double scale, int mode);

private:
    void release();
    bool load_glslp(glsl_t *glsl, int num_shader, const char *f);
    void create_buffers();
    void create_scene_shader();
    void create_texture(struct shader_texture *tex);
    void create_fbo(struct shader_fbo *fbo);
    void recreate_fbo(struct shader_fbo *fbo, int width, int height);
    void setup_fbo(struct shader *shader, struct shader_fbo *fbo);
    int  compile_shader(GLenum shader_type, const char *prepend, const char *program, int *dst);
    int  create_default_shader_tex(struct shader_pass *pass);
    int  create_default_shader_color(struct shader_pass *pass);
    int  create_program(struct shader_program *program);

    GLuint get_uniform(GLuint program, const char *name);
    GLuint get_attrib(GLuint program, const char *name);

    void find_uniforms(struct glsl_shader *glsl, int num_pass);
    void delete_texture(struct shader_texture *tex);
    void delete_fbo(struct shader_fbo *fbo);
    void delete_program(struct shader_program *program);
    void delete_vbo(struct shader_vbo *vbo);
    void delete_pass(struct shader_pass *pass);
    void delete_prev(struct shader_prev *prev);
    void delete_shader(struct glsl_shader *glsl);
    void delete_glsl(glsl_t *glsl);

    void render_pass(struct render_data *data);

    QOpenGLExtraFunctions &glw;
    Report                 report;
    glsl_t                *active_shader = nullptr;
    struct shader_texture  picture {};
    QSize                  pictureSize;
    int                    gl_version[2]    = { 0, 0 };
    int                    max_texture_size = 65536;
    int                    linear           = 0;
    int                    failedPreset     = -1;
};

#endif
