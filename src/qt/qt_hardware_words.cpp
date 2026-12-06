/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          The emulator's short names put in plain words for the Hardware
 *          page and the Library's parts: "ISA16" reads "16-bit ISA", "VLB"
 *          "VESA local bus".
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qt_hardware_words.hpp"

#include <QCoreApplication>

namespace hardware {

QString
busWords(const QString &bus)
{
    /* Names already plain (ISA, EISA, PCI, AGP, CardBus, USB) are left out */
    static const struct {
        const char *bus;
        const char *words;
    } names[] = {
        { "ISA/Sidecar", QT_TRANSLATE_NOOP("Hardware", "ISA or PCjr sidecar")      },
        { "Sidecar",     QT_TRANSLATE_NOOP("Hardware", "PCjr sidecar")             },
        { "XT KBC",      QT_TRANSLATE_NOOP("Hardware", "XT keyboard controller")   },
        { "ISA/ISA16",   QT_TRANSLATE_NOOP("Hardware", "ISA")                      },
        { "ISA16",       QT_TRANSLATE_NOOP("Hardware", "16-bit ISA")               },
        { "AT KBC",      QT_TRANSLATE_NOOP("Hardware", "AT keyboard controller")   },
        { "PS/2 KBC",    QT_TRANSLATE_NOOP("Hardware", "PS/2 keyboard controller") },
        { "C-BUS",       QT_TRANSLATE_NOOP("Hardware", "C-Bus")                    },
        { "PCMCIA",      QT_TRANSLATE_NOOP("Hardware", "PC Card")                  },
        { "MCA",         QT_TRANSLATE_NOOP("Hardware", "Micro Channel")            },
        { "MCA32",       QT_TRANSLATE_NOOP("Hardware", "32-bit Micro Channel")     },
        { "HP HIL",      QT_TRANSLATE_NOOP("Hardware", "HP-HIL")                   },
        { "AT/32",       QT_TRANSLATE_NOOP("Hardware", "Mylex AT/32 local bus")    },
        { "OLB",         QT_TRANSLATE_NOOP("Hardware", "OPTi local bus")           },
        { "VLB",         QT_TRANSLATE_NOOP("Hardware", "VESA local bus")           },
        { "AMR",         QT_TRANSLATE_NOOP("Hardware", "AMR riser")                },
        { "COM",         QT_TRANSLATE_NOOP("Hardware", "serial port")              },
        { "LPT",         QT_TRANSLATE_NOOP("Hardware", "parallel port")            },
    };
    for (const auto &name : names) {
        if (bus == QLatin1String(name.bus))
            return QCoreApplication::translate("Hardware", name.words);
    }
    return bus;
}

}
