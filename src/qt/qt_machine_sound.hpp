/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MachineSound, the running machine's sound for the sound panel
 *          and the MIDI display: mute, the master volume, each source's
 *          gain, the MIDI output and the synth's screen.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_SOUND_HPP
#define QT_MACHINE_SOUND_HPP

#include "qt_quick_sound.hpp"

class Machine;

class MachineSound : public Sound {
    Q_OBJECT

public:
    explicit MachineSound(QObject *parent = nullptr);

    /* Reads everything again from the emulator */
    void refresh();
    /* Reads the synth's screen; cheap when it has not changed */
    void refreshDisplay();
    /* The machine window's mute and volume are the emulator's too: a
       change on either side has the other read them again */
    void follow(Machine *machine);

    void setMuted(bool muted) override;
    void setVolume(int gain) override;
    void setMidiDevice(int device) override;
    void setDisplayShown(bool shown) override;
    void setGain(int source, int gain) override;
    void restartMidi() override;
    void sendMidi(int command) override;

private:
    /* An output: the device and, for System MIDI, the host's port */
    struct Output {
        int id;
        int port;
    };

    void switchMidi(const Output &output);
    /* Whether the output in use can restart and is open to send to */
    void refreshMidiAbilities();

    QList<Output> outputs;
    quint32    displaySerial = 0;
};

#endif
