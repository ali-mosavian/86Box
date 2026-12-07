/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The default keys of the app's commands, which the emulator
 *          copies into acc_keys before the global configuration loads
 *          the user's own. Each binding names where its keys work: in a
 *          machine's window, or in the Library only, where a machine's
 *          window passes them to the guest.
 *
 *          Taken out of 86box.c, where the table was written.
 *
 * Authors: Jasmine Iwanek, <jriwanek@gmail.com>
 *          nelsonhef
 *          Ali Mosavian
 *
 *          Copyright 2025-2026 Jasmine Iwanek.
 *          Copyright 2025      nelsonhef.
 *          Copyright 2026      Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>

#include <86box/86box.h>

struct accelKey def_acc_keys[NUM_ACCELS] = {
    {
        .name="send_ctrl_alt_del",
        .desc="Send Control+Alt+Del",
        .seq="Ctrl+Alt+Home"
    },
    {
        .name="send_ctrl_alt_esc",
        .desc="Send Control+Alt+Escape",
        .seq=""
    },
    {
        .name="fullscreen",
        .desc="Toggle fullscreen",
        .seq="Ctrl+Alt+Return"
    },
    {
        .name="toggle_ui_fullscreen",
        .desc="Toggle UI in fullscreen",
        .seq="Ctrl+Alt+M"
    },
    {
        .name="screenshot",
        .desc="Take screenshot",
        .seq="Ctrl+F11"
    },
    {
        .name="raw_screenshot",
        .desc="Take raw screenshot",
        .seq="Ctrl+Shift+F11"
    },
    {
        .name="copy_screenshot",
        .desc="Copy screenshot",
        .seq=""
    },
    {
        .name="copy_raw_screenshot",
        .desc="Copy raw screenshot",
        .seq=""
    },
    {
        .name="fast_forward",
        .desc="Fast forward",
        .seq="Ctrl+F12"
    },
    {
        .name="release_mouse",
        .desc="Release mouse pointer",
        .seq="Ctrl+End"
    },
    {
        .name="hard_reset",
        .desc="Hard reset",
        .seq=""
    },
    {
        .name="pause",
        .desc="Toggle pause",
        .seq="Ctrl+Alt+P"
    },
    {
        .name="mute",
        .desc="Toggle mute",
        .seq="Ctrl+Shift+M"
    },
    {
        .name="force_interpretation",
        .desc="Force interpretation",
        .seq=""
    },
    {
        .name="nmi",
        .desc="Non-maskable interrupt",
        .seq=""
    },
    {
        .name="toggle_osd",
        .desc="Toggle on-screen display",
        .seq="Ctrl+Shift+O"
    }
,
    {
        .name="exit",
        .desc="Exit",
        .seq=""
    },
    {
        .name="next_disk",
        .desc="Next disk",
        .seq="Ctrl+PgDown",
        .where=ACCEL_LIBRARY
    },
    {
        .name="paste_as_typing",
        .desc="Paste as typing",
        .seq="Ctrl+Shift+V"
    },
    {
        .name="command_palette",
        .desc="Command palette",
        .seq="Ctrl+K",
        .where=ACCEL_LIBRARY
    },
    {
        .name="change_hardware",
        .desc="Change hardware",
        .seq="Ctrl+E",
        .where=ACCEL_LIBRARY
    }
};
