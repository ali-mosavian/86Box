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
#include "qt_quick_machine.hpp"

#include <QImage>

#include <cstring>

extern "C" {
#include <86box/86box.h>
#include <86box/ini.h>
#include <86box/config.h>
#include <86box/device.h>
#include <86box/midi.h>
#include <86box/midi_lcd.h>
#ifdef USE_RTMIDI
#    include <86box/midi_rtmidi.h>
#endif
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
    setSources(sources);

    /* The outputs that can be used now, None first; System MIDI once for
       each of the host's ports, as the settings list them. A configured
       output that cannot be used shows as None, as in the old menu. */
    QStringList names { tr("None") };
    int         current = 0;
    outputs.clear();
    outputs.append(Output { 0, -1 });
    for (int id = 1; midi_out_device_get_internal_name(id)[0] != '\0'; id++) {
        const device_t *device = midi_out_device_getdevice(id);
        if (!device || !midi_out_device_available(id))
            continue;
        const QString name = QString::fromUtf8(device->name);
#ifdef USE_RTMIDI
        if (!strcmp(midi_out_device_get_internal_name(id), SYSTEM_MIDI_INTERNAL_NAME)) {
            const int ports = rtmidi_out_get_num_devs();
            int       port  = config_get_int(SYSTEM_MIDI_NAME, "midi", 0);
            if ((port < 0) || (port >= ports))
                port = 0;
            for (int i = 0; i < ports; i++) {
                char host[512] = { 0 };
                rtmidi_out_get_dev_name(i, host);
                if ((id == midi_output_device_current) && (i == port))
                    current = int(outputs.size());
                outputs.append({ id, i });
                names.append(tr("%1: %2").arg(name, QString::fromUtf8(host).simplified()));
            }
            continue;
        }
#endif
        if (id == midi_output_device_current)
            current = int(outputs.size());
        outputs.append({ id, -1 });
        names.append(name);
    }
    setMidiDevices(names);
    Sound::setMidiDevice(current);
    refreshMidiAbilities();
    refreshDisplay();
}

void
MachineSound::refreshMidiAbilities()
{
    /* System MIDI only reopens the host's port: a module on the other end
       does not restart */
    const int device = midiDevice();
    setCanRestartMidi((device > 0) && (device < outputs.size()) && (outputs[device].port < 0));
    setCanSendMidi(midi_out_device_is_open() != 0);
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

    /* The synth's screen, drawn as the machine draws it */
    QImage image;
    if (lcd.type == MIDI_LCD_SC55) {
        image = QImage(MIDI_LCD_SC55_WIDTH, MIDI_LCD_SC55_HEIGHT, QImage::Format_RGB32);
        midi_lcd_sc55_render(reinterpret_cast<uint32_t *>(image.bits()), int(image.bytesPerLine() / 4), &lcd);
    } else if (lcd.type == MIDI_LCD_MT32) {
        image            = QImage(MIDI_LCD_MT32_WIDTH, MIDI_LCD_MT32_HEIGHT, QImage::Format_RGB32);
        auto     *bits   = reinterpret_cast<uint32_t *>(image.bits());
        const int stride = int(image.bytesPerLine() / 4);
        midi_lcd_mt32_render_glass(bits, stride, 1);
        midi_lcd_mt32_render_text(bits, stride, lcd.text);
    }
    setDisplayImage(image);
}

void
MachineSound::follow(Machine *machine)
{
    connect(machine, &Machine::soundChanged, this, [this] {
        Sound::setMuted(sound_muted != 0);
        Sound::setVolume(sound_gain);
    });
    connect(this, &Sound::mutedChanged, machine, &Machine::soundChanged);
    connect(this, &Sound::volumeChanged, machine, &Machine::soundChanged);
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
    gain = qBound(minGain(), gain, maxGain());
    sound_source_set_gain(source, gain);
    sound_source_save_gains();
    config_save();
    Sound::setGain(source, gain);
}

void
MachineSound::switchMidi(const Output &output)
{
    bool changed = output.id != midi_output_device_current;
    if (output.port >= 0)
        changed |= output.port != config_get_int(SYSTEM_MIDI_NAME, "midi", 0);
    runctl_pause_wait(RUN_PAUSE_SYNC);
    midi_output_device_current = output.id;
    if (output.port >= 0)
        config_set_int(SYSTEM_MIDI_NAME, "midi", output.port);
    midi_config_changed();
    if (changed)
        config_save();
    runctl_resume(RUN_PAUSE_SYNC);
}

void
MachineSound::setMidiDevice(int device)
{
    if ((device < 0) || (device >= outputs.size()) || (device == midiDevice()))
        return;

    switchMidi(outputs[device]);
    Sound::setMidiDevice(device);
    refreshMidiAbilities();
    refreshDisplay();
}

void
MachineSound::restartMidi()
{
    switchMidi(outputs.value(midiDevice(), Output { midi_output_device_current, -1 }));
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
