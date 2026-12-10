/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Shortcuts, the keys of the app's commands as one model over a
 *          table of key bindings: what each is, changing one with the
 *          keys pressed, and the clashes that makes. The app fills the
 *          table over the emulator's bindings; the tests over memory.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_SHORTCUTS_HPP
#define QT_QUICK_SHORTCUTS_HPP

#include <QAbstractListModel>
#include <QList>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

#include <functional>

/* One key binding: a command and the keys that run it, as a portable key
   sequence such as "Ctrl+Alt+PgUp", empty for none. read and write work on
   the app's binding, write saving it too. */
struct KeyBinding {
    QString name;
    /* What the command does, untranslated */
    const char *label = "";
    /* The group it is listed in, as an id; groups lists their titles */
    QString group;
    /* Shown with the preferences, not only in the full list */
    bool    featured = false;
    QString defaultSequence;

    std::function<QString()>             read;
    std::function<void(const QString &)> write;
};

/* The key bindings as rows, in the table's order. Roles: name, label, group,
   sequence (portable), keys (the keys to show, such as "Ctrl Alt PgUp"),
   isDefault, featured. */
class Shortcuts final : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("The app gives the window its shortcuts")

    /* The groups in order, as maps of id, title and note */
    Q_PROPERTY(QVariantList groups READ groups NOTIFY groupsChanged)
    Q_PROPERTY(int count READ count CONSTANT)

public:
    enum Role {
        Name = Qt::UserRole + 1,
        Label,
        Group,
        Sequence,
        Keys,
        IsDefault,
        Featured,
    };

    /* A group's title and what it says under it, such as why some keys
       stay with the program in a machine; both untranslated */
    struct GroupTitle {
        QString     id;
        const char *title;
        const char *note = nullptr;
    };

    explicit Shortcuts(const QList<GroupTitle> &groups, const QList<KeyBinding> &table, QObject *parent = nullptr);

    int                    rowCount(const QModelIndex &parent = {}) const override;
    QVariant               data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QVariantList groups() const;
    int          count() const { return table.size(); }

    /* The portable sequence of a key press, or an empty string for a key
       that only modifies others, such as Shift alone */
    Q_INVOKABLE static QString sequenceOf(int key, int modifiers);
    /* The keys of a portable sequence as the UI shows them: "Ctrl Alt PgUp" */
    Q_INVOKABLE static QString keysOf(const QString &sequence);
    /* Whether the system keeps a sequence for itself, such as Alt+Tab */
    Q_INVOKABLE static bool reserved(const QString &sequence);

    /* The label of the command other than name that sequence runs now, or
       an empty string when none does */
    Q_INVOKABLE QString clashWith(const QString &name, const QString &sequence) const;
    /* Gives a command the keys of sequence; the command they ran before
       loses them. False for reserved keys or an unknown name. */
    Q_INVOKABLE bool set(const QString &name, const QString &sequence);
    Q_INVOKABLE void clear(const QString &name);
    /* Back to its default keys, or every command's */
    Q_INVOKABLE void reset(const QString &name);
    Q_INVOKABLE void resetAll();
    /* Reads every binding again, as after another process changed them */
    void reload();
    void retranslate();

signals:
    void groupsChanged();
    /* A binding was changed and saved */
    void changed();

private:
    int row(const QString &name) const;
    /* Writes a binding's keys when they are new; true when it did */
    bool write(int row, const QString &sequence);

    QList<GroupTitle> groupList;
    QList<KeyBinding> table;
    QStringList       current;
};

#endif
