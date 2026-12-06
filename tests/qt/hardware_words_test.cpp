/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests that the Hardware page shows each bus the emulator names
 *          in plain words.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include "qstring_print.hpp"
#include "qt_hardware_words.hpp"

#include <gtest/gtest.h>

using hardware::busWords;

TEST(BusWords, EveryBusTheEmulatorNamesReadsInWords)
{
    const struct {
        const char *bus;
        const char *words;
    } buses[] = {
        { "ISA/Sidecar", "ISA or PCjr sidecar"      },
        { "Sidecar",     "PCjr sidecar"             },
        { "XT KBC",      "XT keyboard controller"   },
        { "ISA/ISA16",   "ISA"                      },
        { "ISA16",       "16-bit ISA"               },
        { "AT KBC",      "AT keyboard controller"   },
        { "PS/2 KBC",    "PS/2 keyboard controller" },
        { "ISA",         "ISA"                      },
        { "C-BUS",       "C-Bus"                    },
        { "PCMCIA",      "PC Card"                  },
        { "MCA",         "Micro Channel"            },
        { "MCA32",       "32-bit Micro Channel"     },
        { "HP HIL",      "HP-HIL"                   },
        { "EISA",        "EISA"                     },
        { "AT/32",       "Mylex AT/32 local bus"    },
        { "OLB",         "OPTi local bus"           },
        { "VLB",         "VESA local bus"           },
        { "PCI",         "PCI"                      },
        { "CardBus",     "CardBus"                  },
        { "USB",         "USB"                      },
        { "AGP",         "AGP"                      },
        { "AMR",         "AMR riser"                },
        { "COM",         "serial port"              },
        { "LPT",         "parallel port"            },
    };
    for (const auto &bus : buses)
        EXPECT_EQ(busWords(QString::fromLatin1(bus.bus)), QString::fromLatin1(bus.words)) << bus.bus;
}

TEST(BusWords, ANameItDoesNotKnowComesBackAsItIs)
{
    EXPECT_EQ(busWords(QStringLiteral("NuBus")), QStringLiteral("NuBus"));
    EXPECT_EQ(busWords(QString()), QString());
}
