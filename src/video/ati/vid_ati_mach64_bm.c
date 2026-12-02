/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI mach64 bus master (3D Rage IIC and 3D Rage Pro): descriptor
 *          tables in system memory for GUI register writes and for frame buffer
 *          and system memory transfers.
 *
 * Authors: Marcos Alves, <https://github.com/Xeon3D>
 *
 *          Copyright 2026 Marcos Alves.
 */

#include "vid_ati_mach64.h"
#include <86box/dma.h>

/* BUS_CNTL */
#define BUS_MASTER_DIS (1u << 6)

/* BM_COMMAND, the third dword of a descriptor */
#define BM_CMD_COUNT       0x00001fff /* up to 4096 bytes */
#define BM_CMD_HOLD_OFFSET (1u << 30)
#define BM_CMD_EOL         (1u << 31)

/* The register file at the top of an 8 MB aperture, as a descriptor names
   it: block 1 at 7FF800h, block 0 at 7FFC00h. */
#define BM_APERTURE_REGS 0x7ff800

/* What a guest table can make the chip do at most in one go: a full
   circular buffer of 128K, or a system table of as many descriptors. */
#define BM_MAX_DESCRIPTORS 8192

/* BM_ADDR's IDCT packets (Rage XL/XC RRG: BM_ADDR, p. 6-13 / PDF 225). */
#define BM_ADDR_IDCT          (1u << 31)
#define BM_ADDR_IDCT_FLAGS(v) (((v) >> 29) & 3)
#define IDCT_FLAGS_END        0 /* end of block, no data */
#define IDCT_FLAGS_TRIPLETS   1 /* RUN, LEVEL, LEVEL ... to IDCT_RUNS and IDCT_LEVELS */

/* A register write from the bus master: idx is ATI's MM index, block 0 in
   00h-FFh, block 1 in 100h-1FFh. It goes in as the CPU's would, but only to
   what BM_ADDR's packets are for (XL/XC RRG 6-13): the command FIFO's draw
   engine (block 0 from 100h on) and the 3D setup engine and IDCT (block 1
   from 240h, VERTEX_1_S, on). The rest -- the bus master's own registers among them -- is
   not reached that way: a stream out of step with its headers would
   otherwise rewrite BM_SYSTEM_TABLE and BM_GUI_TABLE and start transfers
   from whatever its data says. */
static void
mach64_ragepro_bm_reg_write(mach64_t *mach64, uint32_t idx, uint32_t val)
{
    /* GUIREG_ADR is not a wrapping register address. In particular, an
       invalid coefficient-as-header must not alias back into GUI state. */
    if ((idx > 0x1ff) || (idx < 0x40) || ((idx >= 0x100) && (idx < (0x100 | (RP1_SETUP_FIRST >> 2)))))
        return;
    if (idx < 0x100)
        mach64_ext_writel(0x400 | (idx << 2), val, mach64);
    else if (mach64->idct && mach64->rp.pkt_triplets >= 0 && (idx == 0x1e0 || idx == 0x1e1))
        mach64_queue(mach64, FIFO_ADDR_IDCT | FIFO_ADDR_IDCT_BM | ((idx & 0xff) << 2), val, FIFO_WRITE_DWORD);
    else
        mach64_ext_writel((idx & 0xff) << 2, val, mach64);
}

/* A BM_ADDR header: the packet it starts. */
static void
mach64_ragepro_bm_header(mach64_t *mach64, uint32_t val)
{
    uint32_t counter = (val >> 16) & (mach64->idct ? 0x1f : 0xffff);

    mach64->rp.pkt_reg      = val & 0xffff;
    mach64->rp.pkt_triplets = -1;
    if (!mach64->idct || !(val & BM_ADDR_IDCT)) {
        mach64->rp.pkt_count = counter + 1;
        return;
    }

    /* The Rage XL's IDCT: GUIREG_COUNTER is 5 bits there (20:16), the
       IDCT flags above it. */
    counter &= 0x1f;
    switch (BM_ADDR_IDCT_FLAGS(val)) {
        case IDCT_FLAGS_END:
            mach64_queue(mach64, FIFO_ADDR_IDCT_END, 0, FIFO_WRITE_DWORD);
            mach64->rp.pkt_count = 0;
            break;
        case IDCT_FLAGS_TRIPLETS:
            /* GUIREG_ADR is IDCT_RUNS; the two LEVELs go to the register
               after it. The guide's count is 3T-1, ATI's command player
               (atimcrae.dll @b010c400) sends 0 for one triplet. */
            mach64->rp.pkt_triplets = 0;
            mach64->rp.pkt_count    = (counter / 3 + 1) * 3;
            break;
        default:
            /* 10, IDCT register writes, auto-incremented as a GUI packet's;
               11 is reserved and taken the same way. */
            mach64->rp.pkt_count = counter + 1;
            break;
    }
}

/* A dword of a GUI transfer to the aperture offset target. */
static void
mach64_ragepro_bm_gui_dword(mach64_t *mach64, uint32_t target, uint32_t val)
{
    svga_t  *svga = &mach64->svga;
    uint32_t reg;
    /* Optional raw command capture for diagnosing decoder packet framing. */
    static FILE *trace;
    static int trace_init, trace_count;
    if (!trace_init) {
        const char *path = getenv("MACH64_BM_TRACE");
        trace_init = 1;
        if (path && *path)
            trace = fopen(path, "w");
    }
    if (trace && trace_count++ < 500000) {
        fprintf(trace, "%08x %08x %d %03x %d %llu %08x\n", target, val,
                mach64->rp.pkt_count, mach64->rp.pkt_reg, mach64->rp.pkt_triplets,
                (unsigned long long) mach64->rp.descriptors, mach64->rp.command);
        if (!(trace_count & 4095))
            fflush(trace);
    }

    /* The registers are told by bits 22:11 alone: ATI's DirectDraw driver
       (macxdd32 4.11, its MPEG motion compensation) sends its register
       packets to 7FFFE48h, its Direct3D driver to 7FFE48h. */
    if ((target & 0x7ff800) != BM_APERTURE_REGS) {
        /* A run into the frame buffer. */
        target &= mach64->vram_mask & ~3;
        mach64_vram_access(mach64, target, 4);
        *(uint32_t *) &svga->vram[target]   = val;
        svga->changedvram[target >> 12]     = svga->monitor->mon_changeframecount;
        mach64_vram_written(mach64, target, 4);
        return;
    }

    reg = target & 0x7fc;
    if (reg == (0x400 | RP0_BM_ADDR)) {
        /* BM_ADDR/BM_DATA: a packet, the MM index of the first register
           with the count less one in 31:16 (GUIREG_COUNTER), then the
           data of that many registers in a row. The packet carries on
           across descriptors. */
        /* CINMST32's native XL stream can leave a preallocated triplet
           header immediately before its IDCT_CONTROL synchronization
           packet (captured with MMC 6.2). C00001EF is not a legal clear
           RUNS word: its C0/EF bytes exceed 63 and are not FF. Accept the
           explicit synchronization header at that RUN boundary instead
           of feeding subsequent GUI state to the coefficient port. The
           A00201E0 triplet header is also impossible as a clear run word
           or MPEG level pair, and allows recovery after a malformed tail.
           This recovery must not examine an authenticated ciphertext word. */
        if (mach64->idct && !mach64_idct_authenticated(mach64) &&
            (val == 0xa00201e0 || (mach64->rp.pkt_triplets == 0 &&
             mach64->rp.pkt_reg == 0x1e0 && val == 0xc00001ef)))
            mach64->rp.pkt_count = 0;
        if (!mach64->rp.pkt_count) {
            mach64_ragepro_bm_header(mach64, val);
            return;
        }
        if (mach64->rp.pkt_triplets >= 0) {
            /* RUN to GUIREG_ADR, LEVEL and LEVEL to the next register. */
            mach64_ragepro_bm_reg_write(mach64, mach64->rp.pkt_reg + !!mach64->rp.pkt_triplets, val);
            mach64->rp.pkt_triplets = (mach64->rp.pkt_triplets + 1) % 3;
        } else
            mach64_ragepro_bm_reg_write(mach64, mach64->rp.pkt_reg++, val);
        mach64->rp.pkt_count--;
        return;
    }
    if (reg == (0x400 | RP0_BM_HOSTDATA)) {
        /* BM_HOSTDATA: host data for the engine, as HOST_DATA0. */
        mach64_ext_writel(0x400 | RP0_HOST_DATA0, val, mach64);
        return;
    }
    mach64_ext_writel(reg, val, mach64);
}

/* Reads a descriptor at addr into BM_FRAME_BUF_OFFSET .. BM_STATUS. */
static void
mach64_ragepro_bm_descriptor(mach64_t *mach64, uint32_t addr)
{
    uint32_t d[4];

    dma_bm_read(addr, (uint8_t *) d, 16, 4);
    mach64->rp.frame_buf_offset = d[0];
    mach64->rp.system_mem_addr  = d[1];
    mach64->rp.command          = d[2];
    mach64->rp.status           = d[3];
    mach64->rp.descriptors++;
}

static uint32_t
mach64_ragepro_bm_count(uint32_t command)
{
    uint32_t count = command & BM_CMD_COUNT;

    return (count > 4096) ? 4096 : count;
}

/* A descriptor aimed at the register aperture is a register transfer,
   including when submitted through BM_SYSTEM_TABLE. ATIMIAAE's native
   authentication helper uses precisely that route (7FFFE48, C0000008). */
static void
mach64_ragepro_bm_register_transfer(mach64_t *mach64)
{
    uint32_t count = mach64_ragepro_bm_count(mach64->rp.command);
    uint32_t target = mach64->rp.frame_buf_offset & 0x00ffffff;
    uint8_t buf[4096];
    if (!count)
        return;
    dma_bm_read(mach64->rp.system_mem_addr & ~3u, buf, (count + 3) & ~3u, 4);
    for (uint32_t i = 0; i < count; i += 4) {
        uint32_t value;
        memcpy(&value, buf + i, 4);
        mach64_ragepro_bm_gui_dword(mach64, target, value);
        if (!(mach64->rp.command & BM_CMD_HOLD_OFFSET))
            target += 4;
    }
}

/*
 * A GUI master operation (8.10.4): the descriptors from BM_GUI_TABLE on, in
 * its circular buffer, to the end of the list. The transfer is run at once:
 * the writes reach the engine in order, and the CPU sees an engine that is
 * idle when it next looks, BM_GUI_TABLE one descriptor past the last.
 */
void
mach64_ragepro_gui_master(mach64_t *mach64)
{
    uint32_t size  = 16384u << (mach64->rp.gui_table & 3);
    uint32_t base  = mach64->rp.gui_table & ~(size - 1);
    uint32_t addr  = mach64->rp.gui_table & ~0x0f;
    uint8_t  buf[4096];
    int      limit = size / 16;

    mach64->rp.running = 1;
    for (int n = 0; n < limit; n++) {
        uint32_t count;
        uint32_t target;
        uint32_t sys;
        int      hold;
        int      eol;

        mach64_ragepro_bm_descriptor(mach64, addr);
        addr                  = base | ((addr + 16) & (size - 1));
        mach64->rp.gui_table  = addr | (mach64->rp.gui_table & 3);

        count  = mach64_ragepro_bm_count(mach64->rp.command);
        target = mach64->rp.frame_buf_offset & 0x00ffffff;
        sys    = mach64->rp.system_mem_addr;
        hold   = !!(mach64->rp.command & BM_CMD_HOLD_OFFSET);
        eol    = !!(mach64->rp.command & BM_CMD_EOL);

        if (count) {
            dma_bm_read(sys & ~3, buf, (count + 3) & ~3, 4);
            for (uint32_t i = 0; i < count; i += 4) {
                uint32_t val;

                memcpy(&val, &buf[i], 4);
                mach64_ragepro_bm_gui_dword(mach64, target, val);
                if (!hold)
                    target += 4;
            }
        }
        if (eol)
            break;
    }
    mach64->rp.running = 0;
    mach64_ragepro_bm_eol(mach64);
}

/*
 * The current descriptor's block between the frame buffer and system
 * memory, to the host or from it. The source's low two address bits give
 * the alignment.
 */
static void
mach64_ragepro_bm_copy(mach64_t *mach64, int to_host)
{
    svga_t  *svga  = &mach64->svga;
    uint32_t count = mach64_ragepro_bm_count(mach64->rp.command);
    uint32_t fb    = mach64->rp.frame_buf_offset & 0x00ffffff;
    uint32_t sys   = mach64->rp.system_mem_addr;
    uint8_t  buf[4096];

    if (!count)
        return;
    /* The framebuffer aperture includes the register window. ATIMIAAE
       submits its authentication packets with BUS_MASTER_OP=1, not 3:
       copying those bytes into backing VRAM loses the register writes. */
    if (!to_host && ((fb & 0x7ff800) == BM_APERTURE_REGS)) {
        mach64_ragepro_bm_register_transfer(mach64);
        return;
    }
    if (to_host) {
        sys = (sys & ~3) | (fb & 3);
        mach64_vram_access(mach64, fb, count);
        for (uint32_t i = 0; i < count; i++)
            buf[i] = svga->vram[(fb + i) & mach64->vram_mask];
        dma_bm_write(sys, buf, count, 1);
    } else {
        fb = (fb & ~3) | (sys & 3);
        dma_bm_read(sys, buf, count, 1);
        mach64_vram_access(mach64, fb, count);
        for (uint32_t i = 0; i < count; i++) {
            uint32_t a = (fb + i) & mach64->vram_mask;

            svga->vram[a]              = buf[i];
            svga->changedvram[a >> 12] = svga->monitor->mon_changeframecount;
        }
        mach64_vram_written(mach64, fb, count);
    }
}

/*
 * A system transfer (8.10.3), started by a write of BM_SYSTEM_TABLE: the
 * table's address in 31:4, SYSTEM_TRIGGER in 2:0. Trigger 0 copies system
 * memory to the frame buffer, as the guide's example has it; 1 is taken as
 * the other way.
 */
void
mach64_ragepro_system_master(mach64_t *mach64, uint32_t table)
{
    uint32_t addr    = table & ~0x0f;
    int      to_host = table & 1;

    mach64_wait_fifo_idle(mach64);
    mach64->rp.running = 1;
    for (int n = 0; n < BM_MAX_DESCRIPTORS; n++) {
        mach64_ragepro_bm_descriptor(mach64, addr);
        addr += 16;
        if (!to_host && ((mach64->rp.frame_buf_offset & 0x7ff800) == BM_APERTURE_REGS))
            mach64_ragepro_bm_register_transfer(mach64);
        else
            mach64_ragepro_bm_copy(mach64, to_host);
        if (mach64->rp.command & BM_CMD_EOL)
            break;
    }
    mach64->rp.running = 0;
    mach64_ragepro_bm_eol(mach64);
}

/*
 * A GUI bus master copy: SRC_CNTL's BUS_MASTER_OP 0 (frame buffer to system
 * memory) or 1 (system memory to frame buffer, XL/XC RRG 5-21), started like
 * the GUI master by a DST_WIDTH or DST_HEIGHT_WIDTH write, over the
 * descriptors from BM_GUI_TABLE on in its circular buffer (RRG 6-14) to the
 * end of the list. ATI's Windows 98 drivers test the bus master this way at
 * start: one 256-byte descriptor to frame buffer offset 0, checked there,
 * and they set BUS_MASTER_DIS for good when it does not arrive.
 */
void
mach64_ragepro_gui_copy(mach64_t *mach64, int to_host)
{
    uint32_t size  = 16384u << (mach64->rp.gui_table & 3);
    uint32_t base  = mach64->rp.gui_table & ~(size - 1);
    uint32_t addr  = mach64->rp.gui_table & ~0x0f;
    int      limit = size / 16;

    mach64->rp.running = 1;
    for (int n = 0; n < limit; n++) {
        mach64_ragepro_bm_descriptor(mach64, addr);
        addr                 = base | ((addr + 16) & (size - 1));
        mach64->rp.gui_table = addr | (mach64->rp.gui_table & 3);
        mach64_ragepro_bm_copy(mach64, to_host);
        if (mach64->rp.command & BM_CMD_EOL)
            break;
    }
    mach64->rp.running = 0;
    mach64_ragepro_bm_eol(mach64);
}

int
mach64_ragepro_bm_enabled(const mach64_t *mach64)
{
    return !(mach64->bus_cntl & BUS_MASTER_DIS) && (mach64->pci_regs[PCI_REG_COMMAND] & PCI_COMMAND_L_BM);
}
