/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ScreenEffects: editing a machine's screen effects and handing
 *          them to its screens.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_screeneffects.hpp"

#include <QDir>
#include <QFileInfo>

#include <algorithm>

namespace {

QVariantMap
settingMap(const EffectPreset::Setting &setting, double value)
{
    return {
        { QStringLiteral("id"),       setting.id       },
        { QStringLiteral("text"),     setting.text     },
        { QStringLiteral("from"),     setting.from     },
        { QStringLiteral("to"),       setting.to       },
        { QStringLiteral("step"),     setting.step     },
        { QStringLiteral("value"),    value            },
        { QStringLiteral("standard"), setting.standard },
    };
}

}

ScreenEffects::ScreenEffects(ScreenEffectsStore *store, QObject *parent)
    : QObject(parent)
    , store(store)
{
    reload();
}

void
ScreenEffects::reload()
{
    const ScreenEffectsStore::Saved saved = store->load(&isOwn);
    list                                  = saved.effects;
    pictureScale                          = saved.scale;
    pictureTube                           = saved.tube;
    chosen                                = list.isEmpty() ? -1 : std::clamp(chosen, 0, int(list.size()) - 1);
    emit effectsChanged();
    emit selectedChanged();
    emit settingsChanged();
    emit pictureChanged();
    emit chainChanged();
}

const EffectPreset &
ScreenEffects::preset(const QString &path) const
{
    auto known = presets.constFind(path);
    if (known == presets.constEnd())
        known = presets.insert(path, store->describe(path));
    return *known;
}

QString
ScreenEffects::needs(const QString &path) const
{
    const QString method = preset(path).needs;
    return (method.isEmpty() || store->draws(method)) ? QString() : method;
}

bool
ScreenEffects::has(const QString &path) const
{
    return std::any_of(list.cbegin(), list.cend(), [&path](const ScreenEffectsStore::Effect &effect) { return effect.path == path; });
}

int
ScreenEffects::most() const
{
    return store->most();
}

QString
ScreenEffects::folder() const
{
    return store->folder();
}

bool
ScreenEffects::drawsOpenGL() const
{
    return store->draws(QStringLiteral("OpenGL"));
}

bool
ScreenEffects::everyMachines() const
{
    QStringList paths;
    for (const ScreenEffectsStore::Effect &effect : list)
        paths.append(effect.path);
    return paths == store->everyMachine();
}

QVariantList
ScreenEffects::effects() const
{
    QVariantList shown;
    for (const ScreenEffectsStore::Effect &effect : list) {
        const EffectPreset &read    = preset(effect.path);
        bool                changed = false;
        for (const EffectPreset::Setting &setting : read.settings)
            changed = changed || (effect.values.value(setting.id, setting.standard) != setting.standard);
        shown.append(QVariantMap {
            { QStringLiteral("name"),    read.name                     },
            { QStringLiteral("path"),    effect.path                   },
            { QStringLiteral("on"),      effect.on                     },
            { QStringLiteral("needs"),   needs(effect.path)            },
            { QStringLiteral("problem"), problems.value(effect.path)   },
            { QStringLiteral("changed"), changed                       },
        });
    }
    return shown;
}

void
ScreenEffects::select(int index)
{
    index = ((index >= 0) && (index < list.size())) ? index : -1;
    if (index == chosen)
        return;
    chosen = index;
    emit selectedChanged();
    emit settingsChanged();
}

QVariantList
ScreenEffects::settings() const
{
    QVariantList shown;
    if (chosen < 0)
        return shown;
    const ScreenEffectsStore::Effect &effect = list.at(chosen);
    for (const EffectPreset::Setting &setting : preset(effect.path).settings)
        shown.append(settingMap(setting, effect.values.value(setting.id, setting.standard)));
    return shown;
}

QVariantList
ScreenEffects::found() const
{
    const QDir   root(store->folder());
    QVariantList shown;
    for (const EffectPreset &each : available) {
        /* The folder under the presets' own that holds it, such as "crt" */
        const QString     relative = root.relativeFilePath(each.path);
        const QStringList parts    = relative.split(QLatin1Char('/'));
        shown.append(QVariantMap {
            { QStringLiteral("name"),   each.name                                                      },
            { QStringLiteral("path"),   each.path                                                      },
            { QStringLiteral("group"),  parts.size() > 1 ? parts.first() : QString()                    },
            { QStringLiteral("detail"), relative                                                       },
            { QStringLiteral("kind"),   each.needs                                                     },
            { QStringLiteral("needs"),  (each.needs.isEmpty() || store->draws(each.needs)) ? QString() : each.needs },
            { QStringLiteral("inUse"),  has(each.path)                                                 },
        });
    }
    return shown;
}

void
ScreenEffects::findPresets()
{
    available = store->found();
    /* Those in the folder itself first, then by their folder, by name */
    const QDir root(store->folder());
    const auto group = [&root](const EffectPreset &preset) {
        const QString folder = QFileInfo(root.relativeFilePath(preset.path)).path();
        return folder == QLatin1String(".") ? QString() : folder;
    };
    std::stable_sort(available.begin(), available.end(), [&group](const EffectPreset &a, const EffectPreset &b) {
        const int byFolder = group(a).compare(group(b), Qt::CaseInsensitive);
        return byFolder ? (byFolder < 0) : (QFileInfo(a.path).fileName().compare(QFileInfo(b.path).fileName(), Qt::CaseInsensitive) < 0);
    });
    emit foundChanged();
}

void
ScreenEffects::setScale(double scale)
{
    if (scale <= 0 || qFuzzyCompare(scale, pictureScale))
        return;
    pictureScale = scale;
    emit pictureChanged();
    changed();
}

void
ScreenEffects::setTube(bool tube)
{
    if (tube == pictureTube)
        return;
    pictureTube = tube;
    emit pictureChanged();
    changed();
}

EffectChain
ScreenEffects::chain() const
{
    EffectChain drawn;
    drawn.scale = pictureScale;
    drawn.tube  = pictureTube;
    for (const ScreenEffectsStore::Effect &effect : list) {
        if (effect.on && needs(effect.path).isEmpty())
            drawn.effects.append({ effect.path, effect.values });
    }
    if (!tried.isEmpty() && !has(tried) && needs(tried).isEmpty())
        drawn.effects.append({ tried, {} });
    return drawn;
}

void
ScreenEffects::setProblems(const QHash<QString, QString> &found)
{
    bool differs = false;
    for (auto each = found.cbegin(); each != found.cend(); ++each) {
        if (problems.value(each.key()) != each.value()) {
            problems.insert(each.key(), each.value());
            differs = true;
        }
    }
    if (differs)
        emit effectsChanged();
}

void
ScreenEffects::save()
{
    store->save({ list, pictureScale, pictureTube });
}

void
ScreenEffects::changed()
{
    isOwn = true;
    save();
    emit effectsChanged();
    emit chainChanged();
}

bool
ScreenEffects::add(const QString &path)
{
    if (path.isEmpty() || has(path) || (list.size() >= most()))
        return false;
    list.append({ path, true, {} });
    if (tried == path) {
        tried.clear();
        emit previewingChanged();
    }
    changed();
    select(int(list.size()) - 1);
    emit foundChanged();
    return true;
}

void
ScreenEffects::remove(int index)
{
    if ((index < 0) || (index >= list.size()))
        return;
    list.removeAt(index);
    if (chosen >= list.size())
        chosen = int(list.size()) - 1;
    else if (chosen > index)
        chosen--;
    changed();
    emit selectedChanged();
    emit settingsChanged();
    emit foundChanged();
}

void
ScreenEffects::move(int from, int to)
{
    if ((from < 0) || (from >= list.size()) || (to < 0) || (to >= list.size()) || (from == to))
        return;
    list.move(from, to);
    if (chosen == from)
        chosen = to;
    else if ((from < chosen) && (chosen <= to))
        chosen--;
    else if ((to <= chosen) && (chosen < from))
        chosen++;
    changed();
    emit selectedChanged();
}

void
ScreenEffects::setOn(int index, bool on)
{
    if ((index < 0) || (index >= list.size()) || (list.at(index).on == on))
        return;
    list[index].on = on;
    changed();
}

void
ScreenEffects::removeAll()
{
    if (list.isEmpty())
        return;
    list.clear();
    chosen = -1;
    changed();
    emit selectedChanged();
    emit settingsChanged();
    emit foundChanged();
}

void
ScreenEffects::setValue(const QString &id, double value)
{
    if (chosen < 0)
        return;
    ScreenEffectsStore::Effect &effect = list[chosen];
    for (const EffectPreset::Setting &setting : preset(effect.path).settings) {
        if (setting.id != id)
            continue;
        value = std::clamp(value, std::min(setting.from, setting.to), std::max(setting.from, setting.to));
        if (effect.values.value(id, setting.standard) == value)
            return;
        if (value == setting.standard)
            effect.values.remove(id);
        else
            effect.values.insert(id, value);
        changed();
        emit settingsChanged();
        return;
    }
}

void
ScreenEffects::resetValue(const QString &id)
{
    if ((chosen < 0) || !list[chosen].values.remove(id))
        return;
    changed();
    emit settingsChanged();
}

void
ScreenEffects::resetEffect()
{
    if ((chosen < 0) || list.at(chosen).values.isEmpty())
        return;
    list[chosen].values.clear();
    changed();
    emit settingsChanged();
}

void
ScreenEffects::preview(const QString &path)
{
    if (tried == path)
        return;
    tried = path;
    emit previewingChanged();
    emit chainChanged();
}

void
ScreenEffects::endPreview()
{
    preview(QString());
}

void
ScreenEffects::useForEveryMachine()
{
    QStringList paths;
    for (const ScreenEffectsStore::Effect &effect : list)
        paths.append(effect.path);
    store->setEveryMachine(paths);
    emit effectsChanged();
}

void
ScreenEffects::drawWithOpenGL()
{
    if (openGLLater)
        return;
    store->drawWithOpenGL();
    openGLLater = true;
    emit openGLNextChanged();
}
