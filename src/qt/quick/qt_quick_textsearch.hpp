/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The one rule the UI finds things by what the user types.
 *          SortFilterModel and the command palette match with it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_TEXTSEARCH_HPP
#define QT_QUICK_TEXTSEARCH_HPP

#include <QObject>
#include <QVariant>
#include <QtQml/qqmlregistration.h>

/* The one rule the UI finds things by: a text matches a search when it holds
   every word of it, in any case and order. Every text matches an empty
   search. A regular expression search matches anywhere in the text, in any
   case, ^ and $ at each line; one that does not compile is read as words. */
class TextSearch : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit TextSearch(QObject *parent = nullptr);

    Q_INVOKABLE static bool matches(const QString &text, const QString &search, bool regex = false);

    /* The text of a value to search: a string as it is, the values of a
       map and the items of a list one per line */
    Q_INVOKABLE static QString textOf(const QVariant &value);
};

#endif
