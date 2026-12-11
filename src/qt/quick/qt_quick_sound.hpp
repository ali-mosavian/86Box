/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Sound, the running machine's mute, mixer and MIDI as the sound
 *          panel shows them. It keeps the values; the app's subclass also
 *          applies them to the emulator. Created plain, it serves the
 *          gallery and tests.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_QUICK_SOUND_HPP
#define QT_QUICK_SOUND_HPP

#include <QImage>
#include <QObject>
#include <QStringList>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

class Sound : public QObject {
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(bool muted READ muted WRITE setMuted NOTIFY mutedChanged)
    /* The master gain, in dB */
    Q_PROPERTY(int volume READ volume WRITE setVolume NOTIFY volumeChanged)
    /* Each sound source of the machine: { name, gain }, gain in dB */
    Q_PROPERTY(QVariantList sources READ sources WRITE setSources NOTIFY sourcesChanged)
    Q_PROPERTY(int minGain READ minGain CONSTANT)
    Q_PROPERTY(int maxGain READ maxGain CONSTANT)
    /* The MIDI outputs to pick from, and the one in use; -1 when the machine
       sends no MIDI */
    Q_PROPERTY(QStringList midiDevices READ midiDevices WRITE setMidiDevices NOTIFY midiChanged)
    Q_PROPERTY(int midiDevice READ midiDevice WRITE setMidiDevice NOTIFY midiChanged)
    /* Whether the output in use can restart, which None and System MIDI
       cannot, and whether it is open to send to */
    Q_PROPERTY(bool canRestartMidi READ canRestartMidi WRITE setCanRestartMidi NOTIFY midiChanged)
    Q_PROPERTY(bool canSendMidi READ canSendMidi WRITE setCanSendMidi NOTIFY midiChanged)
    /* The synth whose screen the MIDI display shows, empty when none, and
       the screen's text */
    Q_PROPERTY(QString display READ display WRITE setDisplay NOTIFY displayChanged)
    Q_PROPERTY(QString displayText READ displayText WRITE setDisplayText NOTIFY displayChanged)
    /* The synth's screen as the machine draws it, null when it does not */
    Q_PROPERTY(QImage displayImage READ displayImage WRITE setDisplayImage NOTIFY displayChanged)
    Q_PROPERTY(bool displayShown READ displayShown WRITE setDisplayShown NOTIFY displayShownChanged)

public:
    enum MidiCommand {
        GeneralMidiOn,
        RolandGsReset,
        YamahaXgOn,
        Mt32Reset,
        AllNotesOff,
    };
    Q_ENUM(MidiCommand)

    explicit Sound(QObject *parent = nullptr);

    bool         muted() const { return isMuted; }
    int          volume() const { return master; }
    QVariantList sources() const { return list; }
    /* The emulator's gain range, in dB, for the volume and every source */
    int          minGain() const;
    int          maxGain() const;
    QStringList  midiDevices() const { return outputs; }
    int          midiDevice() const { return output; }
    bool         canRestartMidi() const { return restartable; }
    bool         canSendMidi() const { return sendable; }
    QString      display() const { return synth; }
    QString      displayText() const { return screen; }
    QImage       displayImage() const { return picture; }
    bool         displayShown() const { return shown; }

    virtual void setMuted(bool muted);
    virtual void setVolume(int gain);
    void         setSources(const QVariantList &sources);
    void         setMidiDevices(const QStringList &devices);
    virtual void setMidiDevice(int device);
    void         setCanRestartMidi(bool can);
    void         setCanSendMidi(bool can);
    void         setDisplay(const QString &synth);
    void         setDisplayText(const QString &text);
    void         setDisplayImage(const QImage &image);
    virtual void setDisplayShown(bool shown);

    /* Sets one source's gain, in dB */
    Q_INVOKABLE virtual void setGain(int source, int gain);
    /* Closes and opens the MIDI output again */
    Q_INVOKABLE virtual void restartMidi();
    Q_INVOKABLE virtual void sendMidi(int command);
    /* A gain in dB as a loudness in percent: 0 dB is 100% */
    Q_INVOKABLE static int percentOf(int gain);

signals:
    void mutedChanged();
    void volumeChanged();
    void sourcesChanged();
    void midiChanged();
    void displayChanged();
    void displayShownChanged();
    /* For a plain Sound: what was asked of the MIDI output */
    void midiRestarted();
    void midiSent(int command);

private:
    bool         isMuted = false;
    int          master  = 0;
    QVariantList list;
    QStringList  outputs;
    int          output      = -1;
    bool         restartable = true;
    bool         sendable    = true;
    QString      synth;
    QString      screen;
    QImage       picture;
    bool         shown = false;
};

#endif
