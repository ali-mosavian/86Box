/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          VSync off on macOS for windows drawn with Metal: each Qt Quick
 *          window's Metal layer shows a frame as soon as it is drawn, not
 *          at the display's next refresh, while Qt Quick still redraws on
 *          the refresh. MachineGraphics (qt_machine_graphics.hpp) says
 *          when.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef QT_MACHINE_METALLAYER_HPP
#define QT_MACHINE_METALLAYER_HPP

namespace MetalLayer {

/* For each Qt Quick window made from now on */
void showFramesAtOnce();

}

#endif
