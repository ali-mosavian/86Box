/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          RomSet, the ROM set as the Qt Quick UI shows it: whether it is
 *          there, and how far getting it is. UserRomSet implements it; the
 *          first run and the ROM set banner show it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_ROMSET_HPP
#define QT_QUICK_ROMSET_HPP

#include <QObject>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

/* The ROM set every emulated machine needs: whether it is there, and the
   ways to get it. The windows only know this interface: the app implements
   the ways on the computer's ROM folder, the tests on a fake. It keeps what
   it says; an implementation tells it what happened. */
class RomSet : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("The app gives the window its ROM set")

    Q_PROPERTY(State state READ state NOTIFY stateChanged)
    /* How far getting it or putting it in place is, from 0 to 1, or -1 when
       that is not known */
    Q_PROPERTY(qreal progress READ progress NOTIFY progressChanged)
    /* How many bytes of it have arrived while getting it; a double, as QML
       has no 64-bit integer */
    Q_PROPERTY(double received READ receivedBytes NOTIFY progressChanged)
    /* Why the last try failed, in words for the user */
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)

public:
    enum State {
        Missing,
        /* Downloading it */
        Getting,
        /* Unpacking or copying it into place */
        Installing,
        Ready,
        Failed,
    };
    Q_ENUM(State)

    explicit RomSet(QObject *parent = nullptr);

    State   state() const { return current; }
    qreal   progress() const { return fraction; }
    qint64  received() const { return bytes; }
    double  receivedBytes() const { return double(bytes); }
    QString error() const { return reason; }

    /* Downloads the newest ROM set and puts it in place */
    Q_INVOKABLE virtual void get() = 0;
    /* Puts in place the ROM set in a folder the user picked */
    Q_INVOKABLE virtual void useFolder(const QUrl &folder) = 0;

signals:
    void stateChanged();
    void progressChanged();

protected:
    /* Moves to a state, with no progress known yet; error only for Failed */
    void setState(State state, const QString &error = {});
    void setProgress(qreal progress, qint64 received = 0);

private:
    State   current  = Missing;
    qreal   fraction = -1;
    qint64  bytes    = 0;
    QString reason;
};

#endif
