/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          GLSL presets for the screen effects' tests, written to a
 *          folder of their own: invert.glslp turns the colours over as
 *          far as its AMOUNT setting says, broken.glslp does not compile.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef TEST_PRESETS_HPP
#define TEST_PRESETS_HPP

#include <QFile>
#include <QTemporaryDir>

namespace test_presets {

/* Turns the colours over as far as AMOUNT says */
inline const char *const invert = R"(#pragma parameter AMOUNT "Amount" 1.0 0.0 1.0 0.1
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

inline const char *const broken = "#if defined(VERTEX)\nvoid main() { not glsl }\n#elif defined(FRAGMENT)\nvoid main() { }\n#endif\n";

}

class TestPresets {
public:
    TestPresets()
    {
        written = folder.isValid() && write("invert.glsl", test_presets::invert)
            && write("invert.glslp", "shaders = 1\nshader0 = invert.glsl\nfilter_linear0 = false\nscale_type0 = source\n")
            && write("broken.glsl", test_presets::broken) && write("broken.glslp", "shaders = 1\nshader0 = broken.glsl\n");
    }

    bool    made() const { return written; }
    QString path(const QString &name) const { return folder.filePath(name); }

private:
    bool write(const QString &name, const QByteArray &text)
    {
        QFile file(folder.filePath(name));
        return file.open(QIODevice::WriteOnly) && (file.write(text) == text.size());
    }

    QTemporaryDir folder;
    bool          written = false;
};

#endif
