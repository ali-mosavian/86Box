/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Sound, the running machine's mute, mixer and MIDI as the sound
 *          panel shows them. MachineSound applies them to the emulator.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_quick_sound.hpp"

#include <QtMath>

extern "C" {
#include <86box/sound.h>
}

Sound::Sound(QObject *parent)
    : QObject(parent)
{
}

int
Sound::minGain() const
{
    return SOUND_GAIN_MIN;
}

int
Sound::maxGain() const
{
    return SOUND_GAIN_MAX;
}

void
Sound::setMuted(bool muted)
{
    if (muted == isMuted)
        return;

    isMuted = muted;
    emit mutedChanged();
}

void
Sound::setVolume(int gain)
{
    gain = qBound(minGain(), gain, maxGain());
    if (gain == master)
        return;

    master = gain;
    emit volumeChanged();
}

void
Sound::setSources(const QVariantList &sources)
{
    if (sources == list)
        return;

    list = sources;
    emit sourcesChanged();
}

void
Sound::setMidiDevices(const QStringList &devices)
{
    if (devices == outputs)
        return;

    outputs = devices;
    emit midiChanged();
}

void
Sound::setMidiDevice(int device)
{
    if (device == output)
        return;

    output = device;
    emit midiChanged();
}

void
Sound::setCanRestartMidi(bool can)
{
    if (can == restartable)
        return;

    restartable = can;
    emit midiChanged();
}

void
Sound::setCanSendMidi(bool can)
{
    if (can == sendable)
        return;

    sendable = can;
    emit midiChanged();
}

void
Sound::setDisplay(const QString &name)
{
    if (name == synth)
        return;

    synth = name;
    emit displayChanged();
}

void
Sound::setDisplayText(const QString &text)
{
    if (text == screen)
        return;

    screen = text;
    emit displayChanged();
}

void
Sound::setDisplayImage(const QImage &image)
{
    picture = image;
    emit displayChanged();
}

void
Sound::setDisplayShown(bool show)
{
    if (show == shown)
        return;

    shown = show;
    emit displayShownChanged();
}

void
Sound::setGain(int source, int gain)
{
    if ((source < 0) || (source >= list.size()))
        return;

    QVariantMap entry = list.at(source).toMap();
    gain              = qBound(minGain(), gain, maxGain());
    if (entry.value(QStringLiteral("gain")).toInt() == gain)
        return;

    entry.insert(QStringLiteral("gain"), gain);
    list[source] = entry;
    emit sourcesChanged();
}

void
Sound::restartMidi()
{
    emit midiRestarted();
}

void
Sound::sendMidi(int command)
{
    emit midiSent(command);
}

int
Sound::percentOf(int gain)
{
    return qRound(100.0 * qPow(10.0, gain / 20.0));
}
