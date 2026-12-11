/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Host::System, the systems the app behaves differently on, and
 *          the one it runs on. Code that differs takes one, defaulting to
 *          this one, so tests check every system's way on any of them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_HOST_SYSTEM_HPP
#define QT_HOST_SYSTEM_HPP

#include <QtGlobal>

namespace Host {

enum class System { Windows,
                    MacOS,
                    Other };

constexpr System thisSystem =
#if defined Q_OS_WINDOWS
    System::Windows;
#elif defined Q_OS_MACOS
    System::MacOS;
#else
    System::Other;
#endif

}

#endif
