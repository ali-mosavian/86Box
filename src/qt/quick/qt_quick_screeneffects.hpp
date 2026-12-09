/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ScreenEffects, a machine's screen effects as the Screen effects
 *          panel edits them: the list in order, each on or off with its
 *          settings, the effects there are to add, one tried on the
 *          picture first, and the picture given to them. It hands the
 *          screens an EffectChain and keeps the list through a
 *          ScreenEffectsStore: the emulator's settings in the app, a fake
 *          in the tests.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_SCREENEFFECTS_HPP
#define QT_QUICK_SCREENEFFECTS_HPP

#include <QHash>
#include <QObject>
#include <QStringList>
#include <QUrl>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include "qt_quick_effectchain.hpp"

/* A preset file as a store reads it */
struct EffectPreset {
    struct Setting {
        QString id;
        /* In words, such as "Scanline strength" */
        QString text;
        double  from     = 0;
        double  to       = 1;
        double  step     = 0.1;
        double  standard = 0;
    };

    QString path;
    /* As the list shows it, such as "crt-geom" */
    QString name;
    /* The drawing method it needs, such as "OpenGL", or empty for any */
    QString needs;
    /* Read only by describe(), not by found() */
    QList<Setting> settings;
};

/* Where a machine's effects are kept, and the presets there are */
class ScreenEffectsStore {
public:
    struct Effect {
        QString                path;
        bool                   on = true;
        QHash<QString, double> values;
    };
    struct Saved {
        QList<Effect>      effects;
        double scale = 1.0;
        bool   tube  = false;
    };

    virtual ~ScreenEffectsStore() = default;

    /* The machine's effects; when it has none of its own, every
       machine's, and own is false */
    virtual Saved load(bool *own) = 0;
    /* As the machine's own */
    virtual void save(const Saved &saved) = 0;
    /* The presets every machine without its own uses, in order */
    virtual QStringList everyMachine() = 0;
    virtual void        setEveryMachine(const QStringList &presets) = 0;
    /* How many effects a list may have */
    virtual int most() const = 0;

    /* A preset with its settings */
    virtual EffectPreset describe(const QString &path) = 0;
    /* The presets in the folder kept for them, without their settings */
    virtual QList<EffectPreset> found() = 0;
    /* That folder, which "Add a preset file…" opens at */
    virtual QString folder() const = 0;

    /* Whether the machine draws with a method, such as "OpenGL" */
    virtual bool draws(const QString &method) const = 0;
    /* Has the machine draw with OpenGL from its next start */
    virtual void drawWithOpenGL() = 0;
};

class ScreenEffects : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("The machine gives its screen effects")

    /* { name, path, on, needs, problem, changed } each, in order: needs the
       drawing method the effect waits for, problem what kept it from
       showing, changed whether a setting differs from the preset's own */
    Q_PROPERTY(QVariantList effects READ effects NOTIFY effectsChanged)
    Q_PROPERTY(int count READ count NOTIFY effectsChanged)
    Q_PROPERTY(int most READ most CONSTANT)
    /* The effect whose settings show, or -1 */
    Q_PROPERTY(int selected READ selected WRITE select NOTIFY selectedChanged)
    /* The selected effect's { id, text, from, to, step, value, standard } */
    Q_PROPERTY(QVariantList settings READ settings NOTIFY settingsChanged)
    /* The presets there are to add: { name, path, group, detail, kind,
       needs, inUse } each, by group: kind the drawing method the preset
       needs, or empty for any, and needs that method where the machine
       does not draw with it */
    Q_PROPERTY(QVariantList found READ found NOTIFY foundChanged)
    Q_PROPERTY(QString folder READ folder CONSTANT)
    Q_PROPERTY(QUrl folderUrl READ folderUrl CONSTANT)
    /* The preset tried on the picture before it is added, or empty */
    Q_PROPERTY(QString previewing READ previewing NOTIFY previewingChanged)
    /* Whether the machine draws with OpenGL, which the picture given to
       the effects needs, and whether it will from its next start */
    Q_PROPERTY(bool drawsOpenGL READ drawsOpenGL NOTIFY effectsChanged)
    Q_PROPERTY(bool openGLNext READ openGLNext NOTIFY openGLNextChanged)
    /* The picture given to the effects: times its size, and whether it is
       shaped 4:3 first, as a tube monitor's */
    Q_PROPERTY(double scale READ scale WRITE setScale NOTIFY pictureChanged)
    Q_PROPERTY(bool tube READ tube WRITE setTube NOTIFY pictureChanged)
    /* Whether the list is the machine's own, and whether every machine
       without one has the same list */
    Q_PROPERTY(bool own READ own NOTIFY effectsChanged)
    Q_PROPERTY(bool everyMachines READ everyMachines NOTIFY effectsChanged)

public:
    /* Keeps the list through store, which outlives it */
    explicit ScreenEffects(ScreenEffectsStore *store, QObject *parent = nullptr);

    QVariantList       effects() const;
    int                count() const { return list.size(); }
    int                most() const;
    int                selected() const { return chosen; }
    void               select(int index);
    QVariantList       settings() const;
    QVariantList       found() const;
    QString            folder() const;
    QUrl               folderUrl() const { return QUrl::fromLocalFile(folder()); }
    QString            previewing() const { return tried; }
    bool               drawsOpenGL() const;
    bool               openGLNext() const { return openGLLater; }
    double             scale() const { return pictureScale; }
    void               setScale(double scale);
    bool               tube() const { return pictureTube; }
    void               setTube(bool tube);
    bool               own() const { return isOwn; }
    bool               everyMachines() const;

    /* What the screens draw: the effects that are on and can show, and the
       one tried last */
    EffectChain chain() const;
    /* What kept effects from showing, by their preset, from the screens;
       an empty text where one shows */
    void setProblems(const QHash<QString, QString> &problems);

    /* At the end of the list, selected; false when the list is full or
       already has it */
    Q_INVOKABLE bool add(const QString &path);
    /* A preset file picked with the system's dialog */
    Q_INVOKABLE bool addFile(const QUrl &file) { return add(file.isLocalFile() ? file.toLocalFile() : file.toString()); }
    Q_INVOKABLE void remove(int index);
    Q_INVOKABLE void move(int from, int to);
    Q_INVOKABLE void setOn(int index, bool on);
    Q_INVOKABLE void removeAll();
    /* A setting of the selected effect, kept in its range */
    Q_INVOKABLE void setValue(const QString &id, double value);
    Q_INVOKABLE void resetValue(const QString &id);
    /* All of the selected effect's settings back to the preset's own */
    Q_INVOKABLE void resetEffect();
    /* Shows a preset on the picture without adding it, until another,
       endPreview() or add() */
    Q_INVOKABLE void preview(const QString &path);
    Q_INVOKABLE void endPreview();
    /* Makes the list every machine's that has none of its own */
    Q_INVOKABLE void useForEveryMachine();
    Q_INVOKABLE void drawWithOpenGL();
    /* Looks for presets again, as the list to add from opens */
    Q_INVOKABLE void findPresets();
    /* Reads the list again, as after every machine's changed */
    Q_INVOKABLE void reload();

signals:
    void effectsChanged();
    void selectedChanged();
    void settingsChanged();
    void foundChanged();
    void previewingChanged();
    void openGLNextChanged();
    void pictureChanged();
    /* What the screens draw changed */
    void chainChanged();

private:
    const EffectPreset &preset(const QString &path) const;
    QString             needs(const QString &path) const;
    bool                has(const QString &path) const;
    /* After a change to the list: kept as the machine's own */
    void                changed();
    void                save();

    ScreenEffectsStore                   *store;
    QList<ScreenEffectsStore::Effect>     list;
    mutable QHash<QString, EffectPreset>  presets;
    QList<EffectPreset>                   available;
    QHash<QString, QString>               problems;
    QString                               tried;
    int                                   chosen       = -1;
    double                                pictureScale = 1.0;
    bool                                  pictureTube  = false;
    bool                                  isOwn        = false;
    bool                                  openGLLater  = false;
};

#endif
