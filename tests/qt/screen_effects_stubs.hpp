/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          What the stand-ins in screen_effects_stubs.cpp keep for the
 *          tests to set and read: the global data folder, and the global
 *          settings saved.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef SCREEN_EFFECTS_STUBS_HPP
#define SCREEN_EFFECTS_STUBS_HPP

#include <QString>
#include <QStringList>

namespace stubs {

/* What plat_get_global_data_dir() gives */
inline QString dataFolder;
/* "head/name" for each config_save_global_setting() */
inline QStringList savedGlobally;

}

#endif
