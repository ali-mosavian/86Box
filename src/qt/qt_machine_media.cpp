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
 *          descriptors, the way the device strip mounts, and then have
 *          the strip read its rows again. A build without the Qt Quick UI
 *          hands them to the widget media menu.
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

namespace {

const QString WriteProtected = QStringLiteral("wp://");

/* The image as the descriptors take it: wp:// when it is to be write-protected */
QString
imageOf(const char *fn, bool wp)
{
    const QString image = QString::fromUtf8(fn ? fn : "");
    return (wp && !image.isEmpty() && !image.startsWith(WriteProtected)) ? WriteProtected + image : image;
}

void
mount(const char *kindId, int drive, const QString &image)
{
    if (const DriveKind *kind = driveKind(QString::fromLatin1(kindId))) {
        if (image.isEmpty())
            ejectImage(*kind, drive);
        else
            insertImage(*kind, drive, image);
    }
    ui_sb_update_panes();
}

void
eject(const char *kindId, int drive)
{
    mount(kindId, drive, {});
}

/* Puts back the image the drive had before */
void
reload(const char *kindId, int drive)
{
    const DriveKind *kind = driveKind(QString::fromLatin1(kindId));
    if (kind && kind->previous)
        mount(kindId, drive, kind->previous(drive));
}

} // namespace

extern "C" {

void
cassette_mount(char *fn, uint8_t wp)
{
    mount("cassette", 0, imageOf(fn, wp));
}

void
cassette_eject(void)
{
    eject("cassette", 0);
}

void
cartridge_mount(uint8_t id, char *fn, uint8_t)
{
    mount("cart", id, imageOf(fn, false));
}

void
cartridge_eject(uint8_t id)
{
    eject("cart", id);
}

void
floppy_mount(uint8_t id, char *fn, uint8_t wp)
{
    mount("floppy", id, imageOf(fn, wp));
}

void
floppy_eject(uint8_t id)
{
    eject("floppy", id);
}

void
cdrom_mount(uint8_t id, char *fn)
{
    mount("cd", id, imageOf(fn, false));
}

void
plat_cdrom_ui_update(uint8_t, uint8_t)
{
    ui_sb_update_panes();
}

void
rdisk_eject(uint8_t id)
{
    eject("rdisk", id);
}

void
rdisk_mount(uint8_t id, char *fn, uint8_t wp)
{
    mount("rdisk", id, imageOf(fn, wp));
}

void
rdisk_reload(uint8_t id)
{
    reload("rdisk", id);
}

void
mo_eject(uint8_t id)
{
    eject("mo", id);
}

void
mo_mount(uint8_t id, char *fn, uint8_t wp)
{
    mount("mo", id, imageOf(fn, wp));
}

void
mo_reload(uint8_t id)
{
    reload("mo", id);
}

void
tape_eject(uint8_t id)
{
    eject("tape", id);
}

void
tape_mount(uint8_t id, char *fn, uint8_t wp)
{
    mount("tape", id, imageOf(fn, wp));
}

void
tape_reload(uint8_t id)
{
    reload("tape", id);
}

void
md_eject(uint8_t id)
{
    eject("md", id);
}

void
md_mount(uint8_t id, char *fn, uint8_t wp)
{
    mount("md", id, imageOf(fn, wp));
}

void
md_reload(uint8_t id)
{
    reload("md", id);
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
