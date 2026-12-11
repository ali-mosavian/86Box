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
#ifndef QT_QUICK_FORMAT_HPP
#define QT_QUICK_FORMAT_HPP

#include <QDateTime>
#include <QLocale>
#include <QObject>
#include <QtQml/qqmlregistration.h>

/* Times and sizes the way people say them, in the UI's language. QML may
   pass any value as a time: anything but a date counts as unknown. */
class Format : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit Format(QObject *parent = nullptr);

    /* How long ago, in calendar days: "Yesterday", "3 weeks ago". Inside a
       sentence it starts in lower case where the language does. An unknown
       time is "Never". */
    Q_INVOKABLE static QString ago(const QVariant &when, bool inSentence = false);
    static QString             ago(const QDateTime &when, const QDateTime &now, bool inSentence);

    /* A moment inside a sentence: "today 14:02", "yesterday 21:40", "3 Nov
       21:40", or a date in an earlier year */
    Q_INVOKABLE static QString moment(const QVariant &when);
    static QString             moment(const QDateTime &when, const QDateTime &now);

    /* Whether a time is known, so a sentence can say so when it is not */
    Q_INVOKABLE static bool known(const QVariant &when) { return dateOf(when).isValid(); }

    /* A size such as "3.1 GB" */
    Q_INVOKABLE static QString bytes(qint64 bytes);

    /* How long is left in round words, such as "About a minute left";
       empty when it isn't known, as below zero */
    Q_INVOKABLE static QString timeLeft(qint64 seconds);

    /* The locale of the UI's language, which times and sizes follow; the
       system's until the app sets it */
    static QLocale locale();
    static void    setLocale(const QLocale &locale);

private:
    /* The date a value holds; invalid when it holds none */
    static QDateTime dateOf(const QVariant &value);
};

#endif
