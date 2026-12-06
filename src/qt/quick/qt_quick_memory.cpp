/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The memory viewer's model: pages of a machine's memory read
 *          through GuestMemory, the changes between reads, the selection,
 *          and a search through the mapped memory a step at a time, so the
 *          window keeps answering while it runs.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_memory.hpp"

#include <QClipboard>
#include <QFile>
#include <QGuiApplication>
#include <QRegularExpression>

#include <algorithm>
#include <cstring>

namespace {

/* Bytes a search step reads before it lets the window answer again */
constexpr quint64 searchBudget = 4 * 1024 * 1024;
/* Bytes read at once by a search or a save */
constexpr quint32 chunk = 64 * 1024;
/* The most bytes a selection holds */
constexpr qint64 selectionLimit = 1024 * 1024;

QString
hexOf(quint8 byte, quint8 kind)
{
    if (GuestMemory::readable(kind))
        return QStringLiteral("%1").arg(byte, 2, 16, QLatin1Char('0')).toUpper();
    return kind == GuestMemory::Unmapped ? QStringLiteral("--") : QStringLiteral("??");
}

bool
printable(quint8 byte)
{
    return (byte >= 0x20) && (byte < 0x7f);
}

}

MemoryView::MemoryView(QObject *parent)
    : QAbstractListModel(parent)
{
    connect(&timer, &QTimer::timeout, this, &MemoryView::refresh);
}

int
MemoryView::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int((bytes.size() + bytesPerRow - 1) / bytesPerRow);
}

QVariant
MemoryView::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || (index.row() >= rowCount()))
        return {};

    const int    first      = index.row() * bytesPerRow;
    const qint64 rowAddress = pageAddress + first;
    switch (role) {
        case AddressRole:
            return rowAddress;
        case AddressTextRole:
            return textOf(rowAddress);
        case HexRole:
            {
                QStringList hex;
                for (int i = first; i < first + bytesPerRow; i++)
                    hex << ((i < bytes.size()) ? hexOf(quint8(bytes[i]), quint8(classes[i])) : QString());
                return hex;
            }
        case TextRole:
            {
                QString text;
                for (int i = first; (i < first + bytesPerRow) && (i < bytes.size()); i++) {
                    const auto byte = quint8(bytes[i]);
                    text += (GuestMemory::readable(quint8(classes[i])) && printable(byte)) ? QChar(byte) : QLatin1Char('.');
                }
                return text;
            }
        case ChangedRole:
            return rowMask(rowAddress, changed);
        case MatchedRole:
            return matchMask(rowAddress);
        case SelectedRole:
            {
                int mask = 0;
                for (int i = 0; i < bytesPerRow; i++) {
                    const qint64 at = rowAddress + i;
                    if ((at >= selStart) && (at < selStart + selLength))
                        mask |= 1 << i;
                }
                return mask;
            }
        default:
            return {};
    }
}

QHash<int, QByteArray>
MemoryView::roleNames() const
{
    return {
        { AddressRole,     "address"     },
        { AddressTextRole, "addressText" },
        { HexRole,         "hex"         },
        { TextRole,        "text"        },
        { ChangedRole,     "changed"     },
        { MatchedRole,     "matched"     },
        { SelectedRole,    "selected"    },
    };
}

void
MemoryView::setMemory(GuestMemory *memory)
{
    if (guest == memory)
        return;
    if (guest)
        guest->disconnect(this);
    guest = memory;
    if (guest)
        connect(guest, &GuestMemory::runningChanged, this, &MemoryView::restartTimer);
    forgetMatches();
    emit memoryChanged();
    restartTimer();
    refresh();
}

void
MemoryView::setSpace(int space)
{
    if ((space == currentSpace) || ((space != GuestMemory::Physical) && (space != GuestMemory::Linear)))
        return;
    currentSpace = space;
    forgetMatches();
    emit spaceChanged();
    refresh();
}

void
MemoryView::setRows(int rows)
{
    rows = std::max(rows, 1);
    if (rows == pageRows)
        return;
    pageRows = rows;
    emit rowsChanged();
    /* The last page ends at the top of memory */
    setTop(top);
    refresh();
}

void
MemoryView::setLive(bool live)
{
    if (live == isLive)
        return;
    isLive = live;
    emit liveChanged();
    restartTimer();
}

void
MemoryView::setRate(int rate)
{
    rate = std::clamp(rate, 1, 50);
    if (rate == perSecond)
        return;
    perSecond = rate;
    emit rateChanged();
    restartTimer();
}

void
MemoryView::restartTimer()
{
    if (isLive && guest && guest->running())
        timer.start(1000 / perSecond);
    else
        timer.stop();
}

void
MemoryView::setTop(qint64 address)
{
    const qint64 last = std::max<qint64>(0, qint64(addressSpace) - qint64(pageRows) * bytesPerRow);
    address           = std::clamp<qint64>(address, 0, last) & ~qint64(bytesPerRow - 1);
    if (address == top)
        return;
    top = address;
    emit addressChanged();
}

void
MemoryView::refresh()
{
    if (!guest) {
        beginResetModel();
        bytes.clear();
        classes.clear();
        changed.clear();
        pageAddress = -1;
        endResetModel();
        return;
    }

    const auto length = quint32(std::min<quint64>(quint64(pageRows) * bytesPerRow, addressSpace - quint64(top)));
    QByteArray newBytes(int(length), char(0xff));
    QByteArray newClasses(int(length), static_cast<char>(GuestMemory::Unmapped));
    const bool read = guest->read(GuestMemory::Space(currentSpace), quint32(top), length, reinterpret_cast<quint8 *>(newBytes.data()),
                                  reinterpret_cast<quint8 *>(newClasses.data()));
    if (read == wasBusy) {
        wasBusy = !read;
        emit busyChanged();
    }
    /* Keeps the page as it was read last */
    if (!read)
        return;

    /* A byte changed when the last read of its address saw another value */
    QByteArray newChanged(int(length), 0);
    for (quint32 i = 0; (pageAddress >= 0) && (i < length); i++) {
        const qint64 before = top + i - pageAddress;
        if ((before >= 0) && (before < bytes.size()) && GuestMemory::readable(quint8(classes[before]))
            && GuestMemory::readable(quint8(newClasses[i])) && (bytes[before] != newBytes[i]))
            newChanged[i] = 1;
    }

    const bool sameRows = (int(length) == bytes.size());
    if (!sameRows)
        beginResetModel();
    pageAddress = top;
    bytes       = newBytes;
    classes     = newClasses;
    changed     = newChanged;
    if (sameRows)
        pageChanged();
    else
        endResetModel();
    emit selectionInfoChanged();
}

/* Every row may show something new */
void
MemoryView::pageChanged()
{
    if (rowCount() > 0)
        emit dataChanged(index(0), index(rowCount() - 1));
}

int
MemoryView::rowMask(qint64 rowAddress, const QByteArray &flags) const
{
    int mask = 0;
    for (int i = 0; i < bytesPerRow; i++) {
        const qint64 at = rowAddress + i - pageAddress;
        if ((at >= 0) && (at < flags.size()) && flags[at])
            mask |= 1 << i;
    }
    return mask;
}

int
MemoryView::matchMask(qint64 rowAddress) const
{
    const qint64 length = searchedFor.size();
    if (matches.isEmpty() || (length == 0))
        return 0;

    int mask = 0;
    /* The first match that may reach into the row */
    auto it = std::lower_bound(matches.cbegin(), matches.cend(), std::max<qint64>(0, rowAddress - length + 1),
                               [](quint32 match, qint64 address) { return qint64(match) < address; });
    for (; (it != matches.cend()) && (qint64(*it) < rowAddress + bytesPerRow); ++it) {
        for (qint64 at = std::max<qint64>(*it, rowAddress); (at < qint64(*it) + length) && (at < rowAddress + bytesPerRow); at++)
            mask |= 1 << (at - rowAddress);
    }
    return mask;
}

qint64
MemoryView::toAddress(const QString &text)
{
    QString written = text.trimmed();
    bool    ok      = false;

    static const QRegularExpression segmented(QStringLiteral("^([0-9a-fA-F]{1,4}):([0-9a-fA-F]{1,4})$"));
    if (const auto match = segmented.match(written); match.hasMatch())
        return (qint64(match.captured(1).toUInt(&ok, 16)) << 4) + match.captured(2).toUInt(&ok, 16);

    if (written.endsWith(QLatin1Char('h'), Qt::CaseInsensitive))
        written.chop(1);
    else if (written.startsWith(QStringLiteral("0x"), Qt::CaseInsensitive))
        written.remove(0, 2);
    if (written.isEmpty() || (written.size() > 8))
        return -1;

    const qint64 address = written.toLongLong(&ok, 16);
    return (ok && (address >= 0)) ? address : -1;
}

QString
MemoryView::textOf(qint64 address)
{
    return QStringLiteral("%1").arg(address, 8, 16, QLatin1Char('0')).toUpper();
}

bool
MemoryView::goTo(const QString &text)
{
    const qint64 address = toAddress(text);
    if (address < 0)
        return false;
    setTop(address);
    refresh();
    setSelection(address, 1);
    anchor = address;
    return true;
}

void
MemoryView::scrollBy(int rows)
{
    const qint64 before = top;
    setTop(top + qint64(rows) * bytesPerRow);
    if (top != before)
        refresh();
}

/* Moves the page so the bytes show, if they don't: by as little as it can,
   or with rows of context above them */
void
MemoryView::show(qint64 address, qint64 length, int context)
{
    const qint64 pageEnd = top + qint64(pageRows) * bytesPerRow;
    if ((address >= top) && (address + length <= pageEnd))
        return;
    context = std::min(context, pageRows / 3);
    if (context > 0)
        setTop(address - qint64(context) * bytesPerRow);
    else if (address < top)
        setTop(address);
    else if ((length <= qint64(pageRows) * bytesPerRow) && (address >= top))
        setTop(address + length - qint64(pageRows) * bytesPerRow + bytesPerRow - 1);
    else
        setTop(address);
    refresh();
}

void
MemoryView::setSelection(qint64 start, qint64 length)
{
    start  = std::clamp<qint64>(start, 0, qint64(addressSpace) - 1);
    length = std::clamp<qint64>(length, 1, std::min<qint64>(selectionLimit, qint64(addressSpace) - start));
    if ((start == selStart) && (length == selLength))
        return;
    selStart  = start;
    selLength = int(length);
    emit selectionChanged();
    emit selectionInfoChanged();
    pageChanged();
}

void
MemoryView::select(qint64 address, bool extend)
{
    address = std::clamp<qint64>(address, 0, qint64(addressSpace) - 1);
    if (!extend)
        anchor = address;
    const qint64 start = std::min(anchor, address);
    setSelection(start, std::max(anchor, address) - start + 1);
    show(address, 1);
}

void
MemoryView::moveSelection(int bytes, bool extend)
{
    /* The end that moves is the one away from where it started */
    const qint64 end = (selStart == anchor) ? selStart + selLength - 1 : selStart;
    select((extend ? end : selStart) + bytes, extend);
}

QString
MemoryView::selectionInfo() const
{
    if (selLength > 1) {
        return tr("%1–%2 · %n byte(s)", "", selLength).arg(textOf(selStart), textOf(selStart + selLength - 1));
    }

    quint8 byte = 0xff;
    quint8 kind = GuestMemory::Unmapped;
    if ((selStart >= pageAddress) && (selStart < pageAddress + bytes.size())) {
        byte = quint8(bytes[selStart - pageAddress]);
        kind = quint8(classes[selStart - pageAddress]);
    } else if (!guest || !guest->read(GuestMemory::Space(currentSpace), quint32(selStart), 1, &byte, &kind)) {
        return textOf(selStart);
    }

    if (kind == GuestMemory::Unmapped)
        return tr("%1 · nothing there").arg(textOf(selStart));
    if (!GuestMemory::readable(kind))
        return tr("%1 · can't be read").arg(textOf(selStart));

    QString info = QStringLiteral("%1 · %2h · %3").arg(textOf(selStart), hexOf(byte, kind)).arg(byte);
    if (printable(byte))
        info += QStringLiteral(" · \"%1\"").arg(QChar(byte));
    return info;
}

void
MemoryView::setFindText(const QString &text)
{
    if (text == wanted)
        return;
    wanted = text;
    forgetMatches();
    emit findChanged();
}

void
MemoryView::setFindKind(FindKind findKind)
{
    if (findKind == kind)
        return;
    kind = findKind;
    forgetMatches();
    emit findChanged();
}

/* The bytes the find text asks for, none when it asks for none */
QByteArray
MemoryView::pattern() const
{
    if (kind == Text)
        return wanted.toLatin1();

    static const QRegularExpression space(QStringLiteral("\\s"));
    static const QRegularExpression pairs(QStringLiteral("^([0-9a-fA-F]{2})+$"));
    QString                         digits = wanted;
    digits.remove(space);
    return pairs.match(digits).hasMatch() ? QByteArray::fromHex(digits.toLatin1()) : QByteArray();
}

void
MemoryView::forgetMatches()
{
    const bool had = searched || scanning;
    searchRun++;
    scanning = false;
    searched = false;
    capped   = false;
    matches.clear();
    searchedFor.clear();
    current = -1;
    if (had) {
        emit matchesChanged();
        pageChanged();
    }
}

void
MemoryView::findNext()
{
    if (!findValid() || !guest)
        return;
    if (!searched || (searchedFor != pattern())) {
        startSearch(true);
        return;
    }
    if (!matches.isEmpty())
        goToMatch((current + 1) % int(matches.size()));
}

void
MemoryView::findPrevious()
{
    if (!findValid() || !guest)
        return;
    if (!searched || (searchedFor != pattern())) {
        startSearch(false);
        return;
    }
    if (!matches.isEmpty())
        goToMatch((current <= 0 ? int(matches.size()) : current) - 1);
}

void
MemoryView::startSearch(bool forward)
{
    forgetMatches();
    searchedFor   = pattern();
    searchRanges  = guest->ranges(GuestMemory::Space(currentSpace));
    searchRange   = 0;
    searchAt      = searchRanges.isEmpty() ? 0 : searchRanges.first().start;
    forwardWanted = forward;
    scanning      = true;
    emit matchesChanged();
    QMetaObject::invokeMethod(
        this, [this, run = searchRun] { if (run == searchRun) searchStep(); }, Qt::QueuedConnection);
}

/* Reads up to a budget of the ranges and notes the matches in it */
void
MemoryView::searchStep()
{
    const auto length = quint32(searchedFor.size());
    QByteArray data(int(chunk + length), 0);
    QByteArray kinds(int(chunk + length), 0);
    quint64    budget = searchBudget;

    while ((budget > 0) && (searchRange < searchRanges.size())) {
        const GuestMemory::Range &range = searchRanges[searchRange];
        const quint64             end   = quint64(range.start) + range.length;
        if (searchAt >= end) {
            if (++searchRange < searchRanges.size())
                searchAt = searchRanges[searchRange].start;
            continue;
        }

        /* A match may start in the chunk and end after it */
        const auto starts = quint32(std::min<quint64>(chunk, end - searchAt));
        const auto read   = quint32(std::min<quint64>(starts + length - 1, end - searchAt));
        if (!guest || !guest->read(GuestMemory::Space(currentSpace), quint32(searchAt), read, reinterpret_cast<quint8 *>(data.data()), reinterpret_cast<quint8 *>(kinds.data()))) {
            /* The machine is busy: it shows what it found so far */
            searchRange = int(searchRanges.size());
            break;
        }
        for (quint32 p = 0; (p < starts) && (p + length <= read); p++) {
            if ((data[p] != searchedFor[0]) || (std::memcmp(data.constData() + p, searchedFor.constData(), length) != 0))
                continue;
            bool readable = true;
            for (quint32 i = 0; readable && (i < length); i++)
                readable = GuestMemory::readable(quint8(kinds[p + i]));
            if (!readable)
                continue;
            if (matches.size() == matchLimit) {
                capped      = true;
                searchRange = int(searchRanges.size());
                break;
            }
            matches << quint32(searchAt + p);
        }
        searchAt += starts;
        budget -= std::min<quint64>(budget, starts);
    }

    if (searchRange < searchRanges.size()) {
        emit matchesChanged();
        QMetaObject::invokeMethod(
            this, [this, run = searchRun] { if (run == searchRun) searchStep(); }, Qt::QueuedConnection);
        return;
    }
    finishSearch();
}

/* Goes to the first match from the selection on, or the last before it */
void
MemoryView::finishSearch()
{
    scanning = false;
    searched = true;
    if (matches.isEmpty()) {
        emit matchesChanged();
        pageChanged();
        return;
    }

    int index = -1;
    if (forwardWanted) {
        const auto it = std::lower_bound(matches.cbegin(), matches.cend(), quint32(selStart));
        index         = (it == matches.cend()) ? 0 : int(it - matches.cbegin());
    } else {
        const auto it = std::lower_bound(matches.cbegin(), matches.cend(), quint32(selStart));
        index         = (it == matches.cbegin()) ? int(matches.size()) - 1 : int(it - matches.cbegin()) - 1;
    }
    goToMatch(index);
}

void
MemoryView::goToMatch(int index)
{
    current = index;
    anchor  = matches[index];
    setSelection(matches[index], searchedFor.size());
    show(matches[index], searchedFor.size(), 4);
    emit matchesChanged();
    pageChanged();
}

QString
MemoryView::selectionHex()
{
    QByteArray data(selLength, char(0xff));
    QByteArray kinds(selLength, char(GuestMemory::Unmapped));
    if (!guest
        || !guest->read(GuestMemory::Space(currentSpace), quint32(selStart), quint32(selLength), reinterpret_cast<quint8 *>(data.data()),
                        reinterpret_cast<quint8 *>(kinds.data())))
        return {};

    QStringList lines;
    for (int line = 0; line < selLength; line += bytesPerRow) {
        QStringList hex;
        for (int i = line; (i < line + bytesPerRow) && (i < selLength); i++)
            hex << hexOf(quint8(data[i]), quint8(kinds[i]));
        lines << hex.join(QLatin1Char(' '));
    }
    return lines.join(QLatin1Char('\n'));
}

void
MemoryView::copySelection()
{
    if (const QString hex = selectionHex(); !hex.isEmpty())
        QGuiApplication::clipboard()->setText(hex);
}

QString
MemoryView::saveRange(qint64 from, qint64 length, const QUrl &file)
{
    if ((from < 0) || (length < 1) || (quint64(from) + quint64(length) > addressSpace))
        return tr("The range goes past the end of memory.");
    if (!guest)
        return tr("There is no machine to read.");

    QFile out(file.isLocalFile() ? file.toLocalFile() : file.toString());
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return tr("Couldn't write to %1.").arg(out.fileName());

    QByteArray data(int(chunk), 0);
    QByteArray kinds(int(chunk), 0);
    for (qint64 done = 0; done < length;) {
        const auto n = quint32(std::min<qint64>(chunk, length - done));
        if (!guest->read(GuestMemory::Space(currentSpace), quint32(from + done), n, reinterpret_cast<quint8 *>(data.data()),
                         reinterpret_cast<quint8 *>(kinds.data()))) {
            out.remove();
            return tr("The machine was busy. Try again.");
        }
        for (quint32 i = 0; i < n; i++) {
            if (!GuestMemory::readable(quint8(kinds[i])))
                data[i] = char(0xff);
        }
        if (out.write(data.constData(), n) != qint64(n)) {
            out.remove();
            return tr("Couldn't write to %1.").arg(out.fileName());
        }
        done += n;
    }
    return {};
}
