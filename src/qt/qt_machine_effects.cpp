/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          EmulatorEffectsStore: the running machine's screen effects in
 *          the emulator's settings.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_effects.hpp"
#include "qt_machine_graphics.hpp"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QQuickWindow>

#include <cstring>

extern "C" {
#include <86box/86box.h>
#include <86box/ini.h>
#include <86box/config.h>
#include <86box/plat.h>
#include <86box/qt_glsl.h>
#include <86box/qt_glslp_parser.h>
#include <86box/renderdefs.h>
#include <86box/video.h>

extern char gl3_shader_file[MAX_USER_SHADERS][512];
extern int  gl3_shader_off[MAX_USER_SHADERS];
extern int  gl3_shaders_own;
}

namespace {

/* Every machine's presets, kept in one setting, apart by semicolons */
const QChar apart = QLatin1Char(';');

QStringList
everyMachines()
{
    return QString::fromLocal8Bit(default_shader_preset).split(apart, Qt::SkipEmptyParts);
}

const QString openGL = QStringLiteral("OpenGL");

/* Presets looked for in the folder, at most */
constexpr int mostFound = 1000;

}

EmulatorEffectsStore::EmulatorEffectsStore(std::function<void()> keep)
    : keep(std::move(keep))
{
}

QStringList
EmulatorEffectsStore::drawn()
{
    if (!gl3_shaders_own)
        return everyMachines();
    QStringList presets;
    for (int i = 0; (i < MAX_USER_SHADERS) && gl3_shader_file[i][0]; i++) {
        if (!gl3_shader_off[i])
            presets.append(QString::fromLocal8Bit(gl3_shader_file[i]));
    }
    return presets;
}

ScreenEffectsStore::Saved
EmulatorEffectsStore::load(bool *own)
{
    *own = gl3_shaders_own;
    Saved saved;
    const auto add = [this, &saved](const QString &path, bool on) {
        Effect           effect { path, on, {} };
        const QByteArray head = section(path);
        for (const EffectPreset::Setting &setting : describe(path).settings) {
            const double value = config_get_double(head.constData(), setting.id.toUtf8().constData(), setting.standard);
            if (value != setting.standard)
                effect.values.insert(setting.id, value);
        }
        saved.effects.append(effect);
    };
    if (gl3_shaders_own) {
        for (int i = 0; (i < MAX_USER_SHADERS) && gl3_shader_file[i][0]; i++)
            add(QString::fromLocal8Bit(gl3_shader_file[i]), !gl3_shader_off[i]);
    } else {
        for (const QString &path : everyMachines())
            add(path, true);
    }
    saved.scale = video_gl_input_scale;
    saved.tube  = (video_gl_input_scale_mode == FULLSCR_SCALE_43) || (video_gl_input_scale_mode == FULLSCR_SCALE_INT43);
    return saved;
}

void
EmulatorEffectsStore::save(const Saved &saved)
{
    memset(gl3_shader_file, 0, sizeof(gl3_shader_file));
    memset(gl3_shader_off, 0, sizeof(gl3_shader_off));
    gl3_shaders_own = 1;
    for (int i = 0; (i < saved.effects.size()) && (i < MAX_USER_SHADERS); i++) {
        const Effect &effect = saved.effects.at(i);
        snprintf(gl3_shader_file[i], sizeof(gl3_shader_file[i]), "%s", effect.path.toLocal8Bit().constData());
        gl3_shader_off[i] = !effect.on;
        /* A setting at the preset's own value follows the preset */
        const QByteArray head = section(effect.path);
        for (const EffectPreset::Setting &setting : describe(effect.path).settings) {
            const QByteArray id = setting.id.toUtf8();
            if (effect.values.contains(setting.id))
                config_set_double(head.constData(), id.constData(), effect.values.value(setting.id));
            else
                config_delete_var(head.constData(), id.constData());
        }
    }
    video_gl_input_scale = saved.scale;
    /* Whole steps of the shape it had stay */
    const bool tube = (video_gl_input_scale_mode == FULLSCR_SCALE_43) || (video_gl_input_scale_mode == FULLSCR_SCALE_INT43);
    if (saved.tube != tube)
        video_gl_input_scale_mode = saved.tube ? FULLSCR_SCALE_43 : FULLSCR_SCALE_FULL;
    keep();
}

QStringList
EmulatorEffectsStore::everyMachine()
{
    return everyMachines();
}

void
EmulatorEffectsStore::setEveryMachine(const QStringList &presets)
{
    QByteArray kept;
    for (const QString &path : presets) {
        const QByteArray each = (kept.isEmpty() ? QByteArray() : QByteArray(1, ';')) + path.toLocal8Bit();
        if (kept.size() + each.size() >= int(sizeof(default_shader_preset)))
            break;
        kept += each;
    }
    snprintf(default_shader_preset, sizeof(default_shader_preset), "%s", kept.constData());
    config_save_global_setting("Screen", "shader_preset");
}

int
EmulatorEffectsStore::most() const
{
    return MAX_USER_SHADERS;
}

EffectPreset
EmulatorEffectsStore::describe(const QString &path)
{
    const auto known = read.constFind(path);
    if (known != read.constEnd())
        return *known;
    EffectPreset preset { path, QFileInfo(path).completeBaseName(), openGL, {} };
    if (glslp_t *parsed = glslp_parse(path.toLocal8Bit().constData())) {
        names.insert(path, QByteArray(parsed->name));
        for (int i = 0; i < parsed->num_parameters; i++) {
            const struct parameter &each = parsed->parameters[i];
            preset.settings.append({ QString::fromUtf8(each.id), QString::fromUtf8(each.description), each.min, each.max, each.step,
                                     each.default_value });
        }
        glslp_free(parsed);
    }
    read.insert(path, preset);
    return preset;
}

QByteArray
EmulatorEffectsStore::section(const QString &path)
{
    if (!names.contains(path))
        describe(path);
    return QByteArray("GL3 Shaders - ") + names.value(path, QFileInfo(path).fileName().toLocal8Bit());
}

QList<EffectPreset>
EmulatorEffectsStore::found()
{
    QList<EffectPreset> presets;
    const QString       root = folder();
    QDir().mkpath(root);
    QDirIterator each(root, { QStringLiteral("*.glslp") }, QDir::Files, QDirIterator::Subdirectories | QDirIterator::FollowSymlinks);
    while (each.hasNext() && (presets.size() < mostFound)) {
        const QString path = each.next();
        presets.append({ path, QFileInfo(path).completeBaseName(), openGL, {} });
    }
    return presets;
}

QString
EmulatorEffectsStore::folder() const
{
    char data[1024] = {};
    plat_get_global_data_dir(data, sizeof(data));
    return QDir(QString::fromLocal8Bit(data)).filePath(QStringLiteral("shaders"));
}

bool
EmulatorEffectsStore::draws(const QString &method) const
{
    return method.isEmpty() || ((method == openGL) && (MachineGraphics::current() == QSGRendererInterface::OpenGL));
}

void
EmulatorEffectsStore::drawWithOpenGL()
{
    vid_api = plat_vidapi(RENDERER_NAME_QT_OPENGL3);
    keep();
}
