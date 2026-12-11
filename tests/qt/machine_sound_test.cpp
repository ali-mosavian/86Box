/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of MachineSound, the sound panel's view of the machine,
 *          on a stand-in for the emulator's sound, MIDI and settings: a
 *          machine with a card, CD audio and floppy sounds, and an MT-32.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <gtest/gtest.h>

#include "machine_fakes.hpp"
#include "qt_machine_sound.hpp"

#include <QCoreApplication>

#include <cstring>

extern "C" {
#include <86box/86box.h>
#include <86box/ini.h>
#include <86box/config.h>
#include <86box/device.h>
#include <86box/midi.h>
#include <86box/midi_lcd.h>
#include <86box/runctl.h>
#include <86box/sound.h>
}

namespace {

/* The emulator counts the drive sounds among the sources and also lists
   them as extra streams, as snd_source.c and sound.c do */
const char *const sourceLabels[] = { "Sound Blaster 16 (FM)", "Sound Blaster 16 (digital)", "CD audio", "Floppy drive audio" };
const char *const extraLabels[]  = { "CD audio", "Floppy drive audio" };
int               gains[4]       = {};
int               saved          = 0;

const device_t mt32 = { .name = "Roland MT-32 (emulated)", .internal_name = "mt32" };
/* A device that cannot be used here, as a CLAP synth with its plugin gone */
const device_t clap = { .name = "CLAP synth", .internal_name = "clap" };

} // namespace

extern "C" {
int color_scheme               = 0;
int sound_muted                = 0;
int sound_gain                 = 0;
int midi_output_device_current = 1;

int
sound_source_get_count(void)
{
    return 4;
}

const char *
sound_source_get_label(int n)
{
    return sourceLabels[n];
}

int
sound_source_get_gain(int n)
{
    return gains[n];
}

void
sound_source_set_gain(int n, int gain)
{
    gains[n] = gain;
}

void
sound_source_save_gains(void)
{
    saved++;
}

int
sound_stream_extra_count(void)
{
    return 2;
}

const char *
sound_stream_extra_label(int n)
{
    return extraLabels[n];
}

int
sound_stream_extra_get_gain(int)
{
    return 0;
}

void
sound_stream_extra_set_gain(int, int)
{
}

const char *
midi_out_device_get_internal_name(int card)
{
    static const char *const names[] = { "none", "mt32", "clap", "" };
    return names[qMin(card, 3)];
}

const device_t *
midi_out_device_getdevice(int card)
{
    if (card == 1)
        return &mt32;
    return (card == 2) ? &clap : nullptr;
}

int
midi_out_device_available(int card)
{
    return card == 1;
}

void
midi_config_changed(void)
{
}

int
midi_out_device_is_open(void)
{
    return midi_output_device_current == 1;
}

void
midi_out_send_command(int)
{
}

void
midi_lcd_get(midi_lcd_t *lcd)
{
    memset(lcd, 0, sizeof(*lcd));
    lcd->type   = MIDI_LCD_MT32;
    lcd->serial = 1;
    strcpy(lcd->text, "Lands of Lore v1.02");
}

void
midi_lcd_mt32_render_glass(uint32_t *buf, int stride, int)
{
    for (int y = 0; y < MIDI_LCD_MT32_HEIGHT; y++)
        for (int x = 0; x < MIDI_LCD_MT32_WIDTH; x++)
            buf[y * stride + x] = 0xff1d2a12;
}

void
midi_lcd_mt32_render_text(uint32_t *buf, int, const char *)
{
    buf[0] = 0xffb7e36a;
}

void
midi_lcd_sc55_render(uint32_t *, int, const midi_lcd_t *)
{
}

void
config_save(void)
{
}

ini_t
config_get_ini(void)
{
    return nullptr;
}

ini_section_t
ini_find_section(ini_t, const char *)
{
    return nullptr;
}

ini_section_t
ini_find_or_create_section(ini_t, const char *)
{
    return nullptr;
}

int
ini_section_get_int(ini_section_t, const char *, int def)
{
    return def;
}

void
ini_section_set_int(ini_section_t, const char *, int)
{
}

void
runctl_pause_wait(run_pause_t)
{
}

void
runctl_resume(run_pause_t)
{
}
}

TEST(MachineSound, ListsEachSourceOnce)
{
    MachineSound sound;

    QStringList names;
    for (const QVariant &source : sound.sources())
        names.append(source.toMap().value(QStringLiteral("name")).toString());
    EXPECT_EQ(names, (QStringList { "Sound Blaster 16 (FM)", "Sound Blaster 16 (digital)", "CD audio", "Floppy drive audio" }));
}

TEST(MachineSound, SetsAndSavesASourcesGain)
{
    MachineSound sound;
    const int    before = saved;

    sound.setGain(3, -6);

    EXPECT_EQ(gains[3], -6);
    EXPECT_EQ(saved, before + 1);
    EXPECT_EQ(sound.sources().at(3).toMap().value(QStringLiteral("gain")).toInt(), -6);
}

TEST(MachineSound, KeepsTheWindowsMuteAndVolume)
{
    MachineSound sound;
    FakeMachine  machine;
    int          heard = 0;
    sound.follow(&machine);
    QObject::connect(&machine, &Machine::soundChanged, [&heard] { heard++; });

    // The window's mute key and its volume change the emulator's
    sound_muted = 1;
    sound_gain  = -6;
    emit machine.soundChanged();
    EXPECT_TRUE(sound.muted());
    EXPECT_EQ(sound.volume(), -6);

    // The panel's, which the window hears
    heard = 0;
    sound.setMuted(false);
    EXPECT_EQ(heard, 1);
    sound.setVolume(-9);
    EXPECT_EQ(heard, 2);
    EXPECT_EQ(sound_gain, -9);

    sound_gain = 0;
}

/* None first, as the old MIDI menu had it: picking it closes the output,
   which then has nothing to restart or send to */
TEST(MachineSound, ListsTheMidiOutputsWithNoneFirst)
{
    MachineSound sound;

    EXPECT_EQ(sound.midiDevices(), (QStringList { "None", "Roland MT-32 (emulated)" }));
    EXPECT_EQ(sound.midiDevice(), 1);
    EXPECT_TRUE(sound.canRestartMidi());
    EXPECT_TRUE(sound.canSendMidi());

    sound.setMidiDevice(0);
    EXPECT_EQ(midi_output_device_current, 0);
    EXPECT_FALSE(sound.canRestartMidi());
    EXPECT_FALSE(sound.canSendMidi());

    sound.setMidiDevice(1);
    EXPECT_EQ(midi_output_device_current, 1);
    EXPECT_TRUE(sound.canRestartMidi());
}

/* A configured output that cannot be used shows as None, as in the old menu */
TEST(MachineSound, ShowsAnOutputThatCannotBeUsedAsNone)
{
    midi_output_device_current = 2;
    MachineSound sound;

    EXPECT_EQ(sound.midiDevices(), (QStringList { "None", "Roland MT-32 (emulated)" }));
    EXPECT_EQ(sound.midiDevice(), 0);
    EXPECT_FALSE(sound.canRestartMidi());

    midi_output_device_current = 1;
}

TEST(MachineSound, DrawsTheSynthsScreen)
{
    MachineSound sound;

    EXPECT_EQ(sound.display(), QStringLiteral("MT-32"));
    EXPECT_EQ(sound.displayText(), QStringLiteral("Lands of Lore v1.02"));
    ASSERT_EQ(sound.displayImage().size(), QSize(MIDI_LCD_MT32_WIDTH, MIDI_LCD_MT32_HEIGHT));
    EXPECT_EQ(sound.displayImage().pixel(0, 0), 0xffb7e36au);
    EXPECT_EQ(sound.displayImage().pixel(10, 10), 0xff1d2a12u);
}

int
main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
