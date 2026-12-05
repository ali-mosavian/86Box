/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Rage Pro and Rage 128: the PCI capability list, AGP at 50h
 *          and power management at 5Ch, either of which a board may lack.
 *
 * Authors: Marcos Alves, <https://github.com/Xeon3D>
 *          Cacodemon345
 *          skiretic
 *          Ali Mosavian
 *
 *          Copyright 2026 Marcos Alves.
 *          Copyright 2026 Cacodemon345.
 *          Copyright 2026 skiretic.
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include "vid_ati.h"

#define AGP_ID     0x02
#define PM_ID      0x01
#define PM_SIZE    8
#define AGP_SIZE   12
#define PMC_D1     (1u << 9)
#define PMC_D2     (1u << 10)
#define PMCSR_MASK 0x03 /* the power state, the one writable field */

/* The XL/XC RRG (6-6, 6-8) and the Rage 128 RRG (CAPABILITIES_ID, p. 3-9;
   PMI_NXT_CAP_PTR, p. 3-189) give the list: AGP at 50h, then power
   management at 5Ch, which ends it. A board without AGP starts at 5Ch. */
uint8_t
ati_pci_caps_ptr(const ati_pci_caps_t *caps)
{
    if (caps->agp_rev)
        return ATI_PCI_AGP_CAP;
    return caps->pmc ? ATI_PCI_PM_CAP : 0x00;
}

/* The AGP capability: its ID, the next one, the revision, the status (what
   the chip can do) and the command (what the chipset's setup enables)
   (AGP Interface Specification 1.0, 6.1.4-6.1.5). The power management
   capability: its ID, the end of the list, the PMC and the PMCSR, whose
   other fields and the data register read 0. Absent, either reads 0. */
int
ati_pci_caps_read(const ati_pci_caps_t *caps, const uint8_t *regs, int addr, uint8_t *val)
{
    if ((addr >= ATI_PCI_AGP_CAP) && (addr < (ATI_PCI_AGP_CAP + AGP_SIZE))) {
        const int off = addr - ATI_PCI_AGP_CAP;

        *val = 0x00;
        if (!caps->agp_rev)
            return 1;
        if (!off)
            *val = AGP_ID;
        else if (off == 1)
            *val = caps->pmc ? ATI_PCI_PM_CAP : 0x00;
        else if (off == 2)
            *val = caps->agp_rev;
        else if (off >= 8)
            *val = regs[addr] | (uint8_t) (caps->agp_command_ones >> ((off - 8) * 8));
        else if (off >= 4)
            *val = (uint8_t) (caps->agp_status >> ((off - 4) * 8));
        return 1;
    }
    if ((addr >= ATI_PCI_PM_CAP) && (addr < (ATI_PCI_PM_CAP + PM_SIZE))) {
        const int off = addr - ATI_PCI_PM_CAP;

        *val = 0x00;
        if (!caps->pmc)
            return 1;
        if (!off)
            *val = PM_ID;
        else if ((off == 2) || (off == 3))
            *val = (uint8_t) (caps->pmc >> ((off - 2) * 8));
        else if (off == 4)
            *val = regs[addr] & PMCSR_MASK;
        return 1;
    }
    return 0;
}

/* AGP_COMMAND keeps its writable bits. The power state takes D0, D3 and
   the states the PMC supports: "If software attempts to write an
   unsupported, optional state to this field, the write operation must
   complete normally on the bus; however, the data is discarded and no
   state change occurs" (PCI Bus Power Management Interface 1.1, 3.2.4;
   the Rage 128 RRG's PMI_PMCSR_REG, p. 3-190, the same). The rest is read
   only. */
int
ati_pci_caps_write(const ati_pci_caps_t *caps, uint8_t *regs, int addr, uint8_t val)
{
    if ((addr >= (ATI_PCI_AGP_CAP + 8)) && (addr < (ATI_PCI_AGP_CAP + AGP_SIZE))) {
        if (caps->agp_rev)
            regs[addr] = val & (uint8_t) (caps->agp_command >> ((addr - ATI_PCI_AGP_CAP - 8) * 8));
        return 1;
    }
    if (addr == (ATI_PCI_PM_CAP + 4)) {
        const uint8_t state = val & PMCSR_MASK;

        if (caps->pmc && ((state != 1) || (caps->pmc & PMC_D1)) && ((state != 2) || (caps->pmc & PMC_D2)))
            regs[addr] = state;
        return 1;
    }
    return (addr >= ATI_PCI_AGP_CAP) && (addr < (ATI_PCI_PM_CAP + PM_SIZE));
}
