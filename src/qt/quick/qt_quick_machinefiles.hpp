/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MachineFiles, part of the running Machine: its screenshots, its
 *          picture in the Library, and the folders and log file it keeps.
 *          The app implements it over the emulator; the tests on a fake.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_MACHINEFILES_HPP
#define QT_QUICK_MACHINEFILES_HPP

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

class MachineFiles : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("The machine gives its files")

public:
    explicit MachineFiles(QObject *parent = nullptr)
        : QObject(parent)
    {
    }

    /* Saves or copies a screenshot of a screen, by its index; raw is the
       machine's own pixels, before size, shape and effects */
    Q_INVOKABLE virtual void screenshot(bool raw, bool copy, int screen = 0) = 0;
    /* Copies a saved picture to the clipboard */
    Q_INVOKABLE virtual void copyPicture(const QString &file) = 0;
    Q_INVOKABLE virtual void openScreenshotFolder()           = 0;
    Q_INVOKABLE virtual void openPrinterFolder()              = 0;
    Q_INVOKABLE virtual void openMachineFolder()              = 0;
    Q_INVOKABLE virtual void openLogFile()                    = 0;
    Q_INVOKABLE virtual bool hasLogFile() const               = 0;

    /* Its picture in the Library, apart from its screenshots: the first
       screen as it is now, or a saved screenshot, becomes the picture and
       is kept; undo puts back the one it had before */
    Q_INVOKABLE virtual void useScreenAsPicture()              = 0;
    Q_INVOKABLE virtual void useAsPicture(const QString &file) = 0;
    Q_INVOKABLE virtual void undoPicture()                     = 0;

signals:
    /* A screenshot of a screen, by its index, was saved to file, or copied
       when file is empty */
    void screenshotTaken(const QString &file, int screen);
    /* The picture is now the screen, or the screenshot in file */
    void pictureChosen(const QString &file);
};

#endif
