/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The phrases one act has wherever the app offers it, such as
 *          "Change hardware…", so every menu, button and palette line says
 *          it the same way. QML calls it as Phrases; C++ calls it too.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_PHRASES_HPP
#define QT_QUICK_PHRASES_HPP

#include <QObject>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

/* One phrase per act, in the UI's language */
class Phrases : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit Phrases(QObject *parent = nullptr);

    /* Putting a disk or disc image in a drive, from a file */
    Q_INVOKABLE static QString insertImage();
    /* What a chooser for such an image lists: disc and floppy images, then
       every file */
    Q_INVOKABLE static QStringList imageFilters();
    /* Opening a machine's Hardware */
    Q_INVOKABLE static QString changeHardware();
    /* Listing every keyboard shortcut, from Help and the palette */
    Q_INVOKABLE static QString keyboardShortcuts();
    /* A command's phrase as a key's hint names it: without the dots that
       say the command asks more first */
    Q_INVOKABLE static QString asHint(const QString &phrase);
};

#endif
