/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Rage 128 and Radeon: the PM4 command stream that the Rage
 *          128's CCE and the R100's CP run, and their microcode RAM.
 *
 *          A packet is a header dword and its body. Type 0 writes its
 *          body to consecutive registers from BASE_INDEX, or every dword
 *          to the one register with ONE_REG_WR (bit 15); type 1 writes two
 *          registers, REG_INDEX1 [10:0] and REG_INDEX2 [21:11]; type 2 is
 *          a filler; type 3 is an operation, its opcode in [15:8]. COUNT
 *          [29:16] is the body's length less one (Rage 128 SDK: CCE
 *          packets, pp. F-3 to F-9; Linux r100d.h and radeon_reg.h).
 *          BASE_INDEX is [10:0] on the Rage 128 and [12:0] on the R100
 *          (Linux R100_CP_PACKET0_GET_REG), so each chip gives its mask.
 *
 *          The microcode RAM holds 256 entries of a high and a low half,
 *          at the address and data registers (M6 RRG: CP_ME_RAM_ADDR to
 *          CP_ME_RAM_DATAL; Rage 128 CCE 3D supplement:
 *          PM4_MICROCODE_ADDR to PM4_MICROCODE_DATAL). Neither guide says
 *          how the address moves. A write of the address register sets
 *          it, and it moves on after each low-half write: the Linux
 *          drivers set it once and write every entry as a high, low pair
 *          (linux r128 DRM r128_cce.c r128_cce_load_microcode; linux
 *          radeon r100.c r100_cp_load_microcode). The read address works
 *          the same way, modeled on the writes; no driver has been seen
 *          reading the RAM back.
 *
 *          The microcode gives type-3 packets their meaning, and builds
 *          differ in how they lay some out. Since packets run as C code,
 *          a chip tells the build a driver loaded by the FNV-1a hash of
 *          the entries it uploaded (Fowler, Noll and Vo; the 32-bit
 *          offset basis and prime).
 *
 *          Ported from the Rage 128's CCE packet parser and microcode RAM
 *          (skiretic).
 *
 * Authors: skiretic
 *          Ali Mosavian
 *
 *          Copyright 2026 skiretic.
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <wchar.h>
#include <86box/86box.h>
#include "vid_ati.h"

void
ati_pm4_packet(const ati_pm4_ops_t *ops, void *priv, const ati_pm4_src_t *src, uint32_t hdr, uint32_t *pl, uint32_t max)
{
    uint32_t count;
    uint32_t v;

    switch (ATI_PM4_TYPE(hdr)) {
        case 0:
            count = ATI_PM4_COUNT(hdr);
            for (uint32_t i = 0, reg = (hdr & ops->t0_reg) << 2; i < count; i++) {
                if (src->get(src->priv, &v) != ATI_PM4_GOT)
                    return;
                ops->reg_write(priv, (hdr & ATI_PM4_ONE_REG_WR) ? reg : (reg + i * 4), v);
            }
            break;

        case 1:
            for (uint32_t i = 0; i < 2; i++) {
                if (src->get(src->priv, &v) != ATI_PM4_GOT)
                    return;
                ops->reg_write(priv, i ? ATI_PM4_T1_REG1(hdr) : ATI_PM4_T1_REG0(hdr), v);
            }
            break;

        case 2:
            break;

        default:
            {
                uint32_t n;

                count = ATI_PM4_COUNT(hdr);
                n     = MIN(count, max);
                for (uint32_t i = 0; i < count; i++) {
                    const ati_pm4_got_t got = src->get(src->priv, &v);

                    if (got == ATI_PM4_STOP)
                        return;
                    /* A body that runs past the end of its buffer is
                       malformed; it runs with the dwords that are there,
                       never with what pl held from the packet before. */
                    if (got == ATI_PM4_END) {
                        n = MIN(n, i);
                        break;
                    }
                    if (i < n)
                        pl[i] = v;
                    if (ops->type3_count) {
                        count = ops->type3_count(priv, hdr, pl, i, count);
                        n     = MIN(n, count);
                    }
                }
                ops->packet3(priv, hdr, pl, n);
                break;
            }
    }
}

uint32_t
ati_pm4_size(uint32_t hdr)
{
    switch (ATI_PM4_TYPE(hdr)) {
        case 1:
            return 3;
        case 2:
            return 1;
        default:
            return 1 + ATI_PM4_COUNT(hdr);
    }
}

void
ati_pm4_ucode_write(ati_pm4_ucode_t *u, ati_pm4_ucode_reg_t reg, uint32_t val, uint32_t mask, uint32_t high)
{
    uint32_t *f;

    switch (reg) {
        case ATI_PM4_UCODE_ADDR:
            u->addr = ((u->addr & ~mask) | (val & mask)) & 0xff;
            return;
        case ATI_PM4_UCODE_RADDR:
            u->raddr = ((u->raddr & ~mask) | (val & mask)) & 0xff;
            return;
        case ATI_PM4_UCODE_DATAH:
            f  = &u->ram[u->addr][0];
            *f = ((*f & ~mask) | (val & mask)) & high;
            return;
        default:
            f       = &u->ram[u->addr][1];
            *f      = (*f & ~mask) | (val & mask);
            u->addr = (u->addr + 1) & 0xff;
            return;
    }
}

uint32_t
ati_pm4_ucode_read(ati_pm4_ucode_t *u, ati_pm4_ucode_reg_t reg)
{
    uint32_t v;

    switch (reg) {
        case ATI_PM4_UCODE_ADDR:
            return u->addr;
        case ATI_PM4_UCODE_RADDR:
            return u->raddr;
        case ATI_PM4_UCODE_DATAH:
            return u->ram[u->raddr][0];
        default:
            v        = u->ram[u->raddr][1];
            u->raddr = (u->raddr + 1) & 0xff;
            return v;
    }
}

uint32_t
ati_pm4_ucode_hash(const ati_pm4_ucode_t *u, unsigned words)
{
    uint32_t h = 0x811c9dc5;

    for (unsigned i = 0; (i < words) && (i < (sizeof(u->ram) / sizeof(u->ram[0]))); i++)
        for (unsigned half = 0; half < 2; half++)
            for (unsigned b = 0; b < 32; b += 8)
                h = (h ^ ((u->ram[i][half] >> b) & 0xff)) * 0x01000193;
    return h;
}
