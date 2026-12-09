/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of ShaderChain, the GLSL presets run over a guest's
 *          picture, on small presets written here: a picture drawn
 *          through them into a framebuffer and read back. They need
 *          OpenGL 3, as on a display or under Xvfb, and skip without.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include <QFile>
#include <QGuiApplication>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QTemporaryDir>

#include <clocale>
#include <memory>

#include "qt_shaderchain.hpp"

extern "C" {
#include <86box/video.h>
}

namespace {

/* Turns the colours over as far as AMOUNT says */
const char *invert = R"(#pragma parameter AMOUNT "Amount" 1.0 0.0 1.0 0.1
#if defined(VERTEX)
in vec4 VertexCoord;
in vec4 TexCoord;
out vec2 uv;
uniform mat4 MVPMatrix;
void main()
{
    gl_Position = MVPMatrix * VertexCoord;
    uv          = TexCoord.xy;
}
#elif defined(FRAGMENT)
in vec2 uv;
out vec4 color;
uniform sampler2D Texture;
#ifdef PARAMETER_UNIFORM
uniform float AMOUNT;
#else
#define AMOUNT 1.0
#endif
void main()
{
    vec4 c = texture(Texture, uv);
    color  = vec4(mix(c.rgb, vec3(1.0) - c.rgb, AMOUNT), 1.0);
}
#endif
)";

/* An OpenGL 3 context on an offscreen surface, current while it lives */
class Context {
public:
    Context()
    {
        QSurfaceFormat format;
        format.setVersion(3, 2);
        format.setProfile(QSurfaceFormat::CoreProfile);
        surface.setFormat(format);
        surface.create();
        context.setFormat(format);
        made = context.create() && context.format().majorVersion() >= 3 && context.makeCurrent(&surface);
    }

    bool                   made = false;
    QOffscreenSurface      surface;
    QOpenGLContext         context;
    QOpenGLExtraFunctions *gl() { return context.extraFunctions(); }
};

/* A framebuffer the chain draws into, read back row by row from its top */
class Target {
public:
    Target(QOpenGLExtraFunctions *gl, const QSize &size)
        : gl(gl)
        , size(size)
    {
        gl->glGenTextures(1, &texture);
        gl->glBindTexture(GL_TEXTURE_2D, texture);
        gl->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, size.width(), size.height(), 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        gl->glBindTexture(GL_TEXTURE_2D, 0);
        gl->glGenFramebuffers(1, &framebuffer);
        gl->glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        gl->glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
        gl->glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }

    ~Target()
    {
        gl->glDeleteFramebuffers(1, &framebuffer);
        gl->glDeleteTextures(1, &texture);
    }

    /* The colour at x, y counted from the top, as 0xRRGGBB */
    unsigned pixel(int x, int y)
    {
        unsigned char rgba[4] = {};
        gl->glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        gl->glReadPixels(x, size.height() - 1 - y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        gl->glBindFramebuffer(GL_FRAMEBUFFER, 0);
        return (rgba[0] << 16) | (rgba[1] << 8) | rgba[2];
    }

    QOpenGLExtraFunctions *gl;
    QSize                  size;
    GLuint                 texture     = 0;
    GLuint                 framebuffer = 0;
};

class ShaderChainTest : public ::testing::Test {
protected:
    void SetUp() override
    {
        if (!context.made)
            GTEST_SKIP() << "No OpenGL 3 here";
        ASSERT_TRUE(folder.isValid());
        write("invert.glsl", invert);
        write("invert.glslp", "shaders = 1\nshader0 = invert.glsl\nfilter_linear0 = false\nscale_type0 = source\n");
        write("broken.glsl", "#if defined(VERTEX)\nvoid main() { not glsl }\n#elif defined(FRAGMENT)\nvoid main() { }\n#endif\n");
        write("broken.glslp", "shaders = 1\nshader0 = broken.glsl\n");
        chain = std::make_unique<ShaderChain>(*context.gl(), [this](const QString &, const QString &text) {
            reported.append(text);
        });
    }

    void TearDown() override
    {
        chain.reset();
    }

    void write(const QString &name, const QByteArray &text)
    {
        QFile file(folder.filePath(name));
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
        file.write(text);
    }

    QString path(const QString &name) const { return folder.filePath(name); }

    /* A 4 × 2 picture: red on its top row, blue on its bottom one */
    void drawPicture(Target &target)
    {
        const unsigned picture[] = { 0xffff0000, 0xffff0000, 0xffff0000, 0xffff0000,
                                     0xff0000ff, 0xff0000ff, 0xff0000ff, 0xff0000ff };
        chain->upload(picture, QSize(4, 2), 4);
        ShaderChain::Frame frame;
        frame.scene    = QSize(4, 2);
        frame.viewport = QRect(0, 0, 4, 2);
        frame.target   = target.framebuffer;
        chain->draw(frame);
    }

    Context                      context;
    QTemporaryDir                folder;
    std::unique_ptr<ShaderChain> chain;
    QStringList                  reported;
};

}

TEST_F(ShaderChainTest, DrawsThePictureThroughAPresetTheRightWayUp)
{
    ASSERT_TRUE(chain->load({ path("invert.glslp") }, false));
    Target target(context.gl(), QSize(4, 2));
    drawPicture(target);
    EXPECT_EQ(target.pixel(1, 0), 0x00ffffu);
    EXPECT_EQ(target.pixel(2, 1), 0xffff00u);
    EXPECT_TRUE(reported.isEmpty()) << reported.join('\n').toStdString();
}

TEST_F(ShaderChainTest, AParameterChangesWhatThePresetDraws)
{
    ASSERT_TRUE(chain->load({ path("invert.glslp") }, false));
    ASSERT_EQ(chain->shaders()->shaders[0].num_parameters, 1);
    chain->setParameter(0, "AMOUNT", 0.0f);
    Target target(context.gl(), QSize(4, 2));
    drawPicture(target);
    EXPECT_EQ(target.pixel(1, 0), 0xff0000u);
}

TEST_F(ShaderChainTest, PresetsRunInTheirOrder)
{
    ASSERT_TRUE(chain->load({ path("invert.glslp"), path("invert.glslp") }, false));
    chain->setParameter(1, "AMOUNT", 0.0f);
    Target target(context.gl(), QSize(4, 2));
    drawPicture(target);
    EXPECT_EQ(target.pixel(1, 0), 0x00ffffu);
}

TEST_F(ShaderChainTest, APresetThatFailsLeavesThePlainPictureAndSaysWhich)
{
    EXPECT_FALSE(chain->load({ path("invert.glslp"), path("broken.glslp") }, false));
    EXPECT_EQ(chain->failed(), 1);
    EXPECT_FALSE(reported.isEmpty());
    Target target(context.gl(), QSize(4, 2));
    drawPicture(target);
    EXPECT_EQ(target.pixel(1, 0), 0xff0000u);
    EXPECT_EQ(target.pixel(2, 1), 0x0000ffu);
}

TEST(ShaderChainSceneTest, ThePictureIsGivenAtItsScaleInItsShape)
{
    EXPECT_EQ(ShaderChain::sceneSize(QSize(640, 400), 1.0, FULLSCR_SCALE_FULL), QSize(640, 400));
    EXPECT_EQ(ShaderChain::sceneSize(QSize(640, 400), 2.0, FULLSCR_SCALE_FULL), QSize(1280, 800));
    EXPECT_EQ(ShaderChain::sceneSize(QSize(640, 400), 2.0, FULLSCR_SCALE_43), QSize(1066, 800));
}

int
main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    QGuiApplication app(argc, argv);
    /* As the app has it: presets write their numbers with points */
    setlocale(LC_NUMERIC, "C");
    return RUN_ALL_TESTS();
}
