/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The parts engine behind the Hardware page: a table of part
 *          descriptors and a draft of their values, fitted again after
 *          every change so each part only holds what the rest allows.
 *          It knows nothing of the emulator; qt_hardware_table.cpp
 *          fills it with the emulator's parts, the tests with fakes.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_HARDWARE_PARTS_HPP
#define QT_HARDWARE_PARTS_HPP

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVariant>

#include <functional>

namespace parts {

/* Every part's value, by key */
using Draft = QVariantHash;

/* One of a part's choices. Those that do not fit the draft are offered
   only after "Show all" and are never picked by the engine. */
struct Choice {
    QVariant value;
    QString  text;
    QString  detail = {};
    QString  group  = {};
    bool     fits   = true;

    QVariantMap map() const;
};
using Choices = QList<Choice>;

/* When a change reaches the running machine: at the next restart, or at
   once */
enum class Apply { Restart,
                   Live };

/* A part of the machine as one row: where it shows, how it is drawn, how
   it reads and writes the emulator, what it may hold given the rest of the
   draft. Every function is optional. */
struct Part {
    Part(const QString &key, const QString &section, const QString &kind, const QString &label = {});

    QString key;
    QString section;
    /* How the row is drawn: a field kind of qt_quick_form.hpp, or one of
       the page's own */
    QString kind;
    /* The key of the fold it sits in */
    QString fold;
    /* Parts drawn in this one's row rather than in rows of their own: a
       check part that turns it on, drawn as its label, and a part drawn
       after its control */
    QString check;
    QString inlined;

    std::function<QString(const Draft &)> label;
    std::function<QString(const Draft &)> help;

    /* The value in the emulator, and setting it there. A part with no
       read is the page's own (a heading, a count of slots) and is never
       written. */
    std::function<QVariant()>             read;
    std::function<void(const QVariant &)> write;
    /* Setting it in the running machine for a change done at once, as
       with the CPU parked and the ports reset after. Without it, write. */
    std::function<void(const QVariant &)> live;
    /* Its choices given the draft, fitting or not */
    std::function<Choices(const Draft &)> choices;
    /* The value it can hold given the draft, closest to the one wished
       for. Without it a part with choices takes the wish if it fits, else
       its default if that fits, else its first choice that fits. */
    std::function<QVariant(const Draft &, const QVariant &)> fit;
    std::function<bool(const Draft &)>                       shown;
    std::function<bool(const Draft &)>                       editable;
    /* A value in words, where the choices do not say it */
    std::function<QString(const Draft &, const QVariant &)> text;
    /* Further field keys for the row (min, max, tag, options, ...) */
    std::function<QVariantMap(const Draft &)> extras;

    /* What it holds on a new machine; a fold shows a dot while any of
       its parts holds something else */
    QVariant byDefault;
    /* What a machine not yet made holds once the part named by usualAfter
       is chosen, as a board's usual processor and memory */
    QString                               usualAfter;
    std::function<QVariant(const Draft &)> usual;
    Apply    apply = Apply::Restart;
    /* When a change reaches the running machine given the draft, for a
       part where that depends on the value; without it, apply says */
    std::function<Apply(const Draft &)> applies;
    /* Its choices are many: rows leave them out, the page asks for them
       when the list opens */
    bool lazy = false;
};

/* The table and its draft */
class Engine {
public:
    void               add(const Part &part);
    const QList<Part> &parts() const { return table; }
    const Part        *part(const QString &key) const;

    /* Draft and wishes from the emulator, then fitted */
    void         load();
    const Draft &draft() const { return values; }
    QVariant     value(const QString &key) const { return values.value(key); }
    /* What the emulator holds now */
    QVariant stored(const QString &key) const;

    /* An edit. The value is kept as the part's wish, so it comes back
       once the rest allows it again, and every part is fitted again.
       False when the part is not there or cannot be edited now; a part
       that is hidden can be set, as to fill an empty slot. */
    bool set(const QString &key, const QVariant &value);
    /* Fits every part in table order, again until nothing moves */
    void fitAll();
    /* Gives the parts that follow the one chosen their usual values, as
       wishes, then fits every part */
    void fillUsual(const QString &chosen);

    /* The parts whose draft differs from the emulator, in table order */
    QStringList differing() const;
    QStringList differing(Apply apply) const;
    /* Writes those parts' draft values to the emulator */
    void write(const QStringList &keys) const;
    /* Likewise into the running machine, for changes done at once */
    void writeLive(const QStringList &keys) const;
    /* Takes those parts back to what the emulator holds */
    void forget(const QStringList &keys);

    struct Snapshot {
        Draft values;
        Draft wishes;
    };
    Snapshot snapshot() const { return { values, wishes }; }
    void     restore(const Snapshot &snapshot);

    /* The shown parts as page rows. While running, a part that waits for
       a restart says so. */
    QList<QVariantMap> rows(bool running = false) const;
    QVariantMap        row(const Part &part, bool running = false) const;
    /* A part's choices as maps; all adds those that do not fit */
    QVariantList choices(const QString &key, bool all) const;
    /* A value of a part in words */
    QString text(const QString &key, const QVariant &value) const;
    /* A change in words: "Memory, from 16 MB to 32 MB" */
    QString change(const QString &key) const;
    QString label(const QString &key) const;

private:
    QVariant fitted(const Part &part, const QVariant &wish) const;
    bool     editable(const Part &part) const;
    Apply    applies(const Part &part) const;

    QList<Part>         table;
    QHash<QString, int> index;
    Draft               values;
    Draft               wishes;
};

/* What a change did besides its own part, as the page marks it: the parts
   the engine moved to fit, such as a processor the new board cannot take,
   each marked until it is picked by hand or another change moves it. A
   copy is what undo puts back. */
class FitMarks {
public:
    /* How a moved part is marked: its tag and tagKind, and whether its
       help says what it held before */
    struct Marking {
        QString tag;
        QString tagKind;
        bool    saysWas = true;
    };

    /* After an edit of key, from the draft before: marks the shown parts
       the engine moved and returns them in table order; the edited part's
       own mark goes */
    QStringList note(const Engine &engine, const Draft &before, const QString &edited, const Marking &marking);
    /* Puts each mark on its row */
    void apply(QList<QVariantMap> &rows) const;
    void clear() { marks.clear(); }

private:
    struct Mark {
        Marking marking;
        QString was;
    };
    QHash<QString, Mark> marks;
};

/* A value as the type of another, so edits from QML (where every number
   may be a double) compare equal to what the table holds */
QVariant like(const QVariant &value, const QVariant &model);

/* Whether two maps differ in those keys at most, as a drive whose one
   change is a setting done at once */
bool differsOnlyIn(const QVariantMap &a, const QVariantMap &b, const QStringList &keys);
}

#endif
