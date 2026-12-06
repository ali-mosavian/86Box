/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The names this computer's system gives its own things, such as
 *          the trash, so texts call them what the user sees elsewhere. QML
 *          calls it as SystemWords; the preferences' C++ uses it too.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_SYSTEMWORDS_HPP
#define QT_QUICK_SYSTEMWORDS_HPP

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

/* The system's own names, in the UI's language */
class SystemWords : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit SystemWords(QObject *parent = nullptr);

    /* Where removed files go: the Recycle Bin on Windows, the Trash
       elsewhere */
    Q_INVOKABLE static QString trash();
};

#endif
