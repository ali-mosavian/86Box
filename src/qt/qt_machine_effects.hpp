/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          EmulatorEffectsStore, where the running machine's screen
 *          effects are kept: its own list in its configuration's GL3
 *          Shaders section, each preset's settings in its "GL3 Shaders -
 *          <name>" section, every machine's list in the global
 *          configuration's shader_preset, and the presets to add in the
 *          global data folder's shaders folder. The OpenGL renderer reads
 *          the presets a machine draws from it too.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_EFFECTS_HPP
#define QT_MACHINE_EFFECTS_HPP

#include "qt_quick_screeneffects.hpp"

#include <functional>

class EmulatorEffectsStore final : public ScreenEffectsStore {
public:
    /* keep has the machine's configuration saved soon */
    explicit EmulatorEffectsStore(std::function<void()> keep);

    Saved               load(bool *own) override;
    void                save(const Saved &saved) override;
    QStringList         everyMachine() override;
    void                setEveryMachine(const QStringList &presets) override;
    int                 most() const override;
    EffectPreset        describe(const QString &path) override;
    QList<EffectPreset> found() override;
    QString             folder() const override;
    bool                draws(const QString &method) const override;
    void                drawWithOpenGL() override;

    /* The presets the machine draws, in order: those of its own list that
       are on, or every machine's */
    static QStringList drawn();

private:
    /* The section of the machine's configuration that keeps the preset's
       settings */
    QByteArray section(const QString &path);

    std::function<void()>        keep;
    QHash<QString, EffectPreset> read;
    QHash<QString, QByteArray>   names;
};

#endif
