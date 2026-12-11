/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Stands in for the emulator under MachineDevices in the tests,
 *          beyond the drives (machine_drives_stubs): the indicators the
 *          tests set, and a machine with no hard disks, network cards,
 *          sound sources, MIDI, board lights or keyboard locks, whose
 *          settings keep nothing.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "machine_devices_stubs.hpp"

#include <cstring>

/* video.h takes C++ atomics when it is read from C++ */
#include <atomic>

extern "C" {
#include <stdint.h>
#include <stdio.h>
#include <86box/86box.h>
#include <86box/ini.h>
#include <86box/config.h>
#include <86box/device.h>
#include <86box/timer.h>
#include <86box/board_led.h>
#include <86box/hdd.h>
#include <86box/hdc.h>
#include <86box/indicator.h>
#include <86box/keyboard.h>
#include <86box/machine.h>
#include <86box/midi.h>
#include <86box/midi_lcd.h>
#include <86box/network.h>
#include <86box/sound.h>
#include <86box/video.h>
#include <86box/cpu_events.h>
}

namespace stubs {

std::map<std::pair<int, int>, uint32_t> indicators;
int                                     networkCards = 0;
QMap<int, bool>                         bootRecords;

void
resetDevices()
{
    indicators.clear();
    networkCards = 0;
    for (netcard_conf_t &card : net_cards_conf)
        card = {};
    for (hard_disk_t &disk : hdd)
        disk = {};
    bootRecords.clear();
}

}

extern "C" {

int            update_icons    = 1;
int            usb_activity    = 1;
int            cpu_use_dynarec = 0;
int            keyboard_type   = 0;
int            sound_muted     = 0;
int            sound_gain      = 0;
int            midi_output_device_current;
int            open_dir_usr_path = 0;
cpu_events_t   cpu_events;
hard_disk_t    hdd[HDD_SLOTS];
netcard_conf_t net_cards_conf[NET_CONF_MAX];
monitor_t      monitors[MONITORS_NUM];
const device_t keyboard_ax_device = {};

uint32_t
indicator_get(indicator_kind_t kind, int index)
{
    return stubs::indicators[{ kind, index }];
}

uint32_t
indicator_take(indicator_kind_t kind, int index, uint32_t flags)
{
    uint32_t      &state = stubs::indicators[{ kind, index }];
    const uint32_t was   = state;
    state &= ~flags;
    return was;
}

int
board_led_count(void)
{
    return 0;
}

int
board_led_get(int)
{
    return 0;
}

int
hdc_plan(bus_owner_t *, int, int, const int[])
{
    return 0;
}

void
keyboard_get_states(uint8_t *cl, uint8_t *nl, uint8_t *sl, uint8_t *kl)
{
    *cl = *nl = *sl = *kl = 0;
}

const device_t *
machine_get_kbd_device(int)
{
    return nullptr;
}

int
machine_has_bus(int, uintptr_t)
{
    return 0;
}

const device_t *
network_card_getdevice(int)
{
    static const device_t ne2000 = { .name = "Novell NE2000" };
    return &ne2000;
}

void
network_connect(int, int)
{
}

int
network_dev_available(int card)
{
    return card < stubs::networkCards;
}

int
network_is_connected(int)
{
    return 0;
}

int
sound_source_get_count(void)
{
    return 0;
}

const char *
sound_source_get_label(int)
{
    return "";
}

int
sound_source_get_gain(int)
{
    return 0;
}

void
sound_source_set_gain(int, int)
{
}

void
sound_source_save_gains(void)
{
}

/* Only None, whose list ends at the first empty name */
const char *
midi_out_device_get_internal_name(int card)
{
    return (card == 0) ? "none" : "";
}

const device_t *
midi_out_device_getdevice(int)
{
    return nullptr;
}

int
midi_out_device_available(int)
{
    return 0;
}

void
midi_config_changed(void)
{
}

int
midi_out_device_is_open(void)
{
    return 0;
}

void
midi_out_send_command(int)
{
}

void
midi_lcd_get(midi_lcd_t *)
{
}

void
midi_lcd_mt32_render_glass(uint32_t *, int, int)
{
}

void
midi_lcd_mt32_render_text(uint32_t *, int, const char *)
{
}

void
midi_lcd_sc55_render(uint32_t *, int, const midi_lcd_t *)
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

void
ini_delete_section_if_empty(ini_t, ini_section_t)
{
}

int
ini_section_get_int(ini_section_t, const char *, int def)
{
    return def;
}

char *
ini_section_get_string(ini_section_t, const char *, char *def)
{
    return def;
}

void
ini_section_set_int(ini_section_t, const char *, int)
{
}

void
ini_section_set_string(ini_section_t, const char *, const char *)
{
}

void
ini_section_delete_var(ini_section_t, const char *)
{
}

/* The hard disks the tests open, with or without a boot record */
int
hdd_image_is_loaded(uint8_t id)
{
    return stubs::bootRecords.contains(id);
}

uint32_t
hdd_image_get_sector_size(uint8_t)
{
    return 512;
}

int
hdd_image_read(uint8_t id, uint32_t sector, uint32_t count, uint8_t *buffer)
{
    std::memset(buffer, 0, count * 512);
    if ((sector == 0) && stubs::bootRecords.value(id)) {
        buffer[510] = 0x55;
        buffer[511] = 0xaa;
    }
    return 0;
}

/* No machine thread: the call runs at once */
void
runctl_call_wait(void (*fn)(void *arg), void *arg)
{
    fn(arg);
}
}
