/*
 *  Copyright (C) 2026  The DOSBox-X Team
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License along
 *  with this program; if not, write to the Free Software Foundation, Inc.,
 *  51 Franklin Street, Fifth Floor, Boston, MA 02110-1301, USA.
 */

/* Renderer on the host GPU, through an offscreen OpenGL 3.2 core context of its own.
 *
 * Video memory is authoritative at creation and after synchronize(). Draws go to GPU copies of the clip region of
 * their colour target and their depth region, uploaded on first use. synchronize() writes back what was drawn and
 * keeps the copies; a later draw compares video memory with a snapshot and uploads the rows that changed. Scan-out
 * writes back only the copies it shows. The fragment shader follows ShadeSpan step by step in integer arithmetic.
 * Textures are decoded on the CPU by FetchTexel and filtered in the shader like SampleTexture.
 *
 * Approximate: blending is fixed function at 8 bits per channel, so a blend over an earlier blend since the last
 * synchronize() reads it unrounded to the target format, and dithering then comes before the blend. 32-bit depth
 * keeps 24 bits. Draws that sample what they write go to the software rasterizer.
 *
 * Texture memory, like video memory, must not change between synchronize() calls. */

#include <stdarg.h>
#include <stdint.h>

extern "C" {
#define HAVE_STDARG_H
#include <86box/86box.h>
}

#include "gfx3d_cpp_internal.h"

#ifdef ENABLE_GFX3D_LOG
int gfx3d_do_log = ENABLE_GFX3D_LOG;

static void
gfx3d_log(const char *fmt, ...)
{
    va_list ap;

    if (gfx3d_do_log) {
        va_start(ap, fmt);
        pclog_ex(fmt, ap);
        va_end(ap);
    }
}
#else
#    define gfx3d_log(fmt, ...)
#endif

#ifdef USE_GFX3D_OPENGL

#include <math.h>
#include <string.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <string>
#include <vector>

#include "gfx3d_gl.h"

namespace Gfx3D
{

namespace
{

/* ---- OpenGL entry points, loaded through HostGL ---- */

#define GFX3D_GL_FUNCTIONS(X)                                                                                          \
    X(void, ActiveTexture, (GLenum))                                                                                   \
    X(void, AttachShader, (GLuint, GLuint))                                                                            \
    X(void, BindAttribLocation, (GLuint, GLuint, const GLchar*))                                                       \
    X(void, BindBuffer, (GLenum, GLuint))                                                                              \
    X(void, BindFragDataLocation, (GLuint, GLuint, const GLchar*))                                                     \
    X(void, BindFramebuffer, (GLenum, GLuint))                                                                         \
    X(void, BindRenderbuffer, (GLenum, GLuint))                                                                        \
    X(void, BindTexture, (GLenum, GLuint))                                                                             \
    X(void, BindVertexArray, (GLuint))                                                                                 \
    X(void, BlendFuncSeparate, (GLenum, GLenum, GLenum, GLenum))                                                       \
    X(void, BufferData, (GLenum, GLsizeiptr, const void*, GLenum))                                                     \
    X(GLenum, CheckFramebufferStatus, (GLenum))                                                                        \
    X(void, ClearBufferfv, (GLenum, GLint, const GLfloat*))                                                            \
    X(void, ColorMaski, (GLuint, GLboolean, GLboolean, GLboolean, GLboolean))                                          \
    X(void, CompileShader, (GLuint))                                                                                   \
    X(GLuint, CreateProgram, (void))                                                                                   \
    X(GLuint, CreateShader, (GLenum))                                                                                  \
    X(void, DeleteBuffers, (GLsizei, const GLuint*))                                                                   \
    X(void, DeleteFramebuffers, (GLsizei, const GLuint*))                                                              \
    X(void, DeleteProgram, (GLuint))                                                                                   \
    X(void, DeleteRenderbuffers, (GLsizei, const GLuint*))                                                             \
    X(void, DeleteShader, (GLuint))                                                                                    \
    X(void, DeleteTextures, (GLsizei, const GLuint*))                                                                  \
    X(void, DeleteVertexArrays, (GLsizei, const GLuint*))                                                              \
    X(void, DepthFunc, (GLenum))                                                                                       \
    X(void, DepthMask, (GLboolean))                                                                                    \
    X(void, Disable, (GLenum))                                                                                         \
    X(void, Disablei, (GLenum, GLuint))                                                                                \
    X(void, DrawArrays, (GLenum, GLint, GLsizei))                                                                      \
    X(void, DrawBuffers, (GLsizei, const GLenum*))                                                                     \
    X(void, Enable, (GLenum))                                                                                          \
    X(void, Enablei, (GLenum, GLuint))                                                                                 \
    X(void, EnableVertexAttribArray, (GLuint))                                                                         \
    X(void, FramebufferRenderbuffer, (GLenum, GLenum, GLenum, GLuint))                                                 \
    X(void, FramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint))                                             \
    X(void, GenBuffers, (GLsizei, GLuint*))                                                                            \
    X(void, GenFramebuffers, (GLsizei, GLuint*))                                                                       \
    X(void, GenRenderbuffers, (GLsizei, GLuint*))                                                                      \
    X(void, GenTextures, (GLsizei, GLuint*))                                                                           \
    X(void, GenVertexArrays, (GLsizei, GLuint*))                                                                       \
    X(GLenum, GetError, (void))                                                                                        \
    X(void, GetIntegerv, (GLenum, GLint*))                                                                             \
    X(void, GetProgramInfoLog, (GLuint, GLsizei, GLsizei*, GLchar*))                                                   \
    X(void, GetProgramiv, (GLuint, GLenum, GLint*))                                                                    \
    X(void, GetShaderInfoLog, (GLuint, GLsizei, GLsizei*, GLchar*))                                                    \
    X(void, GetShaderiv, (GLuint, GLenum, GLint*))                                                                     \
    X(const GLubyte*, GetString, (GLenum))                                                                             \
    X(GLint, GetUniformLocation, (GLuint, const GLchar*))                                                              \
    X(void, LinkProgram, (GLuint))                                                                                     \
    X(void*, MapBufferRange, (GLenum, GLintptr, GLsizeiptr, GLbitfield))                                                 \
    X(void, PixelStorei, (GLenum, GLint))                                                                              \
    X(void, ReadBuffer, (GLenum))                                                                                      \
    X(void, ReadPixels, (GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void*))                                       \
    X(void, RenderbufferStorage, (GLenum, GLenum, GLsizei, GLsizei))                                                   \
    X(void, Scissor, (GLint, GLint, GLsizei, GLsizei))                                                                 \
    X(void, ShaderSource, (GLuint, GLsizei, const GLchar* const*, const GLint*))                                       \
    X(void, TexImage2D, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*))                  \
    X(void, TexParameteri, (GLenum, GLenum, GLint))                                                                    \
    X(void, TexSubImage2D, (GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void*))               \
    X(void, Uniform1f, (GLint, GLfloat))                                                                               \
    X(void, Uniform1i, (GLint, GLint))                                                                                 \
    X(void, Uniform1uiv, (GLint, GLsizei, const GLuint*))                                                               \
    X(void, Uniform1iv, (GLint, GLsizei, const GLint*))                                                                \
    X(void, Uniform2f, (GLint, GLfloat, GLfloat))                                                                      \
    X(void, Uniform2i, (GLint, GLint, GLint))                                                                          \
    X(void, Uniform3i, (GLint, GLint, GLint, GLint))                                                                   \
    X(void, Uniform4i, (GLint, GLint, GLint, GLint, GLint))                                                            \
    X(GLboolean, UnmapBuffer, (GLenum))                                                                                \
    X(void, UseProgram, (GLuint))                                                                                      \
    X(void, VertexAttribPointer, (GLuint, GLint, GLenum, GLboolean, GLsizei, const void*))                             \
    X(void, Viewport, (GLint, GLint, GLsizei, GLsizei))

struct GlApi
{
#define GFX3D_GL_MEMBER(ret, name, params) ret(APIENTRY* name) params = nullptr;
    GFX3D_GL_FUNCTIONS(GFX3D_GL_MEMBER)
#undef GFX3D_GL_MEMBER

    /** Loads every entry point from the current context; false when one is missing. */
    bool load(std::string& missing)
    {
#define GFX3D_GL_LOAD(ret, name, params)                                                                               \
    name = (ret(APIENTRY*) params)HostGL::ProcAddress("gl" #name);                                                   \
    if(!name && missing.empty())                                                                                       \
        missing = "gl" #name;
        GFX3D_GL_FUNCTIONS(GFX3D_GL_LOAD)
#undef GFX3D_GL_LOAD
        return missing.empty();
    }
};

/* Makes a context current for the scope and then restores the one before. */
class ContextScope
{
public:
    explicit ContextScope(HostGL::Context context)
        : saved_(HostGL::Current())
    {
        ok_ = context && (saved_ == context || HostGL::MakeCurrent(context));
    }
    ~ContextScope()
    {
        if(HostGL::Current() != saved_)
            HostGL::MakeCurrent(saved_);
    }
    ContextScope(const ContextScope&)            = delete;
    ContextScope& operator=(const ContextScope&) = delete;

    bool ok() const
    {
        return ok_;
    }

private:
    HostGL::Context saved_;
    bool            ok_ = false;
};

/* ---- Shaders ---- */

const char* const kDrawVertexShader = R"(
in vec4 a_position; /* x, y in pixels, z, w */
in vec4 a_color;
in vec4 a_specular; /* specular rgb, fog */
in vec4 a_texcoord;

uniform vec2 u_size;

noperspective out vec4 v_color;
noperspective out vec4 v_specular;
noperspective out vec4 v_texcoord; /* s, t, w, z */
noperspective out vec2 v_texcoord1;
flat out vec4          v_flat_color;
flat out vec4          v_flat_specular;

void main()
{
    v_color         = a_color;
    v_flat_color    = a_color;
    v_specular      = a_specular;
    v_flat_specular = a_specular;
    v_texcoord      = vec4(a_texcoord.xy, a_position.w, a_position.z);
    v_texcoord1     = a_texcoord.zw;
    gl_Position     = vec4(a_position.xy * (2.0 / u_size) - 1.0, 0.0, 1.0);
}
)";

/* ShadeSpan per fragment; the depth test, depth write and blend that follow are fixed function. */
const char* const kDrawFragmentShader = R"(
noperspective in vec4 v_color;
noperspective in vec4 v_specular;
noperspective in vec4 v_texcoord;
noperspective in vec2 v_texcoord1;
flat in vec4          v_flat_color;
flat in vec4          v_flat_specular;

uniform bool       u_gouraud;
uniform int  u_function;
uniform bool u_texture_alpha;
uniform usampler2D u_texture0, u_texture1;

struct TextureParams
{
    bool  enabled;
    float texel_offset;
    ivec2 log2_size;
    int   levels;
    int   level_row[MAX_LEVELS];
    ivec2 wrap;
    bvec2 linear; /* magnification, minification */
    int   mip;
    bool  derive_lod;
    bool  fixed_lod;
    float lod;
    float lod_bias;
};
uniform TextureParams u_tex[2];
uniform bool u_register_combiner;
uniform uint u_input_alpha[2], u_input_color[2], u_constant[2];
uniform uint u_output_alpha[2], u_output_color[2], u_final[2];
uniform bool       u_specular;
uniform bool       u_fog;
uniform ivec3      u_fog_color;
uniform bool       u_alpha_test;
uniform int        u_alpha_func;
uniform int        u_alpha_ref;
uniform int        u_source_color;
uniform bool       u_dither;
uniform ivec3      u_dither_bits;
uniform bool       u_quantize;
uniform int        u_target_mix;
uniform ivec4      u_target_bits; /* r g b a kept by the target format, 0 for a channel that reads as 255 */
uniform float      u_depth_scale; /* 2^depth_bits */
uniform float      u_depth_unit;  /* 2^-depth_bits */
uniform int        u_depth_max;

out vec4 o_color;
out vec4 o_written;

const uint kBayer[16] = uint[16](BAYER);

uint Clamp255(float v)
{
    return v <= 0.0 ? 0u : (v >= 255.0 ? 255u : uint(v));
}

uvec4 Clamp255(vec4 v)
{
    return uvec4(Clamp255(v.r), Clamp255(v.g), Clamp255(v.b), Clamp255(v.a));
}

uint Mul8(uint a, uint b)
{
    return (a * b + 127u) / 255u;
}

uvec3 Mul8(uvec3 a, uvec3 b)
{
    return (a * b + 127u) / 255u;
}

uvec4 Lerp(uvec4 a, uvec4 b, uint f)
{
    return (a * (256u - f) + b * f) >> 8u;
}

bool Compare(int func, uint value, uint reference)
{
    switch(func)
    {
    case CMP_NEVER:
        return false;
    case CMP_LESS:
        return value < reference;
    case CMP_EQUAL:
        return value == reference;
    case CMP_LESS_EQUAL:
        return value <= reference;
    case CMP_GREATER:
        return value > reference;
    case CMP_NOT_EQUAL:
        return value != reference;
    case CMP_GREATER_EQUAL:
        return value >= reference;
    default:
        return true;
    }
}

int WrapCoord(int c, int n, int mode)
{
    if(mode == WRAP_CLAMP)
        return clamp(c, 0, n - 1);
    if(mode == WRAP_MIRROR)
    {
        int m = c & (2 * n - 1);
        return m >= n ? 2 * n - 1 - m : m;
    }
    return c & (n - 1);
}

ivec2 LevelSize(TextureParams tex, int level)
{
    return ivec2(1) << max(tex.log2_size - ivec2(level), ivec2(0));
}

uvec4 Fetch(usampler2D image, TextureParams tex, int level, ivec2 size, int u, int v, out bool keyed)
{
    ivec2 at    = ivec2(WrapCoord(u, size.x, tex.wrap.x), tex.level_row[level] + WrapCoord(v, size.y, tex.wrap.y));
    uvec4 texel = texelFetch(image, at, 0);
    keyed       = texel.a > 255u;
    return keyed ? uvec4(0u) : texel;
}

uvec4 SampleLevel(usampler2D image, TextureParams tex, int level, vec2 st, bool linear, out bool keyed)
{
    ivec2 size = LevelSize(tex, level);
    vec2  f    = st * vec2(size) + vec2(tex.texel_offset);
    if(!linear)
        return Fetch(image, tex, level, size, int(floor(f.x)), int(floor(f.y)), keyed);

    vec2  g = f - 0.5;
    ivec2 i = ivec2(floor(g));
    uvec2 w = uvec2((g - vec2(i)) * 256.0);
    bool  k00, k10, k01, k11;
    uvec4 t00 = Fetch(image, tex, level, size, i.x, i.y, k00);
    uvec4 t10 = Fetch(image, tex, level, size, i.x + 1, i.y, k10);
    uvec4 t01 = Fetch(image, tex, level, size, i.x, i.y + 1, k01);
    uvec4 t11 = Fetch(image, tex, level, size, i.x + 1, i.y + 1, k11);
    keyed     = k00 && k10 && k01 && k11;
    return Lerp(Lerp(t00, t10, w.x), Lerp(t01, t11, w.x), w.y);
}

uvec4 SampleTexture(usampler2D image, TextureParams tex, vec2 st, float derived_lod, out bool keyed)
{
    float lod    = (tex.fixed_lod ? tex.lod : derived_lod) + tex.lod_bias;
    bool  linear = lod > 0.0 ? tex.linear.y : tex.linear.x;
    int   last   = max(tex.levels - 1, 0);
    if(tex.mip == MIP_NONE || last == 0 || lod <= 0.0)
        return SampleLevel(image, tex, 0, st, linear, keyed);
    if(tex.mip == MIP_NEAREST)
        return SampleLevel(image, tex, min(int(floor(min(lod, 64.0) + 0.5)), last), st, linear, keyed);

    int level = int(floor(min(lod, 64.0)));
    if(level >= last)
        return SampleLevel(image, tex, last, st, linear, keyed);
    uint  f = uint((lod - float(level)) * 256.0);
    bool  k0, k1;
    uvec4 c0 = SampleLevel(image, tex, level, st, linear, k0);
    uvec4 c1 = SampleLevel(image, tex, level + 1, st, linear, k1);
    keyed    = k0 && k1;
    return Lerp(c0, c1, f);
}

/* TextureLod; dx and dy are the screen-space derivatives of v_texcoord. */
float TextureLod(TextureParams tex, vec2 st, vec3 dx, vec3 dy)
{
    vec2  ddx = dx.xy, ddy = dy.xy;
    float w   = v_texcoord.z;
    if(w != 0.0)
    {
        float iw = 1.0 / w;
        ddx      = (dx.xy - st * dx.z) * iw;
        ddy      = (dy.xy - st * dy.z) * iw;
    }
    vec2 size  = vec2(ivec2(1) << tex.log2_size);
    ddx       *= size;
    ddy       *= size;
    float rho2 = max(dot(ddx, ddx), dot(ddy, ddy));
    return rho2 > 0.0 ? 0.5 * log2(rho2) : -16.0;
}

uvec4 SampleUnit(usampler2D image, TextureParams tex, vec2 stw, out bool keyed)
{
    vec3 st_weight = vec3(stw, v_texcoord.z);
    vec3 dx = dFdx(st_weight), dy = dFdy(st_weight);
    vec2 st = st_weight.z == 0.0 ? stw : stw / st_weight.z;
    return SampleTexture(image, tex, st, tex.derive_lod ? TextureLod(tex, st, dx, dy) : 0.0, keyed);
}

vec4 CombinerInput(vec4 registers[16], uint field, bool alpha)
{
    vec4 source = registers[int(field & 15u)];
    vec4 value = (field & 16u) != 0u ? source.aaaa : (alpha ? source.bbbb : source);
    vec4 positive = max(value, 0.0);
    switch(field >> 5u)
    {
    case 0u: return positive;
    case 1u: return 1.0 - positive;
    case 2u: return 2.0 * positive - 1.0;
    case 3u: return 1.0 - 2.0 * positive;
    case 4u: return positive - 0.5;
    case 5u: return 0.5 - positive;
    case 6u: return value;
    default: return -value;
    }
}

void CombinerOutputs(vec4 registers[16], uint input_word, uint output_word, bool alpha, out vec4 result[3])
{
    if((output_word & 4095u) == 0u)
        return;
    vec4 ab = CombinerInput(registers, input_word >> 24u, alpha) *
              CombinerInput(registers, (input_word >> 16u) & 255u, alpha);
    vec4 cd = CombinerInput(registers, (input_word >> 8u) & 255u, alpha) *
              CombinerInput(registers, input_word & 255u, alpha);
    if(!alpha && (output_word & 8192u) != 0u)
        ab = vec4((ab.r + ab.g) + ab.b);
    if(!alpha && (output_word & 4096u) != 0u)
        cd = vec4((cd.r + cd.g) + cd.b);
    vec4 sum = (output_word & 16384u) != 0u ? (registers[12].a >= 0.5 ? cd : ab) : ab + cd;
    const float scales[4] = float[4](1.0, 2.0, 4.0, 0.5);
    float scale = scales[int((output_word >> 16u) & 3u)];
    float bias = (output_word & 32768u) != 0u ? -0.5 : 0.0;
    result[0] = clamp((ab + bias) * scale, -1.0, 1.0);
    result[1] = clamp((cd + bias) * scale, -1.0, 1.0);
    result[2] = clamp((sum + bias) * scale, -1.0, 1.0);
}

vec4 UnpackARGB(uint packed_color)
{
    return vec4(uvec4(packed_color >> 16u, packed_color >> 8u, packed_color, packed_color >> 24u) & 255u) / 255.0;
}

uvec4 RegisterCombine(uvec4 primary, uvec3 secondary, uvec4 tex0, uvec4 tex1)
{
    vec4 registers[16];
    for(int i = 0; i < 16; ++i)
        registers[i] = vec4(0.0);
    registers[1] = UnpackARGB(u_constant[0]);
    registers[2] = UnpackARGB(u_constant[1]);
    registers[3] = vec4(uvec4(uvec3(u_fog_color), Clamp255(v_specular.a * 255.0))) / 255.0;
    registers[4] = vec4(primary) / 255.0;
    registers[5] = vec4(uvec4(secondary, 0u)) / 255.0;
    registers[8] = vec4(tex0) / 255.0;
    registers[9] = vec4(tex1) / 255.0;
    registers[12].a = registers[8].a;

    int stages = min(int((u_output_color[1] >> 28u) & 3u), 2);
    for(int stage = 0; stage < stages; ++stage)
    {
        uint rgb_out = u_output_color[stage], alpha_out = u_output_alpha[stage];
        vec4 colors[3], alphas[3];
        CombinerOutputs(registers, u_input_color[stage], rgb_out, false, colors);
        CombinerOutputs(registers, u_input_alpha[stage], alpha_out, true, alphas);
        const uint shifts[3] = uint[3](4u, 0u, 8u);
        for(int pair = 0; pair < 3; ++pair)
        {
            int rgb_dest = int((rgb_out >> shifts[pair]) & 15u);
            int alpha_dest = int((alpha_out >> shifts[pair]) & 15u);
            if(rgb_dest != 0)
                registers[rgb_dest].rgb = colors[pair].rgb;
            if(alpha_dest != 0)
                registers[alpha_dest].a = alphas[pair].r;
        }
    }

    uint final1 = u_final[1], final0 = u_final[0];
    vec3 sum = registers[12].rgb + registers[5].rgb;
    registers[14].rgb = (final1 & 128u) != 0u ? min(sum, 1.0) : sum;
    registers[15].rgb = (CombinerInput(registers, final1 >> 24u, false) *
                         CombinerInput(registers, (final1 >> 16u) & 255u, false)).rgb;
    vec3 a = CombinerInput(registers, final0 >> 24u, false).rgb;
    vec3 b = CombinerInput(registers, (final0 >> 16u) & 255u, false).rgb;
    vec3 c = CombinerInput(registers, (final0 >> 8u) & 255u, false).rgb;
    vec3 d = CombinerInput(registers, final0 & 255u, false).rgb;
    float alpha = CombinerInput(registers, (final1 >> 8u) & 255u, true).r;
    return uvec4(clamp(vec4(a * b + (1.0 - a) * c + d, alpha), 0.0, 1.0) * 255.0 + 0.5);
}

uvec4 Combine(uvec4 tex, uvec4 diffuse)
{
    uvec3 rgb;
    if(u_function == FN_REPLACE || u_function == FN_DECAL)
        rgb = tex.rgb;
    else if(u_function == FN_DECAL_ALPHA)
        rgb = (diffuse.rgb * (255u - tex.a) + tex.rgb * tex.a + 127u) / 255u;
    else if(u_function == FN_ADD)
        rgb = min(tex.rgb + diffuse.rgb, uvec3(255u));
    else
        rgb = Mul8(tex.rgb, diffuse.rgb);

    uint a;
    if(u_function == FN_REPLACE)
        a = tex.a;
    else if(u_function == FN_DECAL || u_function == FN_DECAL_ALPHA)
        a = diffuse.a;
    else if(u_function == FN_MODULATE)
        a = u_texture_alpha ? tex.a : diffuse.a;
    else
        a = Mul8(tex.a, diffuse.a);
    return uvec4(rgb, a);
}

uvec4 Dither(uvec4 c)
{
    ivec2 p = ivec2(gl_FragCoord.xy);
    uint  d = kBayer[(p.y & 3) * 4 + (p.x & 3)];
    c.rgb   = min(c.rgb + ((d * (uvec3(256u) >> uvec3(u_dither_bits))) >> 4u), uvec3(255u));
    return c;
}

/* v, bits wide, replicated over 8 bits as UnpackColor expands it */
uint Expand(uint v, int bits)
{
    uint r = 0u;
    for(int s = 8 - bits; s > -bits; s -= bits)
        r |= s >= 0 ? v << uint(s) : v >> uint(-s);
    return r & 255u;
}

/* UnpackColor(PackColor(c)) for the target format */
uvec4 Quantize(uvec4 c)
{
    if(u_target_mix == MIX_LUMA)
        c.rgb = uvec3((c.r * 77u + c.g * 151u + c.b * 28u) >> 8u);
    else if(u_target_mix == MIX_INTENSITY)
        c.gb = c.rr;
    uvec4 q;
    for(int i = 0; i < 4; i++)
        q[i] = u_target_bits[i] == 0 ? 255u : Expand(c[i] >> uint(8 - u_target_bits[i]), u_target_bits[i]);
    return q;
}

/* (z clamped) * (2^bits - 1) rounded down as ShadeSpan does, in units of 2^-bits so the value is exact */
float Depth(float z)
{
    float zc = clamp(z, 0.0, 1.0);
    uint  q;
    if(zc >= 1.0)
        q = uint(u_depth_max);
    else
    {
        float x = zc * u_depth_scale, i = floor(x);
        q       = uint(i) - ((x - i) < zc ? 1u : 0u);
    }
    return float(q) * u_depth_unit;
}

void main()
{
    uvec4 color = Clamp255(u_gouraud ? v_color : v_flat_color);
    vec3 specular = u_gouraud ? v_specular.rgb : v_flat_specular.rgb;
    bool keyed;
    uvec4 tex0 = u_tex[0].enabled ? SampleUnit(u_texture0, u_tex[0], v_texcoord.xy, keyed) : uvec4(0u);
    if(u_register_combiner)
    {
        uvec4 tex1 = u_tex[1].enabled ? SampleUnit(u_texture1, u_tex[1], v_texcoord1, keyed) : uvec4(0u);
        color = RegisterCombine(color, Clamp255(vec4(specular, 0.0)).rgb, tex0, tex1);
    }
    else if(u_tex[0].enabled)
    {
        if(keyed)
            discard;
        color = Combine(tex0, color);
    }
    if(u_specular)
        color.rgb = min(color.rgb + Clamp255(vec4(specular, 0.0)).rgb, uvec3(255u));
    if(u_alpha_test && !Compare(u_alpha_func, color.a, uint(u_alpha_ref)))
        discard;
    if(u_source_color == SOURCE_INVERT)
        color = uvec4(255u) - color;
    else if(u_source_color == SOURCE_INVERT_ALPHA)
        color.a = 255u - color.a;
    else if(u_source_color == SOURCE_OPAQUE)
        color.a = 255u;
    if(u_fog)
    {
        uint f    = Clamp255(v_specular.a * 255.0);
        color.rgb = (color.rgb * f + uvec3(u_fog_color) * (255u - f) + 127u) / 255u;
    }
    if(u_dither)
        color = Dither(color);
    if(u_quantize)
        color = Quantize(color);

    o_color      = vec4(color) / 255.0;
    o_written    = vec4(1.0);
    gl_FragDepth = Depth(v_texcoord.w);
}
)";

/* A triangle over the viewport for copies within a scissor rectangle. */
const char* const kFullscreenVertexShader = R"(
void main()
{
    vec2 p      = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

const char* const kDepthFragmentShader = R"(
uniform sampler2D u_source;
uniform ivec2     u_origin;

void main()
{
    gl_FragDepth = texelFetch(u_source, ivec2(gl_FragCoord.xy) - u_origin, 0).r;
}
)";

const char* const kRgb565CopyFragmentShader = R"(
uniform sampler2D u_source;
uniform ivec2 u_origin;
out vec4 o_color;
out vec4 o_written;

void main()
{
    vec3 rgba = texelFetch(u_source, ivec2(gl_FragCoord.xy) + u_origin, 0).rgb;
    uvec3 c = uvec3(rgba * 255.0 + 0.5) >> uvec3(3, 2, 3);
    c = (c << uvec3(3, 2, 3)) | (c >> uvec3(2, 4, 2));
    o_color = vec4(vec3(c) / 255.0, 1.0);
    o_written = vec4(1.0);
}
)";

enum class Mix : int
{
    Channels,
    Luma,      /* red, green and blue are one value of their weighted sum */
    Intensity, /* red, green and blue are one value taken from red */
};

/* How a colour target format keeps colour, as UnpackColor(PackColor(c)) sees it. */
struct TargetLayout
{
    Mix          mix;
    unsigned int bits[4]; /* red, green, blue, alpha; 0 for a channel that reads as 255 */
};

TargetLayout LayoutOf(PixelFormat format)
{
    switch(format)
    {
    case PixelFormat::RGB332:
        return { Mix::Channels, { 3, 3, 2, 0 } };
    case PixelFormat::ARGB1555:
        return { Mix::Channels, { 5, 5, 5, 1 } };
    case PixelFormat::XRGB1555:
        return { Mix::Channels, { 5, 5, 5, 0 } };
    case PixelFormat::RGB565:
        return { Mix::Channels, { 5, 6, 5, 0 } };
    case PixelFormat::ARGB4444:
        return { Mix::Channels, { 4, 4, 4, 4 } };
    case PixelFormat::RGB888:
    case PixelFormat::XRGB8888:
        return { Mix::Channels, { 8, 8, 8, 0 } };
    case PixelFormat::ARGB8888:
        return { Mix::Channels, { 8, 8, 8, 8 } };
    case PixelFormat::AI44:
        return { Mix::Intensity, { 4, 4, 4, 4 } };
    case PixelFormat::A8:
        return { Mix::Channels, { 0, 0, 0, 8 } };
    case PixelFormat::Y8:
        return { Mix::Luma, { 8, 8, 8, 0 } };
    default: /* CI8 packs every colour to 0 */
        return { Mix::Channels, { 0, 0, 0, 0 } };
    }
}

/* Packed bits that GL channel i (red, green, blue, alpha) of a target ends up in. */
uint32_t PackedBits(PixelFormat format, const TargetLayout& layout, unsigned int i)
{
    static const uint32_t kChannel[4] = { 0x00FF0000u, 0x0000FF00u, 0x000000FFu, 0xFF000000u };
    uint32_t              source      = kChannel[i];
    if(i < 3 && layout.mix == Mix::Luma)
        source = 0x00FFFFFFu;
    else if(i < 3 && layout.mix == Mix::Intensity)
        source = kChannel[0];
    return PackColor(format, source);
}

std::string ShaderPrologue()
{
    std::string s      = "#version 150\n";
    const auto  define = [&s](const char* name, int value)
    {
        s += std::string("#define ") + name + " " + std::to_string(value) + "\n";
    };
    define("MAX_LEVELS", (int)Texture::MaxLevels);
    define("FN_REPLACE", (int)TextureFunction::Replace);
    define("FN_MODULATE", (int)TextureFunction::Modulate);
    define("FN_DECAL", (int)TextureFunction::Decal);
    define("FN_DECAL_ALPHA", (int)TextureFunction::DecalAlpha);
    define("FN_ADD", (int)TextureFunction::Add);
    define("SOURCE_INVERT", (int)SourceColor::Invert);
    define("SOURCE_INVERT_ALPHA", (int)SourceColor::InvertAlpha);
    define("SOURCE_OPAQUE", (int)SourceColor::Opaque);
    define("WRAP_MIRROR", (int)Wrap::Mirror);
    define("WRAP_CLAMP", (int)Wrap::Clamp);
    define("MIP_NONE", (int)MipFilter::None);
    define("MIP_NEAREST", (int)MipFilter::Nearest);
    define("CMP_NEVER", (int)Compare::Never);
    define("CMP_LESS", (int)Compare::Less);
    define("CMP_EQUAL", (int)Compare::Equal);
    define("CMP_LESS_EQUAL", (int)Compare::LessEqual);
    define("CMP_GREATER", (int)Compare::Greater);
    define("CMP_NOT_EQUAL", (int)Compare::NotEqual);
    define("CMP_GREATER_EQUAL", (int)Compare::GreaterEqual);
    define("MIX_LUMA", (int)Mix::Luma);
    define("MIX_INTENSITY", (int)Mix::Intensity);
    std::string bayer;
    for(unsigned int i = 0; i < 16; i++)
        bayer += (i ? ", " : "") + std::to_string(kBayer4[i / 4][i % 4]) + "u";
    s += "#define BAYER " + bayer + "\n";
    return s;
}

#define GFX3D_DRAW_UNIFORMS(X)                                                                                         \
    X(size)                                                                                                            \
    X(gouraud)                                                                                                         \
    X(function)                                                                                                        \
    X(texture_alpha)                                                                                                   \
    X(specular)                                                                                                        \
    X(fog)                                                                                                             \
    X(fog_color)                                                                                                       \
    X(alpha_test)                                                                                                      \
    X(alpha_func)                                                                                                      \
    X(alpha_ref)                                                                                                       \
    X(source_color)                                                                                                    \
    X(dither)                                                                                                          \
    X(dither_bits)                                                                                                     \
    X(quantize)                                                                                                        \
    X(target_mix)                                                                                                      \
    X(target_bits)                                                                                                     \
    X(depth_scale)                                                                                                     \
    X(depth_unit)                                                                                                      \
    X(depth_max) \
    X(register_combiner) \
    X(input_alpha) \
    X(input_color) \
    X(constant) \
    X(output_alpha) \
    X(output_color) \
    X(final)

struct DrawUniforms
{
#define GFX3D_UNIFORM_MEMBER(name) GLint name = -1;
    GFX3D_DRAW_UNIFORMS(GFX3D_UNIFORM_MEMBER)
#undef GFX3D_UNIFORM_MEMBER
};

#define GFX3D_TEXTURE_UNIFORMS(X) \
    X(enabled) \
    X(texel_offset) \
    X(log2_size) \
    X(levels) \
    X(level_row) \
    X(wrap) \
    X(linear) \
    X(mip) \
    X(derive_lod) \
    X(fixed_lod) \
    X(lod) \
    X(lod_bias)

struct TextureUniforms
{
#define GFX3D_UNIFORM_MEMBER(name) GLint name = -1;
    GFX3D_TEXTURE_UNIFORMS(GFX3D_UNIFORM_MEMBER)
#undef GFX3D_UNIFORM_MEMBER
};

enum VertexAttribute : GLuint
{
    kPosition,
    kColor,
    kSpecular,
    kTexcoord
};

/* x y z w, r g b a, specular r g b, fog, s t for each texture */
const unsigned int kFloatsPerVertex = 16;
const size_t       kBatchFloats     = 3 * 8192 * kFloatsPerVertex;
const size_t       kTextureBudget   = (size_t)256 << 20; /* decoded texture bytes kept across synchronize() */
const size_t       kMaxSurfaces     = 32;
const GLint        kTextureUnit     = 0;
const GLint        kDepthSourceUnit = 2;

/* ---- Memory regions ---- */

struct Rect
{
    int left = 0, top = 0, right = 0, bottom = 0; /* right and bottom exclusive */

    bool empty() const
    {
        return right <= left || bottom <= top;
    }
    int width() const
    {
        return right - left;
    }
    int height() const
    {
        return bottom - top;
    }
    bool contains(const Rect& r) const
    {
        return r.left >= left && r.top >= top && r.right <= right && r.bottom <= bottom;
    }
    bool operator==(const Rect& r) const
    {
        return left == r.left && top == r.top && right == r.right && bottom == r.bottom;
    }
    Rect united(const Rect& r) const
    {
        Rect u;
        u.left   = std::min(left, r.left);
        u.top    = std::min(top, r.top);
        u.right  = std::max(right, r.right);
        u.bottom = std::max(bottom, r.bottom);
        return u;
    }
};

/* Bytes [begin, end) of memory; addresses may lie beyond it. */
struct Span
{
    uint64_t begin = 0, end = 0;

    bool overlaps(const Span& s) const
    {
        return begin < s.end && s.begin < end;
    }
};

bool Overlaps(const std::vector<Span>& spans, const Span& s)
{
    for(const Span& each : spans)
        if(each.overlaps(s))
            return true;
    return false;
}

/* Bytes the rows of a rectangle cover in a surface. */
Span SpanOf(uint32_t offset, uint32_t pitch, unsigned int bytes, const Rect& r)
{
    Span s;
    if(r.empty())
        return s;
    s.begin = offset + (uint64_t)r.top * pitch + (uint64_t)r.left * bytes;
    s.end   = offset + (uint64_t)(r.bottom - 1) * pitch + (uint64_t)r.right * bytes;
    return s;
}

/* Address of a pixel when all its bytes are inside the memory. */
bool PixelAddress(const Memory& mem, uint32_t offset, uint32_t pitch, unsigned int bytes, int x, int y, uint32_t& addr)
{
    const uint64_t a = offset + (uint64_t)y * pitch + (uint64_t)x * bytes;
    if(a + bytes > mem.size)
        return false;
    addr = (uint32_t)a;
    return true;
}

unsigned int LevelWidth(const Texture& tex, unsigned int level)
{
    return 1u << ((tex.log2_width > level) ? tex.log2_width - level : 0u);
}

unsigned int LevelHeight(const Texture& tex, unsigned int level)
{
    return 1u << ((tex.log2_height > level) ? tex.log2_height - level : 0u);
}

unsigned int LevelCount(const Texture& tex)
{
    return std::min(std::max(tex.levels, 1u), Texture::MaxLevels);
}

bool IsPaletted(PixelFormat format)
{
    return format == PixelFormat::CI4 || format == PixelFormat::CI8;
}

/* Bytes of texel memory each level reads. */
std::vector<Span> TextureSpans(const Texture& tex)
{
    std::vector<Span> spans;
    for(unsigned int level = 0; level < LevelCount(tex); level++)
    {
        const uint64_t w = LevelWidth(tex, level), h = LevelHeight(tex, level);
        const uint64_t pitch = !tex.morton_order && !tex.compact_morton && tex.level_pitch[level] ? tex.level_pitch[level] : w;
        const uint64_t last  = (h - 1) * pitch + (w - 1); /* highest texel index */
        Span           s;
        s.begin = tex.level_offset[level];
        if(tex.format == PixelFormat::CI4)
            s.end = s.begin + (last >> 1u) + 1;
        else
            s.end = s.begin + (last + 1) * BytesPerPixel(tex.format);
        spans.push_back(s);
    }
    return spans;
}

/* The bytes of the spans, 0 beyond the memory as the texel fetch reads them. */
std::vector<uint8_t> Snapshot(const Memory& mem, const std::vector<Span>& spans)
{
    std::vector<uint8_t> bytes;
    for(const Span& s : spans)
    {
        const size_t at = bytes.size();
        bytes.resize(at + (size_t)(s.end - s.begin), 0);
        if(s.begin >= mem.size)
            continue;
        const uint32_t end = std::min(s.end, (uint64_t)mem.size);
        ForEachMemorySpan(mem, s.begin, end, [&](const uint8_t* backing, uint32_t offset, uint32_t count)
        {
            memcpy(bytes.data() + at + offset, backing, count);
            return true;
        });
    }
    return bytes;
}

/* Checks the cached bytes without constructing another snapshot of the texture. */
bool SnapshotMatches(const Memory& mem, const std::vector<Span>& spans, const std::vector<uint8_t>& bytes)
{
    size_t position = 0;
    for(const Span& span : spans)
    {
        const size_t count = (size_t)(span.end - span.begin);
        if(count > bytes.size() - position)
            return false;
        const size_t mapped = (span.begin < mem.size)
                                  ? (size_t)(std::min<uint64_t>(span.end, mem.size) - span.begin)
                                  : 0;
        if(mapped && !ForEachMemorySpan(mem, span.begin, span.begin + mapped,
                                        [&](const uint8_t* backing, uint32_t offset, uint32_t size)
        {
            return memcmp(backing, bytes.data() + position + offset, size) == 0;
        }))
            return false;
        for(size_t i = mapped; i < count; i++)
            if(bytes[position + i])
                return false;
        position += count;
    }
    return position == bytes.size();
}

/* Depth as the GPU holds it: z * 2^-bits, exact up to 24 bits. */
float ToDepth(uint32_t z, unsigned int bits)
{
    return (float)std::ldexp((double)z, -(int)bits);
}

uint32_t FromDepth(float d, double scale, uint32_t zmax)
{
    const double z = std::floor((double)d * scale + 0.5);
    return (z <= 0.0) ? 0u : (z >= (double)zmax ? zmax : (uint32_t)z);
}

int NextPowerOfTwo(int v)
{
    int p = 1;
    while(p < v)
        p <<= 1;
    return p;
}

GLenum GlCompare(Compare func)
{
    switch(func)
    {
    case Compare::Never:
        return GL_NEVER;
    case Compare::Less:
        return GL_LESS;
    case Compare::Equal:
        return GL_EQUAL;
    case Compare::LessEqual:
        return GL_LEQUAL;
    case Compare::Greater:
        return GL_GREATER;
    case Compare::NotEqual:
        return GL_NOTEQUAL;
    case Compare::GreaterEqual:
        return GL_GEQUAL;
    default:
        return GL_ALWAYS;
    }
}

GLenum GlBlendFactor(BlendFactor f)
{
    switch(f)
    {
    case BlendFactor::Zero:
        return GL_ZERO;
    case BlendFactor::SrcColor:
        return GL_SRC_COLOR;
    case BlendFactor::InvSrcColor:
        return GL_ONE_MINUS_SRC_COLOR;
    case BlendFactor::SrcAlpha:
        return GL_SRC_ALPHA;
    case BlendFactor::InvSrcAlpha:
        return GL_ONE_MINUS_SRC_ALPHA;
    case BlendFactor::DstAlpha:
        return GL_DST_ALPHA;
    case BlendFactor::InvDstAlpha:
        return GL_ONE_MINUS_DST_ALPHA;
    case BlendFactor::DstColor:
        return GL_DST_COLOR;
    case BlendFactor::InvDstColor:
        return GL_ONE_MINUS_DST_COLOR;
    case BlendFactor::SrcAlphaSaturate:
        return GL_SRC_ALPHA_SATURATE;
    default:
        return GL_ONE;
    }
}

/* ---- GPU copies of video memory ---- */

struct Surface
{
    uint32_t     offset = 0, pitch = 0;
    unsigned int bytes = 0; /* per pixel */
    Rect         valid;     /* region the GPU copy holds; empty when video memory holds the only copy */
    int          width = 0, height = 0;
    bool                 dirty   = false; /* drawn since video memory last matched */
    unsigned int         used    = 0;     /* epoch of the last use */
    unsigned int         checked = 0;     /* epoch at which video memory matched snapshot */
    std::vector<uint8_t> snapshot;        /* video memory under valid, row after row, when it last matched */
};

struct ColorSurface : Surface
{
    PixelFormat format     = PixelFormat::RGB565;
    uint32_t    write_mask = 0; /* every color_write_mask drawn with since the upload */
    bool        copy_safe  = true; /* full pixel writes with no overlapping CPU writes */
    bool        packed_copy = false; /* the entire valid region was replaced with exact RGB565 */
    GLuint      color      = 0;
    GLuint      written    = 0; /* red to alpha: byte 0 to 3 of the pixel was written */

    bool sameTarget(const ColorSurface& s) const
    {
        return offset == s.offset && pitch == s.pitch && format == s.format;
    }
};

struct DepthSurface : Surface
{
    unsigned int bits   = 16;
    GLuint       buffer = 0;

    uint32_t max() const
    {
        return (bits >= 32) ? 0xFFFFFFFFu : ((1u << bits) - 1u);
    }
    bool sameTarget(const DepthSurface& s) const
    {
        return offset == s.offset && pitch == s.pitch && bits == s.bits;
    }
};

ColorSurface ColorTarget(const State& st)
{
    ColorSurface target;
    target.offset = st.color_offset;
    target.pitch  = st.color_pitch;
    target.bytes  = BytesPerPixel(st.color_format);
    target.format = st.color_format;
    return target;
}

DepthSurface DepthTarget(const State& st)
{
    DepthSurface target;
    target.offset = st.depth_offset;
    target.pitch  = st.depth_pitch;
    target.bits   = std::min(std::max(st.depth_bits, 1u), 32u);
    target.bytes  = (st.depth_bits == 16) ? 2u : 4u;
    return target;
}

template <class S>
S* Find(const std::vector<std::unique_ptr<S>>& surfaces, const S& target)
{
    for(const auto& each : surfaces)
        if(each->sameTarget(target))
            return each.get();
    return nullptr;
}

/* Region the GPU copy of a target holds once a draw clipped to clip has it. */
Rect Wanted(const Surface* s, const Rect& clip)
{
    return (s && !s->valid.empty()) ? s->valid.united(clip) : clip;
}

Span SpanOf(const Surface& s, const Rect& r)
{
    return SpanOf(s.offset, s.pitch, s.bytes, r);
}

/* A range in pitch padding does not read or change pixels in this copy. */
bool OverlapsRows(const Surface& s, const Span& range)
{
    const Span footprint = SpanOf(s, s.valid);
    if(s.valid.empty() || range.begin >= range.end || !range.overlaps(footprint))
        return false;
    const uint64_t row_bytes = (uint64_t)s.valid.width() * s.bytes;
    if(row_bytes >= s.pitch || range.begin <= footprint.begin)
        return true;
    const uint64_t row = (range.begin - footprint.begin) / s.pitch;
    const uint64_t start = footprint.begin + row * s.pitch;
    return range.begin < start + row_bytes ||
           (row + 1 < (uint64_t)s.valid.height() && start + s.pitch < range.end);
}

/* Where a fill lies in a surface of its layout; false unless it lies in the GPU copy. */
bool FillRect(const Surface& s, const Fill& f, Rect& r)
{
    if(s.pitch != f.pitch || s.bytes != f.bytes || s.valid.empty())
        return false;
    const int64_t delta = (int64_t)f.offset - (int64_t)s.offset;
    int64_t       dy    = delta / (int64_t)s.pitch;
    int64_t       rest  = delta % (int64_t)s.pitch;
    if(rest < 0)
    {
        rest += s.pitch;
        dy--;
    }
    if(rest % s.bytes)
        return false;
    const int64_t dx = rest / s.bytes;
    r.left           = (int)(f.left + dx);
    r.right          = (int)(f.right + dx);
    r.top            = (int)(f.top + dy);
    r.bottom         = (int)(f.bottom + dy);
    return (int64_t)r.right * s.bytes <= (int64_t)s.pitch && s.valid.contains(r);
}

/* Visits each row of r in contiguous backing pieces. */
template <class F>
void ForEachRow(const Memory& mem, const Surface& s, const Rect& r, F row)
{
    for(int y = r.top; y < r.bottom; y++)
    {
        const uint64_t begin = s.offset + (uint64_t)y * s.pitch + (uint64_t)r.left * s.bytes;
        const uint64_t end   = std::min<uint64_t>(begin + (uint64_t)r.width() * s.bytes, mem.size);
        if(begin < end)
            ForEachMemorySpan(mem, begin, end, [&](uint8_t* backing, uint32_t offset, uint32_t count)
            {
                return row(y, backing, offset, count);
            });
    }
}

bool PixelsFitMemorySpans(const Memory& mem, const Surface& s)
{
    return !((s.offset | s.pitch) & (s.bytes - 1)) &&
           (!mem.address_blocks || (1u << mem.address_shift) >= s.bytes);
}

void Snap(const Memory& mem, Surface& s)
{
    const size_t row_bytes = (size_t)s.valid.width() * s.bytes;
    s.snapshot.assign(row_bytes * (size_t)s.valid.height(), 0);
    ForEachRow(mem, s, s.valid,
               [&](int y, const uint8_t* bytes, size_t offset, size_t count)
               {
                   memcpy(s.snapshot.data() + (size_t)(y - s.valid.top) * row_bytes + offset, bytes, count);
                   return true;
               });
}

/* Rows of the copy whose video memory differs from the snapshot; empty when none does. */
Rect Changed(const Memory& mem, const Surface& s)
{
    const size_t row_bytes = (size_t)s.valid.width() * s.bytes;
    int          first = -1, last = -1;
    ForEachRow(mem, s, s.valid,
               [&](int y, const uint8_t* bytes, size_t offset, size_t count)
               {
                   if(memcmp(s.snapshot.data() + (size_t)(y - s.valid.top) * row_bytes + offset, bytes, count) == 0)
                       return true;
                   first = (first < 0) ? y : first;
                   last  = y;
                   return false;
               });
    Rect r;
    if(first >= 0)
    {
        r.left   = s.valid.left;
        r.right  = s.valid.right;
        r.top    = first;
        r.bottom = last + 1;
    }
    return r;
}

using TextureKey = std::array<uint64_t, 9 + 2 * Texture::MaxLevels>;

struct TextureEntry
{
    GLuint                texture = 0;
    int                   width = 0, height = 0;
    GLint                 level_row[Texture::MaxLevels] = {};
    std::vector<Span>      spans;           /* layout is fixed by the texture cache key */
    std::vector<uint8_t>  bytes;           /* texel memory as last decoded */
    std::vector<uint32_t> palette;         /* palette as last decoded, for paletted formats */
    unsigned int          validated = ~0u; /* epoch */
    unsigned int          used      = 0;
};

TextureKey KeyOf(const Memory& tmem, const Texture& tex)
{
    TextureKey key = {};
    const uint64_t memory_id = tex.memory ? tex.memory_id : 0;
    key[0]         = memory_id ? 0 : (uint64_t)(uintptr_t)tmem.base;
    key[1]         = tmem.size;
    key[2]         = (uint64_t)tex.format | ((uint64_t)tex.signed_chroma << 8) | ((uint64_t)tex.morton_order << 9) |
                      ((uint64_t)tex.compact_morton << 10);
    key[3]         = tex.log2_width | ((uint64_t)tex.clamp_width << 8); /* texels past it decode clamped */
    key[4]         = tex.log2_height | ((uint64_t)tex.clamp_height << 8);
    key[5]         = LevelCount(tex);
    key[6]         = tex.color_key ? (0x100000000ull | tex.key) : 0u;
    key[7]         = (IsPaletted(tex.format) && tex.palette) ? 1u : 0u;
    key[8]         = memory_id;
    for(unsigned int level = 0; level < LevelCount(tex); level++)
    {
        key[9 + 2 * level]     = tex.level_offset[level];
        key[9 + 2 * level + 1] = tex.level_pitch[level];
    }
    return key;
}

/* ---- Renderer ---- */

class OpenGLRenderer : public Renderer
{
public:
    explicit OpenGLRenderer(const Memory& mem) : mem_(mem)
    {
    }
    ~OpenGLRenderer() override;

    /** Makes the context and the GPU objects; false with a reason when that fails. */
    bool open(std::string& error);

    void drawTriangle(const State& state, const Vertex& v0, const Vertex& v1, const Vertex& v2,
                      float pixel_center) override;
    void synchronize() override;
    bool synchronize(uint32_t offset, uint32_t size) override;
    void cpuMemoryWritten(uint32_t offset, uint32_t size) override;
    bool fill(const Fill& f) override;
    bool copySurface(const SurfaceCopy& copy) override;
    bool deferred() const override
    {
        return live_;
    }
    Backend backend() const override
    {
        return Backend::OpenGL;
    }
    Transfers transfers() const override
    {
        return transfers_;
    }

private:
    enum class Path
    {
        Gpu,
        Cpu,
        Nothing
    };

    struct Setup
    {
        ColorSurface* color   = nullptr;
        DepthSurface* depth   = nullptr;
        TextureEntry* textures[2] = {};
        Rect          clip;
    };

    bool initialize(std::string& error);
    void release();
    bool usable(ContextScope& scope);

    Path begin(const State& st);
    bool sameState(const State& st) const;
    void append(const State& st, const Vertex& v0, const Vertex& v1, const Vertex& v2, float pixel_center);
    void flush();
    void applyState(const State& st, const Setup& setup);
    void applyUniforms(const State& st, const Setup& setup);
    void applyTexture(unsigned unit, const Texture& tex, const TextureEntry* entry);
    void synchronizeLocked(bool keep = true);
    void settle();

    bool conflicts(const Span& span, const Surface* self) const;
    bool stale(const std::vector<Span>& spans) const;
    template <class S>
    S*   acquire(std::vector<std::unique_ptr<S>>& surfaces, const S& target, const Rect& clip);
    template <class S>
    void refresh(S& s);
    void allocate(ColorSurface& s, const Rect& r);
    void allocate(DepthSurface& s, const Rect& r);
    void upload(ColorSurface& s, const Rect& r);
    void upload(DepthSurface& s, const Rect& r);
    bool readBack(ColorSurface& s);
    bool readPackedCopy(const ColorSurface& s);
    bool readBack(DepthSurface& s);
    void clearWritten(ColorSurface& s, const Rect& r);
    void destroy(ColorSurface& s);
    void destroy(DepthSurface& s);
    template <class S>
    void writeBack(S& s, bool keep);
    template <class S>
    void evictSurfaces(std::vector<std::unique_ptr<S>>& surfaces);
    void bindScratch(GLuint texture, GLuint depth);
    void readColorAttachments(const ColorSurface& s, void* color, void* written);

    TextureEntry* acquireTexture(const Texture& tex);
    void          decode(TextureEntry& entry, const Memory& tmem, const Texture& tex);
    void          evictTextures();

    GLuint compile(GLenum type, const char* source, std::string& error);
    GLuint link(const char* vertex, const char* fragment, std::string& error);

    Memory        mem_;
    HostGL::Context context_ = nullptr;
    GlApi         gl_;
    bool          loaded_         = false; /* gl_ holds every entry point */
    bool          ready_          = false; /* GPU objects made; false falls back to the software rasterizer */
    bool          error_reported_ = false;
    bool          packed_read_supported_ = true;

    GLuint       draw_program_ = 0, depth_program_ = 0;
    GLuint       rgb565_copy_program_ = 0;
    DrawUniforms draw_uniforms_;
    TextureUniforms texture_uniforms_[2];
    GLint        depth_origin_ = -1;
    GLint        rgb565_copy_origin_ = -1;
    GLuint       vao_ = 0, empty_vao_ = 0, vbo_ = 0;
    GLuint       readback_buffer_ = 0;
    size_t       readback_capacity_ = 0;
    GLuint       draw_fbo_ = 0, scratch_fbo_ = 0;
    /* what draw_fbo_ holds; attaching anew ends the GPU's render pass, so only a different target is attached */
    struct Attachments
    {
        GLuint color = 0, written = 0, depth = 0;
        bool   operator==(const Attachments& o) const
        {
            return color == o.color && written == o.written && depth == o.depth;
        }
    } draw_attached_;
    GLuint       depth_source_ = 0, no_texture_ = 0;
    GLint        max_size_ = 0;

    std::vector<std::unique_ptr<ColorSurface>> colors_;
    std::vector<std::unique_ptr<DepthSurface>> depths_;
    std::map<TextureKey, TextureEntry>         textures_;
    size_t                                     texture_bytes_ = 0;

    unsigned int       epoch_ = 0;     /* advances whenever video memory may change */
    bool               live_  = false; /* the GPU holds copies of video memory */
    bool               batch_ = false; /* batch_state_ and setup_ describe the vertices */
    State              batch_state_;
    Setup              setup_;
    std::vector<float> vertices_;
    Transfers          transfers_;
    std::vector<uint8_t> color_readback_, written_readback_;
    std::vector<float>   depth_readback_;
};

OpenGLRenderer::~OpenGLRenderer()
{
    /* drawing not yet synchronized is dropped: video memory may already be gone */
    if(context_)
    {
        if(loaded_)
        {
            ContextScope scope(context_);
            if(scope.ok())
                release();
        }
        HostGL::Destroy(context_);
    }
}

bool OpenGLRenderer::open(std::string& error)
{
    context_ = HostGL::Create(error);
    if(!context_)
        return false;
    ContextScope scope(context_);
    return scope.ok() && initialize(error);
}

bool OpenGLRenderer::initialize(std::string& error)
{
    std::string missing;
    if(!gl_.load(missing))
    {
        error = "no " + missing;
        return false;
    }
    loaded_       = true;
    draw_program_ = link(kDrawVertexShader, kDrawFragmentShader, error);
    if(!draw_program_)
        return false;
    depth_program_ = link(kFullscreenVertexShader, kDepthFragmentShader, error);
    if(!depth_program_)
        return false;
    rgb565_copy_program_ = link(kFullscreenVertexShader, kRgb565CopyFragmentShader, error);
    if(!rgb565_copy_program_)
        return false;
#define GFX3D_UNIFORM_LOCATION(name) draw_uniforms_.name = gl_.GetUniformLocation(draw_program_, "u_" #name);
    GFX3D_DRAW_UNIFORMS(GFX3D_UNIFORM_LOCATION)
#undef GFX3D_UNIFORM_LOCATION
    gl_.UseProgram(draw_program_);
    for(unsigned unit = 0; unit < 2; ++unit)
    {
        const std::string sampler = "u_texture" + std::to_string(unit);
        const std::string prefix = "u_tex[" + std::to_string(unit) + "].";
        gl_.Uniform1i(gl_.GetUniformLocation(draw_program_, sampler.c_str()), kTextureUnit + unit);
#define GFX3D_TEXTURE_LOCATION(name) \
        texture_uniforms_[unit].name = gl_.GetUniformLocation(draw_program_, (prefix + #name).c_str());
        GFX3D_TEXTURE_UNIFORMS(GFX3D_TEXTURE_LOCATION)
#undef GFX3D_TEXTURE_LOCATION
    }
    depth_origin_ = gl_.GetUniformLocation(depth_program_, "u_origin");
    gl_.UseProgram(depth_program_);
    gl_.Uniform1i(gl_.GetUniformLocation(depth_program_, "u_source"), kDepthSourceUnit);
    rgb565_copy_origin_ = gl_.GetUniformLocation(rgb565_copy_program_, "u_origin");
    gl_.UseProgram(rgb565_copy_program_);
    gl_.Uniform1i(gl_.GetUniformLocation(rgb565_copy_program_, "u_source"), kTextureUnit);

    gl_.GenVertexArrays(1, &vao_);
    gl_.GenVertexArrays(1, &empty_vao_);
    gl_.GenBuffers(1, &vbo_);
    gl_.GenBuffers(1, &readback_buffer_);
    gl_.BindVertexArray(vao_);
    gl_.BindBuffer(GL_ARRAY_BUFFER, vbo_);
    const GLsizei stride = (GLsizei)(kFloatsPerVertex * sizeof(float));
    const struct
    {
        VertexAttribute attribute;
        GLint           size, first;
    } layout[] = { { kPosition, 4, 0 }, { kColor, 4, 4 }, { kSpecular, 4, 8 }, { kTexcoord, 4, 12 } };
    for(const auto& a : layout)
    {
        gl_.EnableVertexAttribArray(a.attribute);
        gl_.VertexAttribPointer(a.attribute, a.size, GL_FLOAT, GL_FALSE, stride,
                                (const void*)(uintptr_t)(a.first * sizeof(float)));
    }

    gl_.GenFramebuffers(1, &draw_fbo_);
    gl_.GenFramebuffers(1, &scratch_fbo_);
    const auto make_texture = [this](GLuint& texture)
    {
        gl_.GenTextures(1, &texture);
        gl_.BindTexture(GL_TEXTURE_2D, texture);
        gl_.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        gl_.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    };
    make_texture(depth_source_);
    make_texture(no_texture_);
    const GLushort none[4] = {};
    gl_.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16UI, 1, 1, 0, GL_RGBA_INTEGER, GL_UNSIGNED_SHORT, none);

    GLint texture_size = 0, renderbuffer_size = 0;
    gl_.GetIntegerv(GL_MAX_TEXTURE_SIZE, &texture_size);
    gl_.GetIntegerv(GL_MAX_RENDERBUFFER_SIZE, &renderbuffer_size);
    max_size_ = std::min(texture_size, renderbuffer_size);
    ready_    = true;

    /* the formats the surfaces use must make a complete framebuffer */
    ColorSurface color;
    DepthSurface depth;
    Rect         one;
    one.right = one.bottom = 1;
    allocate(color, one);
    allocate(depth, one);
    gl_.BindFramebuffer(GL_FRAMEBUFFER, draw_fbo_);
    gl_.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color.color, 0);
    gl_.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, color.written, 0);
    gl_.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth.buffer);
    const GLenum buffers[2] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1 };
    gl_.DrawBuffers(2, buffers);
    const GLenum status = gl_.CheckFramebufferStatus(GL_FRAMEBUFFER);
    destroy(color);
    destroy(depth);
    if(status != GL_FRAMEBUFFER_COMPLETE)
    {
        error  = "incomplete framebuffer " + std::to_string(status);
        ready_ = false;
        return false;
    }

    static bool reported = false;
    if(!reported)
    {
        reported = true;
        gfx3d_log("Gfx3D: drawing with OpenGL on %s\n", (const char*)gl_.GetString(GL_RENDERER));
    }
    return true;
}

void OpenGLRenderer::release()
{
    for(auto& s : colors_)
        destroy(*s);
    for(auto& s : depths_)
        destroy(*s);
    for(auto& t : textures_)
        gl_.DeleteTextures(1, &t.second.texture);
    colors_.clear();
    depths_.clear();
    textures_.clear();
    gl_.DeleteProgram(draw_program_);
    gl_.DeleteProgram(depth_program_);
    gl_.DeleteProgram(rgb565_copy_program_);
    gl_.DeleteVertexArrays(1, &vao_);
    gl_.DeleteVertexArrays(1, &empty_vao_);
    gl_.DeleteBuffers(1, &vbo_);
    gl_.DeleteBuffers(1, &readback_buffer_);
    gl_.DeleteFramebuffers(1, &draw_fbo_);
    gl_.DeleteFramebuffers(1, &scratch_fbo_);
    gl_.DeleteTextures(1, &depth_source_);
    gl_.DeleteTextures(1, &no_texture_);
}

GLuint OpenGLRenderer::compile(GLenum type, const char* source, std::string& error)
{
    const std::string prologue = ShaderPrologue();
    const GLchar*     parts[2] = { prologue.c_str(), source };
    const GLuint      shader   = gl_.CreateShader(type);
    GLint             ok       = GL_FALSE;
    gl_.ShaderSource(shader, 2, parts, nullptr);
    gl_.CompileShader(shader);
    gl_.GetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if(ok)
        return shader;
    GLchar log[1024] = {};
    gl_.GetShaderInfoLog(shader, sizeof(log), nullptr, log);
    error = std::string("shader: ") + log;
    gl_.DeleteShader(shader);
    return 0;
}

GLuint OpenGLRenderer::link(const char* vertex, const char* fragment, std::string& error)
{
    const GLuint vs = compile(GL_VERTEX_SHADER, vertex, error);
    const GLuint fs = vs ? compile(GL_FRAGMENT_SHADER, fragment, error) : 0;
    if(!fs)
    {
        if(vs)
            gl_.DeleteShader(vs);
        return 0;
    }
    const GLuint program = gl_.CreateProgram();
    gl_.AttachShader(program, vs);
    gl_.AttachShader(program, fs);
    gl_.BindAttribLocation(program, kPosition, "a_position");
    gl_.BindAttribLocation(program, kColor, "a_color");
    gl_.BindAttribLocation(program, kSpecular, "a_specular");
    gl_.BindAttribLocation(program, kTexcoord, "a_texcoord");
    gl_.BindFragDataLocation(program, 0, "o_color");
    gl_.BindFragDataLocation(program, 1, "o_written");
    gl_.LinkProgram(program);
    gl_.DeleteShader(vs);
    gl_.DeleteShader(fs);
    GLint ok = GL_FALSE;
    gl_.GetProgramiv(program, GL_LINK_STATUS, &ok);
    if(ok)
        return program;
    GLchar log[1024] = {};
    gl_.GetProgramInfoLog(program, sizeof(log), nullptr, log);
    error = std::string("program: ") + log;
    gl_.DeleteProgram(program);
    return 0;
}

/* False when the context cannot be made current; the renderer then draws on the CPU from here on. */
bool OpenGLRenderer::usable(ContextScope& scope)
{
    if(scope.ok())
        return true;
    if(ready_)
        gfx3d_log("Gfx3D: lost the OpenGL context, drawing on the CPU\n");
    ready_ = false;
    live_  = false;
    batch_ = false;
    vertices_.clear();
    return false;
}

void OpenGLRenderer::drawTriangle(const State& st, const Vertex& v0, const Vertex& v1, const Vertex& v2,
                                  float pixel_center)
{
    const double area = ((double)v1.x - v0.x) * ((double)v2.y - v0.y) - ((double)v2.x - v0.x) * ((double)v1.y - v0.y);
    if(area == 0.0 || !std::isfinite(area))
        return;
    if(!ready_)
    {
        DrawTriangle(mem_, st, v0, v1, v2, pixel_center);
        return;
    }
    if(!batch_ || !sameState(st))
    {
        ContextScope scope(context_);
        if(!usable(scope))
        {
            DrawTriangle(mem_, st, v0, v1, v2, pixel_center);
            return;
        }
        switch(begin(st))
        {
        case Path::Nothing:
            return;
        case Path::Cpu:
            synchronizeLocked();
            DrawTriangle(mem_, st, v0, v1, v2, pixel_center);
            return;
        case Path::Gpu:
            break;
        }
    }
    append(st, v0, v1, v2, pixel_center);
    if(vertices_.size() >= kBatchFloats)
    {
        ContextScope scope(context_);
        if(usable(scope))
            flush();
    }
}

void OpenGLRenderer::synchronize()
{
    if(!live_)
        return;
    ContextScope scope(context_);
    if(usable(scope))
        synchronizeLocked();
}

bool OpenGLRenderer::synchronize(uint32_t offset, uint32_t size)
{
    if(!live_)
        return false;
    const Span range{ offset, (uint64_t)offset + size };
    const auto overlaps = [&range](const auto& s)
    {
        return s->dirty && OverlapsRows(*s, range);
    };
    if(!std::any_of(colors_.begin(), colors_.end(), overlaps) &&
       !std::any_of(depths_.begin(), depths_.end(), overlaps))
        return true; /* keep queued drawing on unrelated surfaces */

    ContextScope scope(context_);
    if(!usable(scope))
        return false;
    flush();
    batch_ = false; /* the next draw marks its copies dirty again */
    bool waiting = false;
    for(auto& s : colors_)
    {
        if(overlaps(s))
            writeBack(*s, true);
        waiting = waiting || s->dirty;
    }
    for(auto& s : depths_)
    {
        if(overlaps(s))
            writeBack(*s, true);
        waiting = waiting || s->dirty;
    }
    if(!waiting)
        settle();
    return waiting;
}

void OpenGLRenderer::cpuMemoryWritten(uint32_t offset, uint32_t size)
{
    ++epoch_;
    const Span written{ offset, (uint64_t)offset + size };
    for(auto& s : colors_)
        if(s->dirty && OverlapsRows(*s, written))
        {
            s->copy_safe = false;
            s->packed_copy = false;
        }
    const Texture* textures[] = { &batch_state_.texture, &batch_state_.second_texture };
    for(unsigned unit = 0; batch_ && unit < 2; ++unit)
        if(setup_.textures[unit] && !textures[unit]->memory && Overlaps(setup_.textures[unit]->spans, written))
            batch_ = false;
}

bool OpenGLRenderer::copySurface(const SurfaceCopy& copy)
{
    if(!live_ || copy.bytes != 2 || copy.width <= 0 || copy.height <= 0 ||
       copy.width > max_size_ || copy.height > max_size_ ||
       (uint64_t)copy.width * copy.bytes > copy.destination_pitch)
        return false;

    const Rect clip{ 0, 0, copy.width, copy.height };
    const Fill source{ copy.source, copy.source_pitch, copy.bytes, 0, 0, copy.width, copy.height, 0 };
    ColorSurface* src = nullptr;
    Rect rect;
    for(auto& s : colors_)
        if(s->format == PixelFormat::RGB565 && s->dirty && s->copy_safe && FillRect(*s, source, rect))
        {
            src = s.get();
            break;
        }
    if(!src)
        return false;

    ColorSurface target;
    target.offset = copy.destination;
    target.pitch = copy.destination_pitch;
    target.bytes = copy.bytes;
    const ColorSurface* dst = Find(colors_, target);
    const Span span = SpanOf(target, Wanted(dst, clip));
    if(dst == src || span.end > mem_.size || conflicts(span, dst))
        return false;

    ContextScope scope(context_);
    if(!usable(scope))
        return false;
    flush();
    batch_ = false;
    ColorSurface* out = acquire(colors_, target, clip);
    Setup setup;
    setup.clip = clip;
    setup.color = out;
    applyState(State{}, setup);
    gl_.UseProgram(rgb565_copy_program_);
    gl_.ActiveTexture(GL_TEXTURE0 + kTextureUnit);
    gl_.BindTexture(GL_TEXTURE_2D, src->color);
    gl_.Uniform2i(rgb565_copy_origin_, rect.left, rect.top);
    gl_.BindVertexArray(empty_vao_);
    gl_.DrawArrays(GL_TRIANGLES, 0, 3);

    out->dirty = true;
    out->write_mask |= BytesMask(copy.bytes);
    out->packed_copy = out->valid == clip;
    return true;
}

/* Clears the GPU copy that holds the whole fill when it gives back exactly the filled bytes, or writes memory no
   copy holds. */
bool OpenGLRenderer::fill(const Fill& f)
{
    if(!live_ || f.right <= f.left || f.bottom <= f.top)
        return false;
    const uint32_t bytes_mask = BytesMask(f.bytes);
    const Span     span       = SpanOf(f.offset, f.pitch, f.bytes, Rect{ f.left, f.top, f.right, f.bottom });
    Rect           r;
    ColorSurface*  color = nullptr;
    DepthSurface*  depth = nullptr;
    /* the first copy that holds the fill is the only one, and r is in its coordinates */
    for(auto& s : colors_)
        if(FillRect(*s, f, r) && PackColor(s->format, UnpackColor(s->format, f.value)) == (f.value & bytes_mask))
        {
            color = s.get();
            break;
        }
    if(!color)
        for(auto& s : depths_)
            if(FillRect(*s, f, r) && (r == s->valid || s->bits == 8 * s->bytes) &&
               FromDepth(ToDepth(f.value & s->max(), s->bits), std::ldexp(1.0, (int)s->bits), s->max()) == (f.value & s->max()))
            {
                depth = s.get();
                break;
            }
    Surface* target = color ? (Surface*)color : (Surface*)depth;
    if(!target && !conflicts(span, nullptr))
    {
        FillMemory(mem_, f);
        epoch_++; /* video memory changed behind the copies and decoded textures */
        return true;
    }
    if(!target || conflicts(span, target))
        return false;

    ContextScope scope(context_);
    if(!usable(scope))
        return false;
    flush();
    batch_ = false; /* the next draw binds its targets again */
    const bool replaces_copy = r == target->valid;
    if(!replaces_copy)
    {
        if(color)
            refresh(*color); /* memory may have changed under a kept copy */
        else
            refresh(*depth);
    }
    gl_.Enable(GL_SCISSOR_TEST);
    gl_.Scissor(r.left, r.top, r.width(), r.height());
    if(color)
    {
        static const GLfloat kZero[4]    = {};
        static const GLfloat kWritten[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
        const uint32_t       argb        = UnpackColor(color->format, f.value);
        const GLfloat        rgba[4]     = { (GLfloat)((argb >> 16) & 0xFFu) / 255.0f,
                                             (GLfloat)((argb >> 8) & 0xFFu) / 255.0f, (GLfloat)(argb & 0xFFu) / 255.0f,
                                             (GLfloat)(argb >> 24) / 255.0f };
        gl_.ColorMaski(0, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        bindScratch(color->color, 0);
        gl_.ClearBufferfv(GL_COLOR, 0, rgba);
        bindScratch(color->written, 0);
        gl_.ClearBufferfv(GL_COLOR, 0, replaces_copy ? kZero : kWritten);
        color->write_mask = replaces_copy ? 0 : color->write_mask | bytes_mask;
        if(replaces_copy)
            color->copy_safe = true;
        color->packed_copy = false;
    }
    else
    {
        const GLfloat d = ToDepth(f.value & depth->max(), depth->bits);
        bindScratch(0, depth->buffer);
        gl_.DepthMask(GL_TRUE);
        gl_.ClearBufferfv(GL_DEPTH, 0, &d);
    }
    target->dirty = !replaces_copy;
    if(replaces_copy)
    {
        // The exact new bytes are already known, including any packed stencil.
        FillMemory(mem_, f);
        Snap(mem_, *target);
        target->checked = ++epoch_;
    }
    target->used  = epoch_;
    return true;
}

/* keep false drops the copies, as when another target overlaps them */
void OpenGLRenderer::synchronizeLocked(bool keep)
{
    flush();
    for(auto& s : colors_)
        writeBack(*s, keep);
    for(auto& s : depths_)
        writeBack(*s, keep);
    settle();
}

/* Nothing waits any more: video memory may change behind the copies from here on. */
void OpenGLRenderer::settle()
{
    live_  = false;
    batch_ = false;
    epoch_++;
    const GLenum error = gl_.GetError();
    if(error != GL_NO_ERROR && !error_reported_)
    {
        error_reported_ = true;
        gfx3d_log("Gfx3D: OpenGL error 0x%x\n", error);
    }
    evictSurfaces(colors_);
    evictSurfaces(depths_);
    evictTextures();
}

bool OpenGLRenderer::sameState(const State& st) const
{
    /* a byte compare: the caller usually passes the same object, and a false mismatch only costs a new batch */
    if(memcmp(&st, &batch_state_, sizeof(State)) != 0)
        return false;
    const Texture* textures[] = { &st.texture, &st.second_texture };
    for(unsigned unit = 0; unit < 2; ++unit)
    {
        const TextureEntry* entry = setup_.textures[unit];
        const Texture& tex = *textures[unit];
        if(entry && ((tex.memory && !SnapshotMatches(*tex.memory, entry->spans, entry->bytes)) ||
                     (!entry->palette.empty() &&
                      memcmp(entry->palette.data(), tex.palette, 256 * sizeof(uint32_t)) != 0)))
            return false;
    }
    return true;
}

/* Gets every GPU copy a draw needs, or says why it cannot run on the GPU. */
OpenGLRenderer::Path OpenGLRenderer::begin(const State& st)
{
    flush();
    batch_ = false;

    Rect clip;
    clip.left   = std::max(st.clip_left, 0);
    clip.top    = std::max(st.clip_top, 0);
    clip.right  = st.clip_right;
    clip.bottom = st.clip_bottom;
    if(clip.empty())
        return Path::Nothing;
    const unsigned int cbpp = BytesPerPixel(st.color_format);
    if(clip.right > max_size_ || clip.bottom > max_size_ || cbpp == 0 || st.texture_combiner)
        return Path::Cpu;

    /* a draw that reads what it writes, or writes colour and depth to the same bytes, only works pixel by pixel */
    const bool         uses_depth = st.depth_test || st.depth_write;
    const ColorSurface ctarget    = ColorTarget(st);
    const DepthSurface dtarget    = DepthTarget(st);
    const Texture* textures[] = { st.textured ? &st.texture : nullptr,
                                 st.register_combiner.enabled && st.second_textured ? &st.second_texture : nullptr };
    std::vector<Span> tspans;
    for(const Texture* tex : textures)
        if(tex && (!tex->memory || tex->memory->base == mem_.base))
        {
            if(tex->log2_width > 15 || tex->log2_height > 15)
                return Path::Cpu;
            const auto spans = TextureSpans(*tex);
            tspans.insert(tspans.end(), spans.begin(), spans.end());
        }
    const Span cspan = SpanOf(ctarget, clip), dspan = uses_depth ? SpanOf(dtarget, clip) : Span();
    if(Overlaps(tspans, cspan) || Overlaps(tspans, dspan) || cspan.overlaps(dspan))
        return Path::Cpu;

    /* GPU copies never overlap one another, and textures never overlap a copy drawn into */
    const ColorSurface* c     = Find(colors_, ctarget);
    const DepthSurface* d     = uses_depth ? Find(depths_, dtarget) : nullptr;
    const Span          cwant = SpanOf(ctarget, Wanted(c, clip));
    const Span          dwant = uses_depth ? SpanOf(dtarget, Wanted(d, clip)) : Span();
    if(stale(tspans) || conflicts(cwant, c) || conflicts(dwant, d) || cwant.overlaps(dwant))
        synchronizeLocked(false);

    Setup setup;
    setup.clip  = clip;
    setup.color = acquire(colors_, ctarget, clip);
    if(uses_depth)
        setup.depth = acquire(depths_, dtarget, clip);
    for(unsigned unit = 0; unit < 2; ++unit)
        if(textures[unit])
        {
            setup.textures[unit] = acquireTexture(*textures[unit]);
            if(!setup.textures[unit])
                return Path::Cpu;
        }

    setup.color->dirty = true;
    setup.color->packed_copy = false;
    setup.color->write_mask |= st.color_write_mask;
    const uint32_t full_mask = BytesMask(setup.color->bytes);
    const uint32_t mask = st.color_write_mask & full_mask;
    if(mask && mask != full_mask)
        setup.color->copy_safe = false;
    if(setup.depth && st.depth_write)
        setup.depth->dirty = true;
    live_  = true;
    batch_ = true;
    setup_ = setup;
    memcpy(&batch_state_, &st, sizeof(State));
    return Path::Gpu;
}

void OpenGLRenderer::append(const State& st, const Vertex& v0, const Vertex& v1, const Vertex& v2, float pixel_center)
{
    /* GL samples pixel x at x + 0.5 */
    const float       shift = 0.5f - pixel_center;
    const Vertex*     v[3]  = { &v0, &v1, &v2 };
    const Attributes& flat  = v0.attr;
    for(const Vertex* p : v)
    {
        const Attributes& a                      = p->attr;
        const Attributes& c                      = st.gouraud ? a : flat;
        const float       w                      = st.perspective ? a.w : 1.0f;
        const float       s                      = st.perspective ? a.s * a.w : a.s;
        const float       t                      = st.perspective ? a.t * a.w : a.t;
        const float       data[kFloatsPerVertex] = { p->x + shift, p->y + shift, a.z, w, c.r, c.g, c.b, c.a,
                                                     c.sr, c.sg, c.sb, a.fog, s, t, a.s1 * w, a.t1 * w };
        vertices_.insert(vertices_.end(), data, data + kFloatsPerVertex);
    }
}

void OpenGLRenderer::flush()
{
    if(vertices_.empty())
        return;
    applyState(batch_state_, setup_);
    applyUniforms(batch_state_, setup_);
    gl_.BindVertexArray(vao_);
    gl_.BindBuffer(GL_ARRAY_BUFFER, vbo_);
    gl_.BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(vertices_.size() * sizeof(float)), vertices_.data(), GL_STREAM_DRAW);
    gl_.DrawArrays(GL_TRIANGLES, 0, (GLsizei)(vertices_.size() / kFloatsPerVertex));
    vertices_.clear();
}

void OpenGLRenderer::applyState(const State& st, const Setup& setup)
{
    const ColorSurface& color = *setup.color;
    const Attachments   want  = { color.color, color.written, setup.depth ? setup.depth->buffer : 0 };
    gl_.BindFramebuffer(GL_FRAMEBUFFER, draw_fbo_);
    if(!(want == draw_attached_))
    {
        gl_.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, want.color, 0);
        gl_.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, want.written, 0);
        gl_.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, want.depth);
        draw_attached_ = want;
        transfers_.targets++;
    }
    gl_.Viewport(0, 0, color.width, color.height);
    gl_.Enable(GL_SCISSOR_TEST);
    gl_.Scissor(setup.clip.left, setup.clip.top, setup.clip.width(), setup.clip.height());

    if(setup.depth)
    {
        gl_.Enable(GL_DEPTH_TEST);
        gl_.DepthFunc(st.depth_test ? GlCompare(st.depth_func) : GL_ALWAYS);
        gl_.DepthMask(st.depth_write ? GL_TRUE : GL_FALSE);
    }
    else
        gl_.Disable(GL_DEPTH_TEST);

    if(st.blend)
    {
        gl_.Enablei(GL_BLEND, 0);
        const GLenum src = GlBlendFactor(st.blend_src), dst = GlBlendFactor(st.blend_dst);
        gl_.BlendFuncSeparate(src, dst, src, dst);
    }
    else
        gl_.Disablei(GL_BLEND, 0);
    gl_.Disablei(GL_BLEND, 1);

    const TargetLayout layout = LayoutOf(st.color_format);
    GLboolean          write[4];
    for(unsigned int i = 0; i < 4; i++)
        write[i] =
            (layout.bits[i] && (st.color_write_mask & PackedBits(st.color_format, layout, i))) ? GL_TRUE : GL_FALSE;
    gl_.ColorMaski(0, write[0], write[1], write[2], write[3]);
    const auto byte = [&st](unsigned int i)
    {
        return ((st.color_write_mask >> (8 * i)) & 0xFFu) ? GL_TRUE : GL_FALSE;
    };
    gl_.ColorMaski(1, byte(0), byte(1), byte(2), byte(3));

    gl_.UseProgram(draw_program_);
}

void OpenGLRenderer::applyTexture(unsigned unit, const Texture& tex, const TextureEntry* entry)
{
    const TextureUniforms& u = texture_uniforms_[unit];
    gl_.ActiveTexture(GL_TEXTURE0 + kTextureUnit + unit);
    gl_.BindTexture(GL_TEXTURE_2D, entry ? entry->texture : no_texture_);
    gl_.Uniform1i(u.enabled, entry != nullptr);
    if(!entry)
        return;
    const bool derive_lod = !tex.fixed_lod && (tex.mip_filter != MipFilter::None || tex.min_filter != tex.mag_filter);
    gl_.Uniform1f(u.texel_offset, tex.texel_offset);
    gl_.Uniform2i(u.log2_size, (GLint)tex.log2_width, (GLint)tex.log2_height);
    gl_.Uniform1i(u.levels, (GLint)LevelCount(tex));
    gl_.Uniform1iv(u.level_row, Texture::MaxLevels, entry->level_row);
    gl_.Uniform2i(u.wrap, (GLint)tex.wrap_s, (GLint)tex.wrap_t);
    gl_.Uniform2i(u.linear, tex.mag_filter == Filter::Linear, tex.min_filter == Filter::Linear);
    gl_.Uniform1i(u.mip, (GLint)tex.mip_filter);
    gl_.Uniform1i(u.derive_lod, derive_lod);
    gl_.Uniform1i(u.fixed_lod, tex.fixed_lod);
    gl_.Uniform1f(u.lod, tex.lod);
    gl_.Uniform1f(u.lod_bias, tex.lod_bias);
}

void OpenGLRenderer::applyUniforms(const State& st, const Setup& setup)
{
    const DrawUniforms& u = draw_uniforms_;
    gl_.Uniform2f(u.size, (float)setup.color->width, (float)setup.color->height);
    gl_.Uniform1i(u.gouraud, st.gouraud);
    gl_.Uniform1i(u.function, (GLint)st.texture_function);
    gl_.Uniform1i(u.texture_alpha, TextureHasAlpha(st.texture.format));
    applyTexture(0, st.texture, setup.textures[0]);
    applyTexture(1, st.second_texture, setup.textures[1]);
    const auto& combiner = st.register_combiner;
    gl_.Uniform1i(u.register_combiner, combiner.enabled != 0);
    if(combiner.enabled)
    {
        gl_.Uniform1uiv(u.input_alpha, 2, combiner.input_alpha);
        gl_.Uniform1uiv(u.input_color, 2, combiner.input_color);
        gl_.Uniform1uiv(u.constant, 2, combiner.constant);
        gl_.Uniform1uiv(u.output_alpha, 2, combiner.output_alpha);
        gl_.Uniform1uiv(u.output_color, 2, combiner.output_color);
        gl_.Uniform1uiv(u.final, 2, combiner.final);
    }
    gl_.Uniform1i(u.specular, st.specular);
    gl_.Uniform1i(u.fog, st.fog);
    gl_.Uniform3i(u.fog_color, (GLint)((st.fog_color >> 16) & 0xFFu), (GLint)((st.fog_color >> 8) & 0xFFu),
                  (GLint)(st.fog_color & 0xFFu));
    gl_.Uniform1i(u.alpha_test, st.alpha_test);
    gl_.Uniform1i(u.alpha_func, (GLint)st.alpha_func);
    gl_.Uniform1i(u.alpha_ref, st.alpha_ref);
    gl_.Uniform1i(u.source_color, (GLint)st.source_color);

    unsigned int rbits = 8, gbits = 8, bbits = 8;
    const bool   dither = st.dither && DitherBits(st.color_format, rbits, gbits, bbits);
    gl_.Uniform1i(u.dither, dither);
    gl_.Uniform3i(u.dither_bits, (GLint)rbits, (GLint)gbits, (GLint)bbits);

    /* without blending the GPU copy keeps exactly what video memory would, so later blends read the same */
    const TargetLayout layout = LayoutOf(st.color_format);
    gl_.Uniform1i(u.quantize, !st.blend);
    gl_.Uniform1i(u.target_mix, (GLint)layout.mix);
    gl_.Uniform4i(u.target_bits, (GLint)layout.bits[0], (GLint)layout.bits[1], (GLint)layout.bits[2],
                  (GLint)layout.bits[3]);

    const unsigned int bits = setup.depth ? setup.depth->bits : 16u;
    gl_.Uniform1f(u.depth_scale, (float)std::ldexp(1.0, (int)bits));
    gl_.Uniform1f(u.depth_unit, (float)std::ldexp(1.0, -(int)bits));
    gl_.Uniform1i(u.depth_max, (GLint)(setup.depth ? setup.depth->max() : 0xFFFFu));
}

/* True when the span overlaps a GPU copy other than self. */
bool OpenGLRenderer::conflicts(const Span& span, const Surface* self) const
{
    for(const auto& s : colors_)
        if(s.get() != self && SpanOf(*s, s->valid).overlaps(span))
            return true;
    for(const auto& s : depths_)
        if(s.get() != self && SpanOf(*s, s->valid).overlaps(span))
            return true;
    return false;
}

/* True when texel memory overlaps a GPU copy drawn into, which video memory does not show yet. */
bool OpenGLRenderer::stale(const std::vector<Span>& spans) const
{
    for(const auto& s : colors_)
        if(s->dirty && Overlaps(spans, SpanOf(*s, s->valid)))
            return true;
    for(const auto& s : depths_)
        if(s->dirty && Overlaps(spans, SpanOf(*s, s->valid)))
            return true;
    return false;
}

/* Finds or makes the GPU copy of a target and makes it cover the clip rectangle. Conflicts are resolved first. */
template <class S>
S* OpenGLRenderer::acquire(std::vector<std::unique_ptr<S>>& surfaces, const S& target, const Rect& clip)
{
    S* s = Find(surfaces, target);
    if(s && s->valid.contains(clip))
    {
        refresh(*s);
        s->used = epoch_;
        return s;
    }
    const Rect want = Wanted(s, clip);
    if(s)
        writeBack(*s, false);
    else
    {
        surfaces.emplace_back(new S(target));
        s = surfaces.back().get();
    }
    allocate(*s, want);
    upload(*s, want);
    s->valid = want;
    Snap(mem_, *s);
    s->checked = epoch_;
    s->used    = epoch_;
    return s;
}

/* Uploads the rows video memory changed since a copy with nothing drawn last matched it. */
template <class S>
void OpenGLRenderer::refresh(S& s)
{
    if(s.dirty || s.checked == epoch_)
        return;
    const Rect changed = Changed(mem_, s);
    if(!changed.empty())
    {
        upload(s, changed);
        Snap(mem_, s);
    }
    s.checked = epoch_;
}

/* Puts what was drawn into video memory; keep holds on to a copy that matches it. */
template <class S>
void OpenGLRenderer::writeBack(S& s, bool keep)
{
    if(s.valid.empty())
        return;
    if(s.dirty)
    {
        const bool exact = readBack(s);
        epoch_++; /* textures decoded from these bytes must be checked again */
        s.dirty = false;
        if(keep && exact)
        {
            Snap(mem_, s);
            s.checked = epoch_;
            return;
        }
    }
    else if(keep)
        return;
    s.valid = Rect();
}

void OpenGLRenderer::allocate(ColorSurface& s, const Rect& r)
{
    if(s.color && r.right <= s.width && r.bottom <= s.height)
        return;
    /* power-of-two sizes keep the mapping from pixels to clip coordinates exact */
    s.width  = std::min(NextPowerOfTwo(std::max(r.right, s.width)), (int)max_size_);
    s.height = std::min(NextPowerOfTwo(std::max(r.bottom, s.height)), (int)max_size_);
    if(!s.color)
        gl_.GenTextures(1, &s.color);
    if(!s.written)
        gl_.GenTextures(1, &s.written);
    gl_.ActiveTexture(GL_TEXTURE0 + kTextureUnit);
    gl_.BindTexture(GL_TEXTURE_2D, s.color);
    gl_.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gl_.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gl_.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, s.width, s.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    gl_.BindTexture(GL_TEXTURE_2D, s.written);
    gl_.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gl_.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gl_.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, s.width, s.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
}

void OpenGLRenderer::allocate(DepthSurface& s, const Rect& r)
{
    if(s.buffer && r.right <= s.width && r.bottom <= s.height)
        return;
    s.width  = std::min(NextPowerOfTwo(std::max(r.right, s.width)), (int)max_size_);
    s.height = std::min(NextPowerOfTwo(std::max(r.bottom, s.height)), (int)max_size_);
    if(!s.buffer)
        gl_.GenRenderbuffers(1, &s.buffer);
    gl_.BindRenderbuffer(GL_RENDERBUFFER, s.buffer);
    gl_.RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT32F, s.width, s.height);
}

void OpenGLRenderer::upload(ColorSurface& s, const Rect& r)
{
    const int            w = r.width(), h = r.height();
    std::vector<uint8_t> rgba((size_t)w * h * 4, 0);
    for(int y = 0; y < h; y++)
        for(int x = 0; x < w; x++)
        {
            uint32_t addr;
            uint32_t argb = UnpackColor(s.format, 0);
            if(PixelAddress(mem_, s.offset, s.pitch, s.bytes, r.left + x, r.top + y, addr))
                argb = UnpackColor(s.format, ReadMem(mem_, addr, s.bytes));
            uint8_t* p = &rgba[((size_t)y * w + x) * 4];
            p[0]       = (uint8_t)(argb >> 16);
            p[1]       = (uint8_t)(argb >> 8);
            p[2]       = (uint8_t)argb;
            p[3]       = (uint8_t)(argb >> 24);
        }
    transfers_.uploaded += (uint64_t)w * h * s.bytes;
    gl_.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gl_.ActiveTexture(GL_TEXTURE0 + kTextureUnit);
    gl_.BindTexture(GL_TEXTURE_2D, s.color);
    gl_.TexSubImage2D(GL_TEXTURE_2D, 0, r.left, r.top, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    clearWritten(s, r);
    s.write_mask = 0;
    s.copy_safe = true;
    s.packed_copy = false;
}

void OpenGLRenderer::clearWritten(ColorSurface& s, const Rect& r)
{
    static const GLfloat kZero[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    bindScratch(s.written, 0);
    gl_.Enable(GL_SCISSOR_TEST);
    gl_.Scissor(r.left, r.top, r.width(), r.height());
    gl_.ColorMaski(0, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    gl_.ClearBufferfv(GL_COLOR, 0, kZero);
}

void OpenGLRenderer::upload(DepthSurface& s, const Rect& r)
{
    const int          w    = r.width(), h = r.height();
    std::vector<float> depth((size_t)w * h, 0.0f);
    const double       unit = std::ldexp(1.0, -(int)s.bits);
    const uint32_t     zmax = s.max();
    for(int y = 0; y < h; y++)
        for(int x = 0; x < w; x++)
        {
            uint32_t addr;
            if(PixelAddress(mem_, s.offset, s.pitch, s.bytes, r.left + x, r.top + y, addr))
                depth[(size_t)y * w + x] = (float)((ReadMem(mem_, addr, s.bytes) & zmax) * unit);
        }
    transfers_.uploaded += (uint64_t)w * h * s.bytes;
    gl_.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gl_.ActiveTexture(GL_TEXTURE0 + kDepthSourceUnit);
    gl_.BindTexture(GL_TEXTURE_2D, depth_source_);
    gl_.TexImage2D(GL_TEXTURE_2D, 0, GL_R32F, w, h, 0, GL_RED, GL_FLOAT, depth.data());
    gl_.ActiveTexture(GL_TEXTURE0 + kTextureUnit);

    bindScratch(0, s.buffer);
    gl_.Viewport(0, 0, s.width, s.height);
    gl_.Enable(GL_SCISSOR_TEST);
    gl_.Scissor(r.left, r.top, w, h);
    gl_.Enable(GL_DEPTH_TEST);
    gl_.DepthFunc(GL_ALWAYS);
    gl_.DepthMask(GL_TRUE);
    gl_.Disablei(GL_BLEND, 0);
    gl_.UseProgram(depth_program_);
    gl_.Uniform2i(depth_origin_, r.left, r.top);
    gl_.BindVertexArray(empty_vao_);
    gl_.DrawArrays(GL_TRIANGLES, 0, 3);
}

void OpenGLRenderer::readColorAttachments(const ColorSurface& s, void* color, void* written)
{
    const Rect& r = s.valid;
    const bool attached = s.color == draw_attached_.color && s.written == draw_attached_.written;
    if(attached)
    {
        gl_.BindFramebuffer(GL_READ_FRAMEBUFFER, draw_fbo_);
        gl_.ReadBuffer(GL_COLOR_ATTACHMENT0);
    }
    else
        bindScratch(s.color, 0);
    gl_.ReadPixels(r.left, r.top, r.width(), r.height(), GL_RGBA, GL_UNSIGNED_BYTE, color);
    if(attached)
        gl_.ReadBuffer(GL_COLOR_ATTACHMENT1);
    else
        bindScratch(s.written, 0);
    gl_.ReadPixels(r.left, r.top, r.width(), r.height(), GL_RGBA, GL_UNSIGNED_BYTE, written);
}

bool OpenGLRenderer::readPackedCopy(const ColorSurface& s)
{
    if(!packed_read_supported_)
        return false;
    const Rect& r = s.valid;
    const size_t row_bytes = (size_t)r.width() * 2;
    auto& packed = color_readback_;
    packed.resize(row_bytes * (size_t)r.height());
    if(s.color == draw_attached_.color)
    {
        gl_.BindFramebuffer(GL_READ_FRAMEBUFFER, draw_fbo_);
        gl_.ReadBuffer(GL_COLOR_ATTACHMENT0);
    }
    else
        bindScratch(s.color, 0);
    gl_.PixelStorei(GL_PACK_ALIGNMENT, 2);
    const uint16_t little_endian = 1;
    const bool swap = *reinterpret_cast<const uint8_t*>(&little_endian) == 0;
    if(swap)
        gl_.PixelStorei(GL_PACK_SWAP_BYTES, GL_TRUE);
    gl_.ReadPixels(r.left, r.top, r.width(), r.height(), GL_RGB, GL_UNSIGNED_SHORT_5_6_5, packed.data());
    if(swap)
        gl_.PixelStorei(GL_PACK_SWAP_BYTES, GL_FALSE);
    if(gl_.GetError() != GL_NO_ERROR)
    {
        packed_read_supported_ = false;
        return false;
    }
    ForEachRow(mem_, s, r, [&](int y, uint8_t* dest, size_t offset, size_t count)
    {
        memcpy(dest, packed.data() + (size_t)(y - r.top) * row_bytes + offset, count);
        return true;
    });
    return true;
}

/* Leaves the copy equal to video memory, which holds the pixels rounded to the format, and returns true. */
bool OpenGLRenderer::readBack(ColorSurface& s)
{
    const Rect& r       = s.valid;
    const int   w       = r.width(), h = r.height();
    transfers_.read_back += (uint64_t)w * h * s.bytes;
    if(s.packed_copy && readPackedCopy(s))
    {
        clearWritten(s, r);
        s.write_mask = 0;
        s.copy_safe = true;
        s.packed_copy = false;
        return true;
    }
    s.packed_copy = false;
    const size_t bytes  = (size_t)w * h * 4;
    auto&       rgba    = color_readback_;
    auto&       written = written_readback_;
    rgba.resize(bytes);
    written.resize(bytes);
    gl_.PixelStorei(GL_PACK_ALIGNMENT, 1);

    // Queue both transfers before waiting for either attachment.
    gl_.BindBuffer(GL_PIXEL_PACK_BUFFER, readback_buffer_);
    if(bytes * 2 > readback_capacity_)
    {
        gl_.BufferData(GL_PIXEL_PACK_BUFFER, bytes * 2, nullptr, GL_STREAM_READ);
        readback_capacity_ = bytes * 2;
    }
    readColorAttachments(s, nullptr, reinterpret_cast<void*>(bytes));
    const auto* mapped = static_cast<const uint8_t*>(
        gl_.MapBufferRange(GL_PIXEL_PACK_BUFFER, 0, bytes * 2, GL_MAP_READ_BIT));
    bool copied = false;
    if(mapped)
    {
        memcpy(rgba.data(), mapped, bytes);
        memcpy(written.data(), mapped + bytes, bytes);
        copied = gl_.UnmapBuffer(GL_PIXEL_PACK_BUFFER) == GL_TRUE;
    }
    gl_.BindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    if(!copied)
        readColorAttachments(s, rgba.data(), written.data());

    const uint32_t all   = BytesMask(s.bytes);
    int            first = h, last = -1; /* rows where the copy differs from video memory */
    const auto resolve = [&](int y, size_t i, auto store)
    {
        uint32_t mask = 0;
        for(unsigned int b = 0; b < 4; b++)
            mask |= written[i + b] ? 0xFFu << (8 * b) : 0u;
        mask &= s.write_mask;
        if(!mask)
            return;
        uint8_t*       p    = &rgba[i];
        const uint32_t argb = ((uint32_t)p[3] << 24) | ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
        const uint32_t packed = PackColor(s.format, argb);
        const uint32_t now    = UnpackColor(s.format, store(packed, mask));
        if(now == argb)
            return;
        p[0]  = (uint8_t)(now >> 16);
        p[1]  = (uint8_t)(now >> 8);
        p[2]  = (uint8_t)now;
        p[3]  = (uint8_t)(now >> 24);
        first = std::min(first, y);
        last  = y;
    };
    if(PixelsFitMemorySpans(mem_, s))
    {
        ForEachRow(mem_, s, r, [&](int y, uint8_t* dest, uint32_t offset, uint32_t count)
        {
            const int row = y - r.top;
            size_t i = ((size_t)row * w + offset / s.bytes) * 4;
            for(uint32_t at = 0; at + s.bytes <= count; at += s.bytes, i += 4)
                resolve(row, i, [&](uint32_t value, uint32_t mask)
                {
                    if((mask & all) != all)
                        value = (LoadLE(dest + at, s.bytes) & ~mask) | (value & mask);
                    StoreLE(dest + at, s.bytes, value);
                    return value & all;
                });
            return true;
        });
    }
    else
    {
        for(int y = 0; y < h; y++)
            for(int x = 0; x < w; x++)
            {
                uint32_t addr;
                if(!PixelAddress(mem_, s.offset, s.pitch, s.bytes, r.left + x, r.top + y, addr))
                    continue;
                resolve(y, ((size_t)y * w + x) * 4, [&](uint32_t value, uint32_t mask)
                {
                    WriteMem(mem_, addr, s.bytes, value, mask);
                    return (mask & all) == all ? value & all : ReadMem(mem_, addr, s.bytes);
                });
            }
    }
    if(last >= 0)
    {
        const int rows = last - first + 1;
        transfers_.uploaded += (uint64_t)w * rows * s.bytes;
        gl_.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
        gl_.ActiveTexture(GL_TEXTURE0 + kTextureUnit);
        gl_.BindTexture(GL_TEXTURE_2D, s.color);
        gl_.TexSubImage2D(GL_TEXTURE_2D, 0, r.left, r.top + first, w, rows, GL_RGBA, GL_UNSIGNED_BYTE,
                          &rgba[(size_t)first * w * 4]);
    }
    clearWritten(s, r);
    s.write_mask = 0;
    s.copy_safe = true;
    return true;
}

/* True when the copy equals video memory afterwards. */
bool OpenGLRenderer::readBack(DepthSurface& s)
{
    const Rect& r     = s.valid;
    const int   w     = r.width(), h = r.height();
    auto&       depth = depth_readback_;
    depth.resize((size_t)w * h);
    transfers_.read_back += (uint64_t)w * h * s.bytes;
    gl_.PixelStorei(GL_PACK_ALIGNMENT, 4);
    if(s.buffer == draw_attached_.depth)
        gl_.BindFramebuffer(GL_READ_FRAMEBUFFER, draw_fbo_);
    else
        bindScratch(0, s.buffer);
    gl_.ReadPixels(r.left, r.top, w, h, GL_DEPTH_COMPONENT, GL_FLOAT, depth.data());
    const uint32_t zmax        = s.max();
    const double   depth_scale = std::ldexp(1.0, (int)s.bits);
    const double   depth_unit  = 1.0 / depth_scale;
    bool           exact       = true;
    const auto resolve = [&](uint32_t old, float d)
    {
        /* Unchanged values are left alone: above 24 bits the GPU copy is rounded. */
        if(d == (float)((old & zmax) * depth_unit))
            return old;
        const uint32_t z = FromDepth(d, depth_scale, zmax);
        exact = exact && (float)(z * depth_unit) == d;
        return (old & ~zmax) | z;
    };

    // Resolve each mapped span once if no pixel can straddle a span boundary.
    if(PixelsFitMemorySpans(mem_, s))
    {
        ForEachRow(mem_, s, r, [&](int y, uint8_t* dest, uint32_t offset, uint32_t count)
        {
            const float* row = depth.data() + (size_t)(y - r.top) * w + offset / s.bytes;
            for(uint32_t at = 0; at + s.bytes <= count; at += s.bytes)
            {
                const uint32_t old = LoadLE(dest + at, s.bytes);
                const uint32_t value = resolve(old, *row++);
                if(value != old)
                    StoreLE(dest + at, s.bytes, value);
            }
            return true;
        });
        return exact;
    }

    for(int y = 0; y < h; y++)
        for(int x = 0; x < w; x++)
        {
            uint32_t addr;
            if(!PixelAddress(mem_, s.offset, s.pitch, s.bytes, r.left + x, r.top + y, addr))
                continue;
            const uint32_t old = ReadMem(mem_, addr, s.bytes);
            const uint32_t value = resolve(old, depth[(size_t)y * w + x]);
            if(value != old)
                WriteMem(mem_, addr, s.bytes, value, 0xFFFFFFFFu);
        }
    return exact;
}

void OpenGLRenderer::destroy(ColorSurface& s)
{
    draw_attached_ = Attachments(); /* a deleted name may come back as another texture */
    gl_.DeleteTextures(1, &s.color);
    gl_.DeleteTextures(1, &s.written);
    s.color = s.written = 0;
}

void OpenGLRenderer::destroy(DepthSurface& s)
{
    draw_attached_ = Attachments();
    gl_.DeleteRenderbuffers(1, &s.buffer);
    s.buffer = 0;
}

template <class S>
void OpenGLRenderer::evictSurfaces(std::vector<std::unique_ptr<S>>& surfaces)
{
    while(surfaces.size() > kMaxSurfaces)
    {
        auto oldest = std::min_element(surfaces.begin(), surfaces.end(),
                                       [](const std::unique_ptr<S>& a, const std::unique_ptr<S>& b)
                                       {
                                           return a->used < b->used;
                                       });
        destroy(**oldest);
        surfaces.erase(oldest);
    }
}

void OpenGLRenderer::bindScratch(GLuint texture, GLuint depth)
{
    gl_.BindFramebuffer(GL_FRAMEBUFFER, scratch_fbo_);
    gl_.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    gl_.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);
    const GLenum buffer = texture ? GL_COLOR_ATTACHMENT0 : GL_NONE;
    gl_.DrawBuffers(1, &buffer);
    gl_.ReadBuffer(buffer);
}

/* The decoded texture, checked against its texel memory once per epoch and its palette on every draw. */
TextureEntry* OpenGLRenderer::acquireTexture(const Texture& tex)
{
    const Memory&  tmem = tex.memory ? *tex.memory : mem_;
    if(tex.log2_width > 15 || tex.log2_height > 15)
        return nullptr;
    int height = 0;
    for(unsigned int level = 0; level < LevelCount(tex); level++)
        height += (int)LevelHeight(tex, level);
    if((int)LevelWidth(tex, 0) > max_size_ || height > max_size_)
        return nullptr;

    TextureEntry& entry = textures_[KeyOf(tmem, tex)];
    entry.used          = epoch_;
    bool changed        = false;
    if(tex.memory || entry.validated != epoch_)
    {
        if(!entry.texture)
            entry.spans = TextureSpans(tex);
        changed = !entry.texture || !SnapshotMatches(tmem, entry.spans, entry.bytes);
        if(changed)
            entry.bytes = Snapshot(tmem, entry.spans);
        entry.validated = epoch_;
    }
    if(IsPaletted(tex.format) && tex.palette)
    {
        changed = changed || entry.palette.size() != 256 ||
                  memcmp(entry.palette.data(), tex.palette, 256 * sizeof(uint32_t)) != 0;
        entry.palette.assign(tex.palette, tex.palette + 256);
    }
    if(changed)
        decode(entry, tmem, tex);
    return &entry;
}

void OpenGLRenderer::decode(TextureEntry& entry, const Memory& tmem, const Texture& tex)
{
    const int width = (int)LevelWidth(tex, 0);
    int       rows  = 0;
    for(unsigned int level = 0; level < LevelCount(tex); level++)
    {
        entry.level_row[level] = rows;
        rows += (int)LevelHeight(tex, level);
    }
    std::vector<GLushort> texels((size_t)width * rows * 4, 0);
    for(unsigned int level = 0; level < LevelCount(tex); level++)
        for(int v = 0; v < (int)LevelHeight(tex, level); v++)
            for(int u = 0; u < (int)LevelWidth(tex, level); u++)
            {
                bool           keyed = false;
                const uint32_t argb  = FetchTexel(tmem, tex, level, u, v, keyed);
                GLushort*      p     = &texels[((size_t)(entry.level_row[level] + v) * width + u) * 4];
                p[0]                 = (GLushort)((argb >> 16) & 0xFFu);
                p[1]                 = (GLushort)((argb >> 8) & 0xFFu);
                p[2]                 = (GLushort)(argb & 0xFFu);
                p[3]                 = keyed ? 256u : (GLushort)(argb >> 24);
            }

    gl_.ActiveTexture(GL_TEXTURE0 + kTextureUnit);
    if(!entry.texture)
    {
        gl_.GenTextures(1, &entry.texture);
        gl_.BindTexture(GL_TEXTURE_2D, entry.texture);
        gl_.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        gl_.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        texture_bytes_ += texels.size() * sizeof(GLushort);
    }
    else
        gl_.BindTexture(GL_TEXTURE_2D, entry.texture);
    gl_.PixelStorei(GL_UNPACK_ALIGNMENT, 2);
    gl_.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16UI, width, rows, 0, GL_RGBA_INTEGER, GL_UNSIGNED_SHORT, texels.data());
    transfers_.texture_uploads++;
    entry.width  = width;
    entry.height = rows;
}

void OpenGLRenderer::evictTextures()
{
    while(texture_bytes_ > kTextureBudget && !textures_.empty())
    {
        auto oldest = textures_.begin();
        for(auto it = textures_.begin(); it != textures_.end(); ++it)
            if(it->second.used < oldest->second.used)
                oldest = it;
        texture_bytes_ -= (size_t)oldest->second.width * oldest->second.height * 4 * sizeof(GLushort);
        gl_.DeleteTextures(1, &oldest->second.texture);
        textures_.erase(oldest);
    }
}

} // namespace

std::unique_ptr<Renderer> CreateOpenGLRenderer(const Memory& mem)
{
    std::unique_ptr<OpenGLRenderer> renderer(new OpenGLRenderer(mem));
    std::string                     error;
    if(renderer->open(error))
        return std::unique_ptr<Renderer>(std::move(renderer));
    static bool reported = false;
    if(!reported)
    {
        reported = true;
        gfx3d_log("Gfx3D: no OpenGL renderer (%s), drawing on the CPU\n", error.c_str());
    }
    return nullptr;
}

} // namespace Gfx3D

#else

namespace Gfx3D
{

std::unique_ptr<Renderer> CreateOpenGLRenderer(const Memory& /*mem*/)
{
    return nullptr;
}

} // namespace Gfx3D

#endif
