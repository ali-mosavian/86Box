/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Stands in for the emulator under the drive descriptors in the
 *          tests: the drives' state, the calls the tests watch, which go
 *          into stubs::asked, and the rest, which do nothing. The machine
 *          has no controllers, cards or ports.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "machine_drives_stubs.hpp"

#include <QString>

#include <cstdint>
#include <cstdio>

extern "C" {
#include <86box/86box.h>
#include <86box/ini.h>
#include <86box/config.h>
#include <86box/device.h>
#include <86box/timer.h>
#include <86box/cartridge.h>
#include <86box/cassette.h>
#include <86box/cdrom.h>
#include <86box/cdrom_interface.h>
#include <86box/fdd.h>
#include <86box/fdd_86f.h>
#include <86box/fat_image.h>
#include <86box/lpt.h>
#include <86box/hdc.h>
#include <86box/scsi.h>
#include <86box/scsi_device.h>
#include <86box/rdisk.h>
#include <86box/mo.h>
#include <86box/scsi_tape.h>
#include <86box/md.h>
#include <86box/machine.h>
#include <86box/mem.h>
#include <86box/pcmcia.h>
#include <86box/plat.h>
#include <86box/plat_floppy_ioctl.h>
#include <86box/runctl.h>
#include <86box/sound.h>
#include <86box/ui.h>
#include <86box/usb.h>

extern volatile int fdcinited;
}

namespace stubs {

QStringList asked;
int         saved       = 0;
bool        slotsActive = false;
QStringList cardNames;
int         cfType = -1;
QString     cfImage;
Floppy      floppy;

void
reset()
{
    floppy = {};
    asked.clear();
    saved       = 0;
    slotsActive = false;
    cardNames.clear();
    cfType = -1;
    cfImage.clear();
}

}

namespace {

void
ask(const QString &what)
{
    stubs::asked << what;
}

QString
tagged(const char *what, int tag)
{
    return QStringLiteral("%1 %2").arg(QLatin1String(what)).arg(tag, 0, 16);
}

}

extern "C" {

/* The drives */
rdisk_drive_t  rdisk_drives[RDISK_NUM];
mo_drive_t     mo_drives[MO_NUM];
tape_drive_t   tape_drives[TAPE_NUM];
md_drive_t     md_drives[MD_NUM];
cdrom_t        cdrom[CDROM_NUM];
fdd_drive_t    drives[FDD_NUM];
char           cart_fns[CART_NUM][MAX_IMAGE_PATH_LEN];
char          *cart_image_history[CART_NUM][CART_IMAGE_HISTORY];
pc_cassette_t *cassette = nullptr;
char           cassette_fname[MAX_IMAGE_PATH_LEN];
char           cassette_mode[512];
char          *cassette_image_history[CASSETTE_IMAGE_HISTORY];
int            cassette_enable       = 0;
int            cassette_ui_writeprot = 0;
volatile int   fdcinited             = 0;

/* The machine, with no controllers, cards or ports */
const machine_t machines[1] = {};
int             machine     = 0;
int             hdc_current[HDC_MAX];
int             scsi_card_current[SCSI_CARD_MAX];
int             cdrom_interface_current = 0;
int             other_ide_present       = 0;
int             other_scsi_present      = 0;
lpt_port_t      lpt_ports[PARALLEL_MAX];
int             pcmcia_enabled = 0;
int             pcmcia_card_type[PCMCIA_SOCKETS];
int             pcmcia_net_type[PCMCIA_SOCKETS];
char            usr_path[1024];
int             color_scheme = 0;

/* What the tests watch */
void
rdisk_disk_close(const rdisk_t *)
{
    ask(QStringLiteral("rdisk close"));
}

void
rdisk_insert(rdisk_t *)
{
    ask(QStringLiteral("rdisk insert"));
}

void
mo_disk_close(const mo_t *)
{
    ask(QStringLiteral("mo close"));
}

void
mo_insert(mo_t *)
{
    ask(QStringLiteral("mo insert"));
}

void
tape_disk_close(const tape_t *)
{
    ask(QStringLiteral("tape close"));
}

void
tape_insert(tape_t *)
{
    ask(QStringLiteral("tape insert"));
}

void
md_disk_close(const md_t *)
{
    ask(QStringLiteral("md close"));
}

void
md_insert(md_t *)
{
    ask(QStringLiteral("md insert"));
}

int
tape_drive_mount(int i, const char *path, int read_only)
{
    ask(QStringLiteral("tape mount %1 %2 %3").arg(i).arg(QString::fromUtf8(path)).arg(read_only));
    return 0;
}

void
tape_drive_eject(int i)
{
    ask(QStringLiteral("tape eject %1").arg(i));
}

void
config_save(void)
{
    ++stubs::saved;
}

void
ui_sb_update_icon_state(int tag, int state)
{
    ask(tagged("state", tag) + QStringLiteral(" %1").arg(state));
}

void
ui_sb_update_icon_wp(int tag, int state)
{
    ask(tagged("wp", tag) + QStringLiteral(" %1").arg(state));
}

void
ui_sb_update_tip(int tag)
{
    ask(tagged("tip", tag));
}

void
ui_sb_update_panes(void)
{
    ask(QStringLiteral("panes"));
}

/* The rest do nothing */
void
rdisk_load(const rdisk_t *dev, const char *fn, const int)
{
    /* The disk goes in the drive, as the emulator's does */
    if (dev && dev->drv)
        snprintf(dev->drv->image_path, sizeof(dev->drv->image_path), "%s", fn);
}

int
rdisk_is_empty(const uint8_t id)
{
    return rdisk_drives[id].image_path[0] == '\0';
}

int
rdisk_mount_folder(rdisk_t *, const char *, const int, int *)
{
    return 0;
}

void
mo_load(const mo_t *, const char *, const int)
{
}

int
mo_is_empty(const uint8_t id)
{
    return mo_drives[id].image_path[0] == '\0';
}

int
mo_mount_folder(mo_t *, const char *, const int, int *)
{
    return 0;
}

void
tape_load(const tape_t *, const char *, const int)
{
}

void
md_load(md_t *, const char *, const int)
{
}

int
md_is_empty(const uint8_t id)
{
    return md_drives[id].image_path[0] == '\0';
}

int
md_create_image(const char *)
{
    return 0;
}

int
cdrom_is_dvd(const int)
{
    return 0;
}

int
cdrom_is_bd(const int)
{
    return 0;
}

int
cdrom_load(cdrom_t *dev, const char *fn, const int)
{
    /* The disc goes in the drive, as the emulator's does */
    if (dev && fn)
        std::snprintf(dev->image_path, sizeof(dev->image_path), "%s", fn);
    return 0;
}

void
cdrom_exit(const uint8_t)
{
}

int
cdrom_is_empty(const uint8_t id)
{
    return cdrom[id].image_path[0] == '\0';
}

void
cdrom_eject(const uint8_t)
{
}

int
cdrom_insert_blank(cdrom_t *, const char *, const int)
{
    return 0;
}

void
cart_load(int, char *)
{
}

void
cart_close(int)
{
}

int
pc_cas_set_fname(pc_cassette_t *, char *)
{
    return 0;
}

void
pc_cas_set_mode(pc_cassette_t *, int)
{
}

void
pc_cas_rewind(pc_cassette_t *)
{
}

void
pc_cas_append(pc_cassette_t *)
{
}

int
fdd_get_type_max_track(int)
{
    return stubs::floppy.maxTrack;
}

int
fdd_is_525(void *)
{
    return stubs::floppy.is525;
}

int
fdd_is_hd(void *)
{
    return stubs::floppy.hd;
}

int
fdd_is_ed(void *)
{
    return stubs::floppy.ed;
}

int
fdd_is_double_sided(void *)
{
    return stubs::floppy.sides;
}

int
fdd_get_type(void *)
{
    return stubs::floppy.type;
}

char *
fdd_getname(int)
{
    static char none[] = "";
    return none;
}

int
fdd_mount_folder(void *, const char *, int, int *)
{
    return 0;
}

void
fdd_load(void *, char *)
{
}

void
fdd_close(void *)
{
}

const char *
fdd_get_host_device(void *)
{
    return nullptr;
}

int
d86f_export(void *, char *)
{
    return 0;
}

int
fat_image_is_source(const char *)
{
    return 0;
}

const char *
hdc_get_internal_name(int)
{
    return "none";
}

int
machine_has_flags(int, uintptr_t)
{
    return 0;
}

int
machine_has_cartridge(int)
{
    return 0;
}

int
machine_at_tandy_vis_init(const machine_t *)
{
    return 0;
}

void
pcmcia_request_card(int, int)
{
}

int
pcmcia_slots_active(void)
{
    return stubs::slotsActive;
}

int
pcmcia_card_count(void)
{
    return int(stubs::cardNames.size());
}

const char *
pcmcia_card_get_name(int type)
{
    static QByteArray name;
    name = stubs::cardNames.value(type).toUtf8();
    return name.constData();
}

int
pcmcia_card_is_network(int)
{
    return 0;
}

int
pcmcia_card_is_scsi(int)
{
    return 0;
}

int
pcmcia_card_is_cf(int type)
{
    return (type > 0) && (type == stubs::cfType);
}

int
pcmcia_cf_get_image(int, char *file, int size, int *wp)
{
    if (stubs::cfImage.isEmpty())
        return 0;
    snprintf(file, size_t(size), "%s", stubs::cfImage.toUtf8().constData());
    *wp = 0;
    return 1;
}

int
pcmcia_cf_insert_image(int, const char *, int)
{
    return 0;
}

int
pcmcia_cf_history_get(int, char *, int)
{
    return 0;
}

void
pcmcia_cf_history_set(int, const char *)
{
}

int
usb_ports_get(usb_port_info_t *, int)
{
    return 0;
}

int
usb_flash_history_get(int, char *, int)
{
    return 0;
}

void
usb_flash_history_set(int, const char *)
{
}

void
usb_port_flash_want(const char *, const char *, uint8_t)
{
}

int
usb_flash_create(const char *, uint64_t, int)
{
    return 0;
}

int
usb_flash_prepare_folder(const char *, int *)
{
    return 0;
}

int
usb_flash_fs_ok(uint64_t, int)
{
    return 0;
}

int
usb_flash_fs_default(uint64_t)
{
    return 0;
}

const device_t *
usb_slot_device(int)
{
    return nullptr;
}

const char *
usb_slot_name(int)
{
    return "";
}

void
usb_slot_want(int, int)
{
}

int
usb_slot_is_hub(int)
{
    return 0;
}

void
usb_slot_move(int, const char *)
{
}

void
sound_cd_thread_reset(void)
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
