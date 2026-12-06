/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The emulator's UI hooks (ui_* and some plat_*), which the
 *          machine's Qt Quick window answers through MachineHost. Without
 *          one, as in the Library's process, messages go to the log and
 *          the rest does nothing.
 *
 * Authors: Joakim L. Gilje <jgilje@jgilje.net>
 *          Cacodemon345
 *          skiretic
 *
 *          Copyright 2021 Joakim L. Gilje
 *          Copyright 2021-2022 Cacodemon345
 *          Copyright 2026 skiretic
 */
#include <cstdint>

#include <QDebug>
#include <QThread>

#include "qt_machine_host.hpp"

static QString sb_text;
static QString sb_buguitext;

extern "C" {

#include "86box/86box.h"
#include <86box/plat.h>
#include <86box/ui.h>
#include <86box/mouse.h>
#include <86box/timer.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/fdd.h>
#include <86box/hdc.h>
#include <86box/scsi.h>
#include <86box/scsi_device.h>
#include <86box/cartridge.h>
#include <86box/cassette.h>
#include <86box/cdrom.h>
#include <86box/rdisk.h>
#include <86box/mo.h>
#include <86box/scsi_tape.h>
#include <86box/md.h>
#include <86box/hdd.h>
#include <86box/thread.h>
#include <86box/network.h>
#include <86box/runctl.h>

#ifdef Q_OS_WINDOWS
#    include <86box/win.h>
#endif

void
plat_delay_ms(uint32_t count)
{
#ifdef Q_OS_WINDOWS
    Sleep(count);
#else
    QThread::msleep(count);
#endif
}

void
ui_emu_status(int speed_percent)
{
    Q_UNUSED(speed_percent);
    if (MachineHost *host = MachineHost::current())
        host->speedChanged();
}

void
ui_hard_reset_completed()
{
    if (MachineHost *host = MachineHost::current())
        host->hardResetCompleted();
}

extern "C" void
qt_blit(int x, int y, int w, int h, int monitor_index)
{
    if (MachineHost *host = MachineHost::current())
        host->blit(x, y, w, h, monitor_index);
}

extern "C" int vid_resize;
void
plat_resize_request(int w, int h, int monitor_index)
{
    if (video_fullscreen || is_quit)
        return;
    if (vid_resize & 2) {
        plat_resize(fixed_size_x, fixed_size_y, monitor_index);
    } else {
        plat_resize(w, h, monitor_index);
    }
}

void
plat_resize(int w, int h, int monitor_index)
{
    if (MachineHost *host = MachineHost::current())
        host->resize(w, h, monitor_index);
}

void
plat_mouse_capture(int on)
{
    if (!kbd_req_capture && (mouse_type == MOUSE_TYPE_NONE) && !machine_has_mouse())
        return;

    if (MachineHost *host = MachineHost::current())
        host->captureMouse(on > 0);
}

int
ui_msgbox_header(int flags, char *header, char *message)
{
    const auto hdr = QString::fromUtf8(header);
    const auto msg = QString::fromUtf8(message);

    if (MachineHost *host = MachineHost::current())
        return host->box(flags, hdr, msg);

    /* No window to show it in; a question gets No */
    qWarning().noquote() << (hdr.isEmpty() ? QStringLiteral(EMU_DISPLAY_NAME) : hdr) << ":" << msg;
    return 0;
}

int
ui_confirm_unsupported_hardware(const ui_unsupported_hardware_t *items, int count, int machine_missing)
{
    if (count <= 0)
        return 1;

    if (MachineHost *host = MachineHost::current())
        return host->confirmUnsupported(items, count, machine_missing);

    QString message = QString::fromUtf8(plat_get_string(STRING_UNSUPPORTED_TEXT)) + QStringLiteral("\n\n");
    /* Show six names in full; for larger lists show five and the remainder. */
    const int listed = count <= 6 ? count : 5;
    for (int i = 0; i < listed; i++)
        message += QString::asprintf(plat_get_string(items[i].kind), items[i].name) + QLatin1Char('\n');
    if (count > listed)
        message += QString::asprintf(plat_get_string(STRING_UNSUPPORTED_OTHERS), count - listed) + QLatin1Char('\n');

    const int explanation = !machine_missing ? STRING_UNSUPPORTED_REMOVE :
                            count > 1 ? STRING_UNSUPPORTED_REPLACE_REMOVE : STRING_UNSUPPORTED_REPLACE;
    message += QLatin1Char('\n') + QString::fromUtf8(plat_get_string(explanation)) +
               QStringLiteral("\n\n") + QString::fromUtf8(plat_get_string(STRING_UNSUPPORTED_CONTINUE));

    QByteArray title = QByteArray(plat_get_string(STRING_UNSUPPORTED_TITLE));
    QByteArray body  = message.toUtf8();
    return ui_msgbox_header(MBX_WARNING | MBX_QUESTION_YN, title.data(), body.data()) == 1;
}

void
ui_init_monitor(int monitor_index)
{
    if (MachineHost *host = MachineHost::current())
        host->monitorAdded(monitor_index);
}

void
ui_deinit_monitor(int monitor_index)
{
    if (MachineHost *host = MachineHost::current())
        host->monitorRemoved(monitor_index);
}

int
ui_msgbox(int flags, char *message)
{
    return ui_msgbox_header(flags, nullptr, message);
}

void
ui_progress_wait(const char *message, int total, int (*poll)(void *arg), void *arg)
{
    if (MachineHost *host = MachineHost::current()) {
        host->wait(QString::fromUtf8(message), total, poll, arg);
        return;
    }

    /* No window to show it in */
    while (poll(arg) < total)
        QThread::msleep(16);
}

/* The diagnostic-card slot and the status slot share the strip's text: a
   card the user
   explicitly enabled must stay readable while a device posts progress, and
   the card goes first so its field does not shift as the status text comes
   and goes. The join is a plain run of spaces: a glyph would read as part of
   one field or the other, and the label is plain text so the run survives. */
void
ui_sb_update_text()
{
    QString status;

    if (sb_buguitext.isEmpty())
        status = sb_text;
    else if (sb_text.isEmpty())
        status = sb_buguitext;
    else
        status = sb_buguitext + QStringLiteral("    ") + sb_text;

    if (MachineHost *host = MachineHost::current())
        host->strip()->textChanged(status);
}

/* The device strip shows the synth's display on its own */
void
ui_sb_mt32lcd(char *)
{
}

void
ui_sb_set_text(char *str)
{
    sb_text = str;
    ui_sb_update_text();
}

void
ui_sb_update_tip(int arg)
{
    if (MachineHost *host = MachineHost::current())
        host->strip()->tipChanged(arg);
}

void
ui_sb_update_panes()
{
    if (MachineHost *host = MachineHost::current())
        host->strip()->devicesChanged();
}

void
ui_sb_bugui(char *str)
{
    sb_buguitext = str;
    ui_sb_update_text();
}

void
ui_sb_set_ready(int ready)
{
    if (ready == 0) {
        ui_sb_bugui(nullptr);
        ui_sb_set_text(nullptr);
    }
}
}
