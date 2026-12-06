/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Times and sizes in words, in the UI's language. QML calls it as
 *          Format; the Library's C++ uses it too.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_format.hpp"

#include <QLocale>

Format::Format(QObject *parent)
    : QObject(parent)
{
}

QString
Format::ago(const QVariant &when, bool inSentence)
{
    return ago(dateOf(when), QDateTime::currentDateTime(), inSentence);
}

QString
Format::ago(const QDateTime &when, const QDateTime &now, bool inSentence)
{
    if (!when.isValid())
        return inSentence ? tr("never") : tr("Never");

    const qint64 days = qMax<qint64>(0, when.toLocalTime().date().daysTo(now.toLocalTime().date()));
    const int    n    = int(days);

    if (days == 0)
        return inSentence ? tr("today") : tr("Today");
    if (days == 1)
        return inSentence ? tr("yesterday") : tr("Yesterday");
    /* Counts start with a number, the same at the start and inside a sentence */
    if (days < 7)
        return tr("%n days ago", nullptr, n);
    if (days < 14)
        return inSentence ? tr("last week") : tr("Last week");
    if (days < 30)
        return tr("%n weeks ago", nullptr, n / 7);
    if (days < 60)
        return inSentence ? tr("last month") : tr("Last month");
    if (days < 365)
        return tr("%n months ago", nullptr, n / 30);
    if (days < 730)
        return inSentence ? tr("last year") : tr("Last year");
    return tr("%n years ago", nullptr, n / 365);
}

QString
Format::moment(const QVariant &when)
{
    return moment(dateOf(when), QDateTime::currentDateTime());
}

QString
Format::moment(const QDateTime &when, const QDateTime &now)
{
    if (!when.isValid())
        return {};

    const QLocale   locale = Format::locale();
    const QDateTime local  = when.toLocalTime();
    const qint64    days   = local.date().daysTo(now.toLocalTime().date());
    const QString   time   = locale.toString(local.time(), QLocale::ShortFormat);

    if (days == 0)
        return tr("today %1").arg(time);
    if (days == 1)
        return tr("yesterday %1").arg(time);
    if (local.date().year() == now.toLocalTime().date().year())
        return tr("%1 %2").arg(locale.toString(local.date(), tr("d MMM")), time);
    return locale.toString(local.date(), QLocale::ShortFormat);
}

QDateTime
Format::dateOf(const QVariant &value)
{
    return (value.metaType() == QMetaType::fromType<QDateTime>()) ? value.toDateTime() : QDateTime();
}

QString
Format::bytes(qint64 bytes)
{
    return locale().formattedDataSize(bytes, 1, QLocale::DataSizeTraditionalFormat);
}

QString
Format::timeLeft(qint64 seconds)
{
    /* Up to each limit in seconds, its words; then whole minutes */
    static const struct {
        qint64      below;
        const char *words;
    } spans[] = {
        { 0,  nullptr                               },
        { 15, QT_TR_NOOP("A few seconds left")      },
        { 45, QT_TR_NOOP("Less than a minute left") },
        { 90, QT_TR_NOOP("About a minute left")     },
    };
    for (const auto &span : spans)
        if (seconds < span.below)
            return span.words ? tr(span.words) : QString();
    return tr("About %n minute(s) left", nullptr, int((seconds + 30) / 60));
}

namespace {

QLocale &
uiLocale()
{
    static QLocale locale = QLocale::system();
    return locale;
}

}

QLocale
Format::locale()
{
    return uiLocale();
}

void
Format::setLocale(const QLocale &locale)
{
    uiLocale() = locale;
}
