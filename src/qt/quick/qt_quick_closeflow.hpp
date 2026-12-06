/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          CloseFlow, part of the running Machine: what closing its window
 *          needs first, what it does to the machine, and whether a restart
 *          or turning it off asks first. The app implements it over the
 *          emulator; the tests on a fake.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_CLOSEFLOW_HPP
#define QT_QUICK_CLOSEFLOW_HPP

#include <QObject>
#include <QtQml/qqmlregistration.h>

class CloseFlow : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("The machine gives its closing")

    /* What closing the window does, or Ask */
    Q_PROPERTY(Action action READ action NOTIFY actionChanged)
    /* Whether to ask before a restart or turning it off */
    Q_PROPERTY(bool confirmRestart READ confirmRestart WRITE setConfirmRestart NOTIFY confirmChanged)
    Q_PROPERTY(bool confirmTurnOff READ confirmTurnOff WRITE setConfirmTurnOff NOTIFY confirmChanged)
    /* Whether to ask before closing shuts the running machine down, when
       nothing else asks */
    Q_PROPERTY(bool confirmShutDown READ confirmShutDown NOTIFY confirmChanged)

public:
    enum Action {
        Ask,
        KeepRunning,
        PauseIt,
        ShutDown,
    };
    Q_ENUM(Action)

    /* What closing the window needs first */
    enum Step {
        /* The machine holds the mouse and keys: they must be freed first */
        Refused,
        /* Ask what should happen to the machine */
        Asks,
        /* Ask whether to shut it down, as nothing can keep it running */
        Confirms,
        /* Do action at once */
        Now,
    };
    Q_ENUM(Step)

    explicit CloseFlow(QObject *parent = nullptr)
        : QObject(parent)
    {
    }

    virtual Action action() const              = 0;
    virtual bool   confirmRestart() const      = 0;
    virtual void   setConfirmRestart(bool ask) = 0;
    virtual bool   confirmTurnOff() const      = 0;
    virtual void   setConfirmTurnOff(bool ask) = 0;
    virtual bool   confirmShutDown() const     = 0;

    Q_INVOKABLE virtual Step step() const = 0;
    /* Does what closing should do to the machine; remember keeps it for
       this machine */
    Q_INVOKABLE virtual void close(Action action, bool remember) = 0;

signals:
    void actionChanged();
    void confirmChanged();
    /* The window should close now, the machine taken care of */
    void windowCloseRequested();
    /* The window should hide and the machine carry on */
    void windowHideRequested();
};

#endif
