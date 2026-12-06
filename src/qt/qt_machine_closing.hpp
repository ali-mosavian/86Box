/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          EmulatorCloseFlow, how the running machine's Qt Quick window
 *          closes: what it asks first, what it does to the machine, and
 *          the questions before a restart or turning it off, over the
 *          emulator's run control and settings.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_CLOSING_HPP
#define QT_MACHINE_CLOSING_HPP

#include "qt_machine_input.hpp"
#include "qt_quick_closeflow.hpp"

class EmulatorCloseFlow final : public CloseFlow {
    Q_OBJECT

public:
    EmulatorCloseFlow(EmulatorInput *input, QObject *parent = nullptr);

    Action action() const override;
    bool   confirmRestart() const override;
    void   setConfirmRestart(bool ask) override;
    bool   confirmTurnOff() const override;
    void   setConfirmTurnOff(bool ask) override;
    bool   confirmShutDown() const override;
    Step   step() const override;
    void   close(Action action, bool remember) override;

    /* Whether the library runs the machine, so it can carry on without its
       window */
    void setSupervised(bool supervised);
    /* The window goes; the machine is taken care of, as when it turned
       itself off */
    void leave();

signals:
    /* The machine is shutting down: its windows should note their places
       now */
    void shuttingDown();

private:
    void store(Action action);
    /* Restart and Turn off now share the app's question setting */
    void setConfirmReset(bool ask);

    EmulatorInput *input;
    bool           supervised = false;
};

#endif
