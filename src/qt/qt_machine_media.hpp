/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          MachineMedia, the machine's own changes to its drives' media
 *          while the Qt Quick window runs it: a guest that ejects a disk,
 *          a drive that reloads its last image, a CD-ROM that loads or
 *          lets go of one. The emulator's media hooks come here instead of
 *          to the widget window's media menu, on the thread that calls
 *          them; the device strip hears of each change.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_MEDIA_HPP
#define QT_MACHINE_MEDIA_HPP

namespace MachineMedia {

/* plat_cdrom_ui_update(): the CD-ROM drive loaded or let go of an image */
void cdromChanged(int id);

/* rdisk_eject(), mo_eject(), tape_eject(), md_eject(): the drive lets go
   of its medium, and the machine sees it go */
void rdiskEject(int id);
void moEject(int id);
void tapeEject(int id);
void mdEject(int id);

/* rdisk_reload(), mo_reload(), tape_reload(), md_reload(): the drive
   loads its last image again */
void rdiskReload(int id);
void moReload(int id);
void tapeReload(int id);
void mdReload(int id);

}

#endif
