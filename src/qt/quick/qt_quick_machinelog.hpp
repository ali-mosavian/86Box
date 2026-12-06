/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MachineLog, the emulator's log lines as the machine's window
 *          lists them: when, how serious, what. The app feeds it from the
 *          emulator's log from any thread; the log panel shows it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_MACHINELOG_HPP
#define QT_QUICK_MACHINELOG_HPP

#include <QAbstractListModel>
#include <QList>
#include <QMutex>
#include <QString>
#include <QTime>
#include <QtQml/qqmlregistration.h>

#include <atomic>

/* The newest lines of the log, everything or only the problems */
class MachineLog : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("The machine gives its log")

    Q_PROPERTY(bool problemsOnly READ problemsOnly WRITE setProblemsOnly NOTIFY problemsOnlyChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Level {
        Info,
        Warning,
        Error,
    };
    Q_ENUM(Level)

    enum Role {
        TimeRole = Qt::UserRole + 1,
        LevelRole,
        TextRole,
    };

    /* It keeps at most this many lines */
    static constexpr int kept = 5000;

    explicit MachineLog(QObject *parent = nullptr);

    int                    rowCount(const QModelIndex &parent = {}) const override;
    QVariant               data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    bool problemsOnly() const { return onlyProblems; }
    void setProblemsOnly(bool only);
    int  count() const { return int(shown.size()); }

    /* Adds what the emulator logged, from any thread. Text may hold several
       lines, or end in the middle of one, which the next call finishes. */
    void add(const QString &text, Level level = Info);
    /* Marks the newest line with this text as a problem, or adds it as one,
       from any thread: the emulator logs a warning before it shows it */
    void markProblem(const QString &text, Level level);

    /* The lines shown, one per line, for the clipboard */
    Q_INVOKABLE QString text() const;

signals:
    void problemsOnlyChanged();
    void countChanged();

private:
    struct Line {
        QTime   time;
        Level   level;
        QString text;
    };
    struct Pending {
        bool    mark;
        Level   level;
        QString text;
    };

    void flush();
    void take(const Line &line);
    void refilter();
    bool fits(const Line &line) const { return !onlyProblems || line.level != Info; }

    QList<Line>      lines;
    QList<int>       shown;
    bool             onlyProblems = false;
    QString          partial;
    QMutex           lock;
    QList<Pending>   pending;
    std::atomic_bool queued { false };
};

#endif
