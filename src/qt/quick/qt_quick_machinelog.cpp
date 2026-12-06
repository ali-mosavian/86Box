/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MachineLog: gathering the emulator's log lines from any thread
 *          into a list on the GUI thread.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_machinelog.hpp"

#include <QMutexLocker>

namespace {

/* Lines dropped at once when the log is full, so it is not reset per line */
constexpr int dropped = 500;

}

MachineLog::MachineLog(QObject *parent)
    : QAbstractListModel(parent)
{
}

int
MachineLog::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(shown.size());
}

QVariant
MachineLog::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= shown.size())
        return {};
    const Line &line = lines.at(shown.at(index.row()));
    switch (role) {
        case TimeRole:
            return line.time.toString(QStringLiteral("HH:mm:ss"));
        case LevelRole:
            return line.level;
        case TextRole:
        case Qt::DisplayRole:
            return line.text;
        default:
            return {};
    }
}

QHash<int, QByteArray>
MachineLog::roleNames() const
{
    return {
        { TimeRole,  "time"  },
        { LevelRole, "level" },
        { TextRole,  "text"  }
    };
}

void
MachineLog::setProblemsOnly(bool only)
{
    if (onlyProblems == only)
        return;
    onlyProblems = only;
    refilter();
    emit problemsOnlyChanged();
}

void
MachineLog::add(const QString &text, Level level)
{
    {
        QMutexLocker locked(&lock);
        pending << Pending { false, level, text };
    }
    if (!queued.exchange(true))
        QMetaObject::invokeMethod(this, &MachineLog::flush, Qt::QueuedConnection);
}

void
MachineLog::markProblem(const QString &text, Level level)
{
    {
        QMutexLocker locked(&lock);
        pending << Pending { true, level, text };
    }
    if (!queued.exchange(true))
        QMetaObject::invokeMethod(this, &MachineLog::flush, Qt::QueuedConnection);
}

QString
MachineLog::text() const
{
    QStringList all;
    for (int at : shown) {
        const Line &line = lines.at(at);
        all << line.time.toString(QStringLiteral("HH:mm:ss")) + QLatin1Char(' ') + line.text;
    }
    return all.join(QLatin1Char('\n'));
}

void
MachineLog::flush()
{
    queued = false;
    QList<Pending> taken;
    {
        QMutexLocker locked(&lock);
        taken.swap(pending);
    }

    for (const Pending &entry : taken) {
        const QString text = entry.text.trimmed();
        if (!entry.mark) {
            partial += entry.text;
            QStringList split = partial.split(QLatin1Char('\n'));
            partial           = split.takeLast();
            for (const QString &one : split)
                if (!one.trimmed().isEmpty())
                    take({ QTime::currentTime(), entry.level, one.trimmed() });
            continue;
        }

        /* A warning arrives as a log line first, maybe not yet ended */
        if (partial.trimmed() == text) {
            partial.clear();
            take({ QTime::currentTime(), entry.level, text });
            continue;
        }
        bool marked = false;
        for (qsizetype at = lines.size() - 1; at >= 0 && at >= lines.size() - 16; at--) {
            if (lines.at(at).text == text) {
                lines[at].level = entry.level;
                marked          = true;
                break;
            }
        }
        if (marked)
            refilter();
        else
            take({ QTime::currentTime(), entry.level, text });
    }
}

void
MachineLog::take(const Line &line)
{
    lines << line;
    if (lines.size() > kept + dropped) {
        lines.remove(0, dropped);
        refilter();
        return;
    }
    if (!fits(line))
        return;
    beginInsertRows({}, int(shown.size()), int(shown.size()));
    shown << int(lines.size() - 1);
    endInsertRows();
    emit countChanged();
}

void
MachineLog::refilter()
{
    beginResetModel();
    shown.clear();
    for (int at = 0; at < lines.size(); at++)
        if (fits(lines.at(at)))
            shown << at;
    endResetModel();
    emit countChanged();
}
