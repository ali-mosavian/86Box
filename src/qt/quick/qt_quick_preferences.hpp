/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          AppPreferences, what the Preferences page shows: one table of
 *          preference descriptors as rows, the sections they are in and
 *          the shortcuts. The app fills the table over its global
 *          settings; the tests over values in memory.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_PREFERENCES_HPP
#define QT_QUICK_PREFERENCES_HPP

#include "qt_quick_shortcuts.hpp"

#include <QAbstractListModel>
#include <QList>
#include <QObject>
#include <QUrl>
#include <QVariant>
#include <QtQml/qqmlregistration.h>

#include <functional>

/* A whole number typed after a Choice, such as a width or a frame rate,
   with a value of its own. Texts are untranslated. */
struct PreferenceField {
    /* What it is, such as "Width", and its unit, such as "px" */
    const char *name = "";
    const char *unit = nullptr;
    /* A text before it, such as the "×" between a width and a height */
    const char *before = nullptr;
    int         from   = 0;
    int         to     = 0;
    int         step   = 1;

    std::function<int()>     read;
    std::function<void(int)> write;
};

/* One preference: where it is shown, how it is changed and where its value
   lives. Texts are untranslated; the model translates them as it shows
   them. read and write work on the app's setting, write saving it too. */
struct Preference {
    /* The control it is changed with. Folder and File hold a path; None
       has only its status and its actions. */
    enum Kind {
        Toggle,
        Choice,
        Segments,
        Slider,
        Folder,
        File,
        None,
    };

    QString     key;
    QString     section;
    const char *label  = "";
    const char *detail = nullptr;
    Kind        kind   = Toggle;

    std::function<QVariant()>             read;
    std::function<void(const QVariant &)> write;
    /* The values a Choice or Segments takes, as maps of value and text, the
       text translated */
    std::function<QVariantList()> choices;
    /* Whether it can be changed now, and a line saying why not; always when
       not given */
    std::function<bool()> enabled;
    const char           *disabledNote = nullptr;
    /* The value "Reset all" gives it; it keeps its value without one */
    QVariant defaultValue;
    /* For a Slider: from, to and step, percent to show values as percent of
       1, and reset to give it a button back to its default value */
    QVariantMap range;
    /* For a File: what an empty path shows */
    const char *placeholder = nullptr;
    /* For a Choice: numbers typed after it. They count while its value is
       fieldsWhen and are dimmed otherwise, or hidden with hideFields. */
    QList<PreferenceField> fields;
    QVariant               fieldsWhen;
    bool                   hideFields = false;
    /* Buttons after the control, as maps of id, text (untranslated),
       optionally kind ("quiet"), optionally ask, a question the user
       answers first, as a map of title, text and button (untranslated), and
       optionally pick ("folder"), a path the user picks first; act runs one,
       with the path picked */
    std::function<QVariantList()>                      actions;
    std::function<void(const QString &, const QUrl &)> act;
    /* A state shown before the buttons, as a map of text (translated) and
       kind (as Status's) */
    std::function<QVariantMap()> status;
};

/* The preferences as rows, one per descriptor, in the table's order. Roles:
   key, section, label, detail, kind, choices, value, defaultValue, editable
   (whether it can be changed now), disabledNote, range, placeholder, actions,
   status, fields (maps of name, unit, before, from, to, step, when and
   hide), fieldValues (their numbers), and search, every text of the row in
   one, for finding it. */
class PreferenceModel final : public QAbstractListModel {
    Q_OBJECT

public:
    enum Role {
        Key = Qt::UserRole + 1,
        Section,
        Label,
        Detail,
        Kind,
        Choices,
        Value,
        DefaultValue,
        Enabled,
        DisabledNote,
        Range,
        Placeholder,
        Actions,
        Status,
        Fields,
        FieldValues,
        Search,
    };

    explicit PreferenceModel(const QList<Preference> &table, QObject *parent = nullptr);

    int                    rowCount(const QModelIndex &parent = {}) const override;
    QVariant               data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    /* The row of a key, or -1 */
    int row(const QString &key) const;
    /* Writes a value, unless it is the value already or the preference
       cannot be changed now. Returns whether it wrote it. */
    bool set(const QString &key, const QVariant &value);
    void act(const QString &key, const QString &action, const QUrl &picked = {});
    /* Writes a number of a preference's fields, kept to its range, while
       they count. Returns whether it wrote it. */
    bool setField(const QString &key, int field, int value);
    /* Gives every preference that has one its default value */
    void resetAll();
    /* Reads every value again, as after another process changed them, and
       says which rows changed */
    void reload();
    /* Every row's texts changed, as after the language did */
    void retranslate();

private:
    struct Shown {
        QVariant     value;
        bool         enabled;
        QVariantMap  status;
        QVariantList actions;
        QVariantList fieldValues;
        /* The values it takes, which can follow another row's value */
        QVariantList choices;

        bool operator==(const Shown &other) const
        {
            return (value == other.value) && (enabled == other.enabled) && (status == other.status) && (actions == other.actions)
                && (fieldValues == other.fieldValues) && (choices == other.choices);
        }
    };

    Shown read(const Preference &preference) const;

    QList<Preference> table;
    QList<Shown>      shown;
};

/* The preferences the Preferences page shows and changes. Changes are
   written at once; changed() says so, for the app to pass them on. */
class AppPreferences : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("The app gives the window its preferences")

    /* One row per preference, with PreferenceModel's roles */
    Q_PROPERTY(QAbstractItemModel *settings READ settings CONSTANT)
    /* The sections in order, as maps of id and title */
    Q_PROPERTY(QVariantList sections READ sections NOTIFY sectionsChanged)
    Q_PROPERTY(Shortcuts *shortcuts READ shortcuts CONSTANT)
    /* The section the shortcuts are shown at the end of */
    Q_PROPERTY(QString shortcutsSection READ shortcutsSection CONSTANT)

public:
    struct Section {
        QString     id;
        const char *title;
    };

    /* Shows table in sections, and the shortcuts at the end of the section
       shortcutsSection, when given */
    AppPreferences(const QList<Section> &sections, const QList<Preference> &table, Shortcuts *shortcuts = nullptr,
                   const QString &shortcutsSection = {}, QObject *parent = nullptr);

    QAbstractItemModel *settings() const { return model; }
    QVariantList        sections() const;
    Shortcuts          *shortcuts() const { return keys; }
    QString             shortcutsSection() const { return keysSection; }

    /* Changes a preference; false when it was not changed */
    Q_INVOKABLE bool set(const QString &key, const QVariant &value);
    /* Runs one of a preference's actions, with the path the user picked
       for one that asks for it */
    Q_INVOKABLE void act(const QString &key, const QString &action, const QUrl &picked = QUrl());
    /* Changes a number typed after a preference's choice; false when it
       was not changed */
    Q_INVOKABLE bool setField(const QString &key, int field, int value);
    /* Gives every preference and shortcut its default */
    Q_INVOKABLE void resetAll();
    /* Reads every preference again, as after another process changed them */
    Q_INVOKABLE void reload();

signals:
    void sectionsChanged();
    /* A preference or a shortcut was changed here and saved */
    void changed();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QList<Section>   sectionList;
    PreferenceModel *model;
    Shortcuts       *keys;
    QString          keysSection;
};

#endif
