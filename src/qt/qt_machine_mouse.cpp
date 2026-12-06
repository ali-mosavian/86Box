/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          EmulatorMouse: the machine's mouse and tablet settings, kept in
 *          the emulator's configuration.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_mouse.hpp"

#include "qt_machine_appsettings.hpp"

#include <cstring>

extern "C" {
#include <86box/86box.h>
#include <86box/config.h>
#include <86box/machine.h>
#include <86box/mouse.h>
#include <86box/plat.h>
}

EmulatorMouse::EmulatorMouse(EmulatorInput *guestInput, QObject *parent)
    : MachineMouse(parent)
    , input(guestInput)
{
    connect(input, &EmulatorInput::capturedChanged, this, &MachineMouse::capturedChanged);
}

bool
EmulatorMouse::captured() const
{
    return input->captured();
}

bool
EmulatorMouse::canCapture() const
{
    return AppSettings::clickCaptures(mouse_capture_mode) && (kbd_req_capture || (mouse_type != MOUSE_TYPE_NONE) || machine_has_mouse());
}

QString
EmulatorMouse::releaseHint() const
{
    const int buttons = mouse_get_release_buttons();
    if (buttons & MOUSE_RELEASE_MIDDLE)
        return tr("or the middle button frees it");
    if (buttons & MOUSE_RELEASE_THUMB)
        return tr("or a side button frees it");
    return tr("frees it");
}

MachineMouse::Mode
EmulatorMouse::mode() const
{
    return Mode(qBound(0, mouse_input_mode, 2));
}

void
EmulatorMouse::setMode(Mode pointerMode)
{
    mouse_input_mode         = int(pointerMode);
    mouse_input_mode_initial = int(pointerMode);
    config_save();
    input->updateCursor();
    emit optionsChanged();
}

bool
EmulatorMouse::canMouse() const
{
    return mouse_both_enabled() || mouse_type;
}

bool
EmulatorMouse::canTablet() const
{
    return mouse_both_enabled() || tablet_type;
}

MachineMouse::TabletTool
EmulatorMouse::tabletTool() const
{
    return tablet_tool_type == 1 ? Pen : Puck;
}

void
EmulatorMouse::setTabletTool(TabletTool tool)
{
    tablet_tool_type = tool == Pen ? 1 : 0;
    config_save();
    emit optionsChanged();
}

bool
EmulatorMouse::hasTabletTool() const
{
    return tablet_type && std::strstr(tablet_get_internal_name(tablet_type), "wacom");
}

bool
EmulatorMouse::everyFrame() const
{
    return force_constant_mouse;
}

void
EmulatorMouse::setEveryFrame(bool on)
{
    force_constant_mouse = on;
    mouse_update_sample_rate();
    config_save();
    emit optionsChanged();
}

void
EmulatorMouse::release()
{
    input->setCaptured(false);
}

void
EmulatorMouse::hardwareUpdated()
{
    if (!mouse_both_enabled()) {
        if (!mouse_type && (mouse_input_mode == 0))
            mouse_input_mode = 1;
        if (!tablet_type && (mouse_input_mode > 0))
            mouse_input_mode = 0;
    }
    input->updateCursor();
    emit abilitiesChanged();
    emit optionsChanged();
}
