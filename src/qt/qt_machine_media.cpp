/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MachineMedia, the machine's own changes to its drives' media
 *          while the Qt Quick window runs it. Each change does what the
 *          widget window's media menu does for it, less its menus and its
 *          list of recent images, which are the device strip's.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_machine_media.hpp"
#include "qt_machine_host.hpp"

#include <QString>

extern "C" {
#include <stdint.h>
#include <stdio.h>
#include <86box/86box.h>
#include <86box/config.h>
#include <86box/cdrom.h>
#include <86box/scsi_device.h>
#include <86box/rdisk.h>
#include <86box/mo.h>
#include <86box/scsi_tape.h>
#include <86box/md.h>
#include <86box/ui.h>
}

namespace {

/* The strip's indicator and description for the drive, and the image it
   had, which the strip may keep among the recent ones */
void
tell(int tag, bool empty, const QString &before)
{
    ui_sb_update_icon_state(tag, empty);
    ui_sb_update_tip(tag);
    if (MachineHost *host = MachineHost::current())
        host->strip()->mediaChanged(tag, before);
}

template <typename Drive, typename Device>
void
eject(Drive &drive, int tag, void (*close)(const Device *), void (*insert)(Device *))
{
    auto *dev = static_cast<Device *>(drive.priv);
    if (!dev)
        return;
    const QString before = QString::fromUtf8(drive.image_path);
    close(dev);
    drive.image_path[0] = '\0';
    /* The machine sees the medium go */
    if (drive.bus_type)
        insert(dev);
    tell(tag, true, before);
    config_save();
}

template <typename Drive, typename Device>
void
reload(Drive &drive, int tag, void (*load)(const Device *))
{
    auto *dev = static_cast<Device *>(drive.priv);
    if (!dev)
        return;
    const QString before = QString::fromUtf8(drive.image_path);
    load(dev);
    ui_sb_update_icon_wp(tag, drive.read_only);
    tell(tag, drive.image_path[0] == '\0', before);
    config_save();
}

/* A tape drive on the floppy controller or a parallel port is a drive of
   its own, not a SCSI or ATAPI device */
bool
tapeOutside(int id)
{
    return (tape_drives[id].bus_type == TAPE_BUS_FDC) || (tape_drives[id].bus_type == TAPE_BUS_LPT);
}

}

namespace MachineMedia {

void
cdromChanged(int id)
{
    /* The emulator saves the settings itself */
    tell(SB_CDROM | id, cdrom[id].image_path[0] == '\0', QString::fromUtf8(cdrom[id].prev_image_path));
}

void
rdiskEject(int id)
{
    eject(rdisk_drives[id], SB_RDISK | id, rdisk_disk_close, rdisk_insert);
}

void
moEject(int id)
{
    eject(mo_drives[id], SB_MO | id, mo_disk_close, mo_insert);
}

void
tapeEject(int id)
{
    if (!tapeOutside(id)) {
        eject(tape_drives[id], SB_TAPE | id, tape_disk_close, tape_insert);
        return;
    }
    const QString before = QString::fromUtf8(tape_drives[id].image_path);
    tape_drive_eject(id);
    ui_sb_update_icon_wp(SB_TAPE | id, 0);
    tell(SB_TAPE | id, true, before);
    config_save();
}

void
mdEject(int id)
{
    eject(md_drives[id], SB_MD | id, md_disk_close, md_insert);
}

void
rdiskReload(int id)
{
    reload(rdisk_drives[id], SB_RDISK | id, rdisk_disk_reload);
}

void
moReload(int id)
{
    reload(mo_drives[id], SB_MO | id, mo_disk_reload);
}

void
tapeReload(int id)
{
    if (!tapeOutside(id)) {
        reload(tape_drives[id], SB_TAPE | id, tape_disk_reload);
        return;
    }
    tape_drive_t &drive  = tape_drives[id];
    const QString before = QString::fromUtf8(drive.image_path);
    /* Whatever is still set for the drive goes back in */
    if (drive.image_path[0] != '\0') {
        char path[MAX_IMAGE_PATH_LEN + 8];
        snprintf(path, sizeof(path), drive.read_only ? "wp://%s" : "%s", drive.image_path);
        tape_drive_mount(id, path, drive.read_only);
    } else
        tape_drive_eject(id);
    ui_sb_update_icon_wp(SB_TAPE | id, drive.read_only);
    tell(SB_TAPE | id, drive.image_path[0] == '\0', before);
    config_save();
}

void
mdReload(int id)
{
    reload(md_drives[id], SB_MD | id, md_disk_reload);
}

}
