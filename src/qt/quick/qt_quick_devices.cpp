/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Devices, the running machine's drives, ports, lights and
 *          readouts as the device strip shows them, and the list model
 *          that holds its rows. MachineDevices implements it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_devices.hpp"

#include <QAbstractListModel>
#include <QFileInfo>
#include <QMetaEnum>
#include <QRegularExpression>

#include <algorithm>

/* The rows of a Devices, as maps keyed by the roles' names. A missing role
   reads as its empty value, so QML delegates always get the type they
   expect. */
class DeviceRows final : public QAbstractListModel {
public:
    using QAbstractListModel::QAbstractListModel;

    int rowCount(const QModelIndex &parent = {}) const override
    {
        return parent.isValid() ? 0 : int(rows.size());
    }

    QVariant data(const QModelIndex &index, int role) const override
    {
        if (!index.isValid() || (index.row() >= rows.size()))
            return {};

        return valueOf(rows.at(index.row()), role);
    }

    QHash<int, QByteArray> roleNames() const override { return Devices::roleNames(); }

    static QVariant valueOf(const QVariantMap &row, int role)
    {
        const QString name = QString::fromLatin1(Devices::roleNames().value(role));
        if (const auto it = row.constFind(name); it != row.constEnd())
            return it.value();

        switch (role) {
            case Devices::Place:
            case Devices::Light:
            case Devices::Mark:
            case Devices::Opens:
                return 0;
            case Devices::Lit:
                return false;
            case Devices::Menu:
            case Devices::Accepts:
            case Devices::Dumps:
                return QVariantList();
            case Devices::DiskSet:
                return QVariantMap();
            default:
                return QString();
        }
    }

    QVariantMap full(int index) const
    {
        QVariantMap result;
        if ((index < 0) || (index >= rows.size()))
            return result;

        const auto names = Devices::roleNames();
        for (auto it = names.constBegin(); it != names.constEnd(); ++it)
            result.insert(QString::fromLatin1(it.value()), valueOf(rows.at(index), it.key()));
        return result;
    }

    /* Rows with the same ids in the same order change in place */
    void set(const QList<QVariantMap> &next)
    {
        bool same = next.size() == rows.size();
        for (int i = 0; same && (i < next.size()); i++)
            same = next.at(i).value(QStringLiteral("id")) == rows.at(i).value(QStringLiteral("id"));

        if (!same) {
            beginResetModel();
            rows = next;
            endResetModel();
            return;
        }

        for (int i = 0; i < next.size(); i++)
            change(i, next.at(i), true);
    }

    /* Sets some roles of a row; whole replaces the row */
    void change(int index, const QVariantMap &values, bool whole = false)
    {
        if ((index < 0) || (index >= rows.size()))
            return;

        QVariantMap row = whole ? values : rows.at(index);
        if (!whole) {
            for (auto it = values.constBegin(); it != values.constEnd(); ++it)
                row.insert(it.key(), it.value());
        }

        QList<int> changed;
        const auto names = Devices::roleNames();
        for (auto it = names.constBegin(); it != names.constEnd(); ++it) {
            if (valueOf(row, it.key()) != valueOf(rows.at(index), it.key()))
                changed.append(it.key());
        }
        if (changed.isEmpty())
            return;

        rows[index] = row;
        emit dataChanged(this->index(index), this->index(index), changed);
    }

    QList<QVariantMap> rows;
};

namespace {

/* The patterns, such as "*.img", that a file's name matches, in any case */
QStringList
matching(const QVariantList &patterns, const QString &name)
{
    QStringList found;
    for (const QVariant &pattern : patterns) {
        const QRegularExpression match(QRegularExpression::wildcardToRegularExpression(pattern.toString()),
                                       QRegularExpression::CaseInsensitiveOption);
        if (match.match(name).hasMatch())
            found.append(pattern.toString());
    }
    return found;
}

/* Each role's QML name is its enum name, starting in lower case */
QHash<int, QByteArray>
namesOfRoles()
{
    QHash<int, QByteArray> result;
    const QMetaEnum        roles = QMetaEnum::fromType<Devices::Role>();
    for (int i = 0; i < roles.keyCount(); i++) {
        QByteArray name = roles.key(i);
        name[0]         = char(QChar::toLower(uchar(name[0])));
        result.insert(roles.value(i), name);
    }
    return result;
}

}

QHash<int, QByteArray>
Devices::roleNames()
{
    static const QHash<int, QByteArray> names = namesOfRoles();
    return names;
}

Devices::Devices(QObject *parent)
    : QObject(parent)
    , list(new DeviceRows(this))
{
    connect(list, &QAbstractItemModel::modelReset, this, &Devices::countChanged);
}

Devices::~Devices() = default;

QAbstractItemModel *
Devices::rows() const
{
    return list;
}

int
Devices::count() const
{
    return list->rowCount();
}

void
Devices::setWatching(bool watching)
{
    if (watching == watched)
        return;

    watched = watching;
    watchingSet(watching);
    emit watchingChanged();
}

void
Devices::watchingSet(bool)
{
}

void
Devices::setSound(Sound *sound)
{
    if (sound == mixer)
        return;

    mixer = sound;
    emit soundChanged();
}

QVariantMap
Devices::row(int index) const
{
    return list->full(index);
}

int
Devices::find(const QString &id) const
{
    for (int i = 0; i < list->rows.size(); i++) {
        if (list->rows.at(i).value(QStringLiteral("id")).toString() == id)
            return i;
    }
    return -1;
}

bool
Devices::accepts(int row, const QUrl &file) const
{
    if ((row < 0) || (row >= list->rows.size()))
        return false;

    const QString name = QFileInfo(pathOf(file)).fileName();
    if (name.isEmpty())
        return false;

    return !matching(DeviceRows::valueOf(list->rows.at(row), Accepts).toList(), name).isEmpty();
}

int
Devices::driveFor(const QUrl &file) const
{
    const QString name = QFileInfo(pathOf(file)).fileName();
    if (name.isEmpty())
        return -1;

    /* Its own image counts most, then being empty */
    int found = -1;
    int best  = 0;
    for (int row = 0; row < list->rows.size(); row++) {
        const QVariantMap &each  = list->rows.at(row);
        const QStringList  takes = matching(DeviceRows::valueOf(each, Accepts).toList(), name);
        if (takes.isEmpty())
            continue;
        const QVariantList dumps = DeviceRows::valueOf(each, Dumps).toList();
        const bool         own   = std::any_of(takes.begin(), takes.end(), [&dumps](const QString &pattern) { return !dumps.contains(pattern); });
        const bool         empty = DeviceRows::valueOf(each, Light).toInt() == Empty;
        const int          score = 1 + (own ? 2 : 0) + (empty ? 1 : 0);
        if (score > best) {
            found = row;
            best  = score;
        }
    }
    return found;
}

QString
Devices::pathOf(const QVariant &file)
{
    if (file.metaType() == QMetaType::fromType<QUrl>()) {
        const QUrl url = file.toUrl();
        return url.isLocalFile() ? url.toLocalFile() : url.toString();
    }

    const QString text = file.toString();
    if (text.startsWith(QStringLiteral("file:")))
        return QUrl(text).toLocalFile();
    return text;
}

void
Devices::setRows(const QVariantList &rows)
{
    QList<QVariantMap> maps;
    maps.reserve(rows.size());
    for (const QVariant &row : rows)
        maps.append(row.toMap());
    list->set(maps);
}

void
Devices::updateRow(int row, const QVariantMap &values)
{
    list->change(row, values);
}

void
Devices::setStart(int row, const QString &filled)
{
    /* Nothing to start from, then something in a drive: once, by itself */
    const bool    restart = (start >= 0) && (row < 0) && !filled.isEmpty();
    const QString from    = restart ? filled : ((filled == restarted) ? restarted : QString());
    if ((row == start) && (from == restarted))
        return;

    start     = row;
    restarted = from;
    emit startChanged();
    if (restart)
        emit restartWanted();
}

void
Devices::setStatusText(const QString &text)
{
    if (text == status)
        return;

    status = text;
    emit statusTextChanged();
}

void
Devices::setMaking(bool making, qreal progress, const QString &text)
{
    if ((making == busy) && qFuzzyCompare(progress + 2, fraction + 2) && (text == progressText))
        return;

    busy         = making;
    fraction     = progress;
    progressText = text;
    emit makingChanged();
}
