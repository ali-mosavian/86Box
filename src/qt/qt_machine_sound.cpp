/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MachineSound, the running machine's sound for the sound panel
 *          and the MIDI display, over the emulator's sound and MIDI.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_sound.hpp"

extern "C" {
#include <86box/86box.h>
#include <86box/ini.h>
#include <86box/config.h>
#include <86box/device.h>
#include <86box/midi.h>
#include <86box/midi_lcd.h>
#include <86box/plat.h>
#include <86box/runctl.h>
#include <86box/sound.h>
}

namespace {

QString
synthName(int type)
{
    switch (type) {
        case MIDI_LCD_MT32:
            return QStringLiteral("MT-32");
        case MIDI_LCD_SC55:
            return QStringLiteral("SC-55");
        default:
            return {};
    }
}

} // namespace

MachineSound::MachineSound(QObject *parent)
    : Sound(parent)
{
    Sound::setDisplayShown(config_get_int("MIDI LCD", "visible", 0) != 0);
    refresh();
}

void
MachineSound::refresh()
{
    Sound::setMuted(sound_muted != 0);
    Sound::setVolume(sound_gain);

    QVariantList sources;
    for (int i = 0; i < sound_source_get_count(); i++)
        sources.append(QVariantMap {
            { QStringLiteral("name"), QString::fromUtf8(sound_source_get_label(i)) },
            { QStringLiteral("gain"), sound_source_get_gain(i)                     }
        });
    for (int i = 0; i < sound_stream_extra_count(); i++)
        sources.append(QVariantMap {
            { QStringLiteral("name"), QString::fromUtf8(sound_stream_extra_label(i)) },
            { QStringLiteral("gain"), sound_stream_extra_get_gain(i)                 }
        });
    setSources(sources);

    /* The outputs that can be used now, without None */
    QStringList names;
    midiIds.clear();
    for (int id = 1; midi_out_device_get_internal_name(id)[0] != '\0'; id++) {
        const device_t *device = midi_out_device_getdevice(id);
        if (!device || !midi_out_device_available(id))
            continue;
        midiIds.append(id);
        names.append(QString::fromUtf8(device->name));
    }
    setMidiDevices(names);
    Sound::setMidiDevice(midiIds.indexOf(midi_output_device_current));
    refreshDisplay();
}

void
MachineSound::refreshDisplay()
{
    midi_lcd_t lcd {};
    midi_lcd_get(&lcd);
    setDisplay(synthName(lcd.type));
    if (lcd.serial == displaySerial)
        return;

    displaySerial = lcd.serial;
    setDisplayText(QString::fromLatin1(lcd.text, int(qstrnlen(lcd.text, sizeof(lcd.text)))));
}

void
MachineSound::setMuted(bool muted)
{
    sound_muted = muted ? 1 : 0;
    config_save();
    Sound::setMuted(muted);
}

void
MachineSound::setVolume(int gain)
{
    sound_gain = qBound(minGain(), gain, maxGain());
    config_save();
    Sound::setVolume(sound_gain);
}

void
MachineSound::setGain(int source, int gain)
{
    gain              = qBound(minGain(), gain, maxGain());
    const int sources = sound_source_get_count();
    if (source < sources)
        sound_source_set_gain(source, gain);
    else
        sound_stream_extra_set_gain(source - sources, gain);
    sound_source_save_gains();
    config_save();
    Sound::setGain(source, gain);
}

void
MachineSound::switchMidi(int device)
{
    const bool changed = device != midi_output_device_current;
    runctl_pause_wait(RUN_PAUSE_SYNC);
    midi_output_device_current = device;
    midi_config_changed();
    if (changed)
        config_save();
    runctl_resume(RUN_PAUSE_SYNC);
}

void
MachineSound::setMidiDevice(int device)
{
    if ((device < 0) || (device >= midiIds.size()) || (device == midiDevice()))
        return;

    switchMidi(midiIds[device]);
    Sound::setMidiDevice(device);
    refreshDisplay();
}

void
MachineSound::restartMidi()
{
    switchMidi(midi_output_device_current);
    emit midiRestarted();
}

void
MachineSound::sendMidi(int command)
{
    static const int commands[] = { MIDI_CMD_GM_ON, MIDI_CMD_GS_RESET, MIDI_CMD_XG_ON, MIDI_CMD_MT32_RESET,
                                    MIDI_CMD_ALL_NOTES_OFF };
    if ((command < 0) || (command >= int(std::size(commands))) || !midi_out_device_is_open())
        return;

    runctl_pause_wait(RUN_PAUSE_SYNC);
    midi_out_send_command(commands[command]);
    runctl_resume(RUN_PAUSE_SYNC);
    emit midiSent(command);
}

void
MachineSound::setDisplayShown(bool shown)
{
    config_set_int("MIDI LCD", "visible", shown ? 1 : 0);
    Sound::setDisplayShown(shown);
}
