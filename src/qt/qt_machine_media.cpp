/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The emulator's media callbacks (floppy_mount, cdrom_mount and
 *          the rest in plat.h), for automation, the monitor and drives
 *          that change their own medium. They go through the drive
 *          descriptors, the way the device strip mounts, which keep the
 *          used-lately lists and the settings, and then tell the drive's
 *          light, its description and the strip, which hears the image the
 *          drive had. A build without the Qt Quick UI hands them to the
 *          widget media menu.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <QString>

extern "C" {
#include <86box/86box.h>
#include <86box/plat.h>
#include <86box/ui.h>
}

#ifdef USE_QUICK_UI
#    include "qt_machine_drives.hpp"
#    include "qt_machine_host.hpp"

extern "C" {
#    include <86box/cdrom.h>
}

namespace {

const QString WriteProtected = QStringLiteral("wp://");

/* The image as the descriptors take it: wp:// when it is to be write-protected */
QString
imageOf(const char *fn, bool wp)
{
    const QString image = QString::fromUtf8(fn ? fn : "");
    return (wp && !image.isEmpty() && !image.startsWith(WriteProtected)) ? WriteProtected + image : image;
}

/* The drive's light and description, and the strip, which hears the
   image the drive had */
void
tell(const DriveKind &kind, int tag, int drive, const QString &before)
{
    ui_sb_update_icon_state(tag, kind.image(drive).isEmpty());
    ui_sb_update_tip(tag);
    if (MachineHost *host = MachineHost::current())
        host->strip()->mediaChanged(tag, before);
    else
        ui_sb_update_panes();
}

void
mount(const char *kindId, int tag, int drive, const QString &image)
{
    const DriveKind *kind = driveKind(QString::fromLatin1(kindId));
    if (!kind)
        return;
    const QString before = kind->image(drive);
    if (image.isEmpty()) {
        ejectImage(*kind, drive);
    } else {
        insertImage(*kind, drive, image);
        ui_sb_update_icon_wp(tag, kind->writeProtected(drive));
    }
    tell(*kind, tag, drive, before);
}

void
eject(const char *kindId, int tag, int drive)
{
    mount(kindId, tag, drive, {});
}

/* Puts back the image the drive had before; with none, it stays as it is */
void
reload(const char *kindId, int tag, int drive)
{
    const DriveKind *kind  = driveKind(QString::fromLatin1(kindId));
    const QString    image = (kind && kind->previous) ? kind->previous(drive) : QString();
    if (!image.isEmpty())
        mount(kindId, tag, drive, image);
}

} // namespace

extern "C" {

void
cassette_mount(char *fn, uint8_t wp)
{
    mount("cassette", SB_CASSETTE, 0, imageOf(fn, wp));
}

void
cassette_eject(void)
{
    eject("cassette", SB_CASSETTE, 0);
}

void
cartridge_mount(uint8_t id, char *fn, uint8_t)
{
    mount("cart", SB_CARTRIDGE | id, id, imageOf(fn, false));
}

void
cartridge_eject(uint8_t id)
{
    eject("cart", SB_CARTRIDGE | id, id);
}

void
floppy_mount(uint8_t id, char *fn, uint8_t wp)
{
    mount("floppy", SB_FLOPPY | id, id, imageOf(fn, wp));
}

void
floppy_eject(uint8_t id)
{
    eject("floppy", SB_FLOPPY | id, id);
}

void
cdrom_mount(uint8_t id, char *fn)
{
    mount("cd", SB_CDROM | id, id, imageOf(fn, false));
}

/* The machine changed the disc itself, and saves the settings after */
void
plat_cdrom_ui_update(uint8_t id, uint8_t)
{
    const DriveKind *kind = driveKind(QStringLiteral("cd"));
    if (!kind)
        return;
    const QString before = QString::fromUtf8(cdrom[id].prev_image_path);
    kind->history(id).add(before);
    tell(*kind, SB_CDROM | id, id, before);
}

void
rdisk_eject(uint8_t id)
{
    eject("rdisk", SB_RDISK | id, id);
}

void
rdisk_mount(uint8_t id, char *fn, uint8_t wp)
{
    mount("rdisk", SB_RDISK | id, id, imageOf(fn, wp));
}

void
rdisk_reload(uint8_t id)
{
    reload("rdisk", SB_RDISK | id, id);
}

void
mo_eject(uint8_t id)
{
    eject("mo", SB_MO | id, id);
}

void
mo_mount(uint8_t id, char *fn, uint8_t wp)
{
    mount("mo", SB_MO | id, id, imageOf(fn, wp));
}

void
mo_reload(uint8_t id)
{
    reload("mo", SB_MO | id, id);
}

void
tape_eject(uint8_t id)
{
    eject("tape", SB_TAPE | id, id);
}

void
tape_mount(uint8_t id, char *fn, uint8_t wp)
{
    mount("tape", SB_TAPE | id, id, imageOf(fn, wp));
}

void
tape_reload(uint8_t id)
{
    reload("tape", SB_TAPE | id, id);
}

void
md_eject(uint8_t id)
{
    eject("md", SB_MD | id, id);
}

void
md_mount(uint8_t id, char *fn, uint8_t wp)
{
    mount("md", SB_MD | id, id, imageOf(fn, wp));
}

void
md_reload(uint8_t id)
{
    reload("md", SB_MD | id, id);
}
}

#else
#    include "qt_mediamenu.hpp"

extern "C" {

void
cassette_mount(char *fn, uint8_t wp)
{
    MediaMenu::ptr->cassetteMount(QString(fn), wp);
}

void
cassette_eject(void)
{
    MediaMenu::ptr->cassetteEject();
}

void
cartridge_mount(uint8_t id, char *fn, uint8_t)
{
    MediaMenu::ptr->cartridgeMount(id, QString(fn));
}

void
cartridge_eject(uint8_t id)
{
    MediaMenu::ptr->cartridgeEject(id);
}

void
floppy_mount(uint8_t id, char *fn, uint8_t wp)
{
    MediaMenu::ptr->floppyMount(id, QString(fn), wp);
}

void
floppy_eject(uint8_t id)
{
    MediaMenu::ptr->floppyEject(id);
}

void
cdrom_mount(uint8_t id, char *fn)
{
    MediaMenu::ptr->cdromMount(id, QString(fn));
}

void
plat_cdrom_ui_update(uint8_t id, uint8_t)
{
    emit MediaMenu::ptr->onCdromUpdateUi(id);
}

void
rdisk_eject(uint8_t id)
{
    MediaMenu::ptr->rdiskEject(id);
}

void
rdisk_mount(uint8_t id, char *fn, uint8_t wp)
{
    MediaMenu::ptr->rdiskMount(id, QString(fn), wp);
}

void
rdisk_reload(uint8_t id)
{
    MediaMenu::ptr->rdiskReloadPrev(id);
}

void
mo_eject(uint8_t id)
{
    MediaMenu::ptr->moEject(id);
}

void
mo_mount(uint8_t id, char *fn, uint8_t wp)
{
    MediaMenu::ptr->moMount(id, QString(fn), wp);
}

void
mo_reload(uint8_t id)
{
    MediaMenu::ptr->moReloadPrev(id);
}

void
tape_eject(uint8_t id)
{
    MediaMenu::ptr->tapeEject(id);
}

void
tape_mount(uint8_t id, char *fn, uint8_t wp)
{
    MediaMenu::ptr->tapeMount(id, QString(fn), wp);
}

void
tape_reload(uint8_t id)
{
    MediaMenu::ptr->tapeReloadPrev(id);
}

void
md_eject(uint8_t id)
{
    MediaMenu::ptr->mdEject(id);
}

void
md_mount(uint8_t id, char *fn, uint8_t wp)
{
    MediaMenu::ptr->mdMount(id, QString(fn), wp);
}

void
md_reload(uint8_t id)
{
    MediaMenu::ptr->mdReloadPrev(id);
}
}
#endif
