/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Rage 128 -- video capture ports: VID_BUFFER_CONTROL,
 *          CAP_INT_CNTL, CAP_INT_STATUS and the CAP0 and CAP1 registers.
 *
 *          The chip has two capture ports that write an incoming video
 *          stream, from a decoder on the VIP bus or the video port, into
 *          frame buffer memory, each through its own buffer
 *          (VID_BUFFER_CONTROL). No board here has a video source, so no
 *          frame ever arrives: the buffers stay empty, no capture event
 *          is raised, and the port registers only hold what software
 *          writes. ATI's Windows 98 driver touches them that way: it
 *          clears CAP_INT_CNTL, acknowledging any pending event in
 *          CAP_INT_STATUS, and stops a port by clearing its
 *          CAPn_TRIG_CNTL when that register's bit 4 reads set.
 *
 *          The register map. VID_BUFFER_CONTROL has a page in the RRG.
 *          CAP_INT_CNTL and CAP_INT_STATUS are the pair the driver's
 *          interrupt helper keeps next to GEN_INT_CNTL and GEN_INT_STATUS
 *          (RE: ati2vxaa.vxd 4.13.7192, file offset 0xb118: dword indices
 *          0x10/0x11, then 0x242/0x243). The CAP0 registers are
 *          0x0920-0x097c and the CAP1 registers the same 0x70 higher:
 *          CAP0_TRIG_CNTL 0x0950 and CAP1_TRIG_CNTL 0x09c0 (xf86-video-r128
 *          r128_reg.h), CAP1_VBI_EVEN_OFFSET 0x09b0 (RRG: Revision
 *          History, p. B-5 / PDF 319), and CAP0_XSHARPNESS 0x097c and
 *          CAP1_XSHARPNESS 0x09ec, which the Pro dropped (RRG: Revision
 *          History, p. B-8 / PDF 322); those two are not decoded here on
 *          either chip. The fields are in the Multimedia Registers
 *          supplement only, which is not public, so each register holds
 *          what was written.
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "RAGE 128 PRO Register Reference Guide",
 *              RRG-G04500-C Rev 1.01, January 2000. Cited below as
 *              "RRG: <register>, p. <printed page> / PDF <viewer page>".
 *
 * Authors: Ali Mosavian.
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/thread.h>
#include <86box/timer.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_ati_rage128.h"
#include "vid_ati_rage128_regs.h"

/* The register of capture port n at off, or NULL. */
static uint32_t *
cap_port_reg(rage128_t *dev, uint32_t off)
{
    for (int n = 0; n < RAGE128_CAP_PORTS; n++) {
        uint32_t base = RAGE128_CAP0_FIRST + n * RAGE128_CAP_PORT_STRIDE;

        if (off >= base && off < base + RAGE128_CAP_PORT_SIZE
            && off - base != RAGE128_CAP0_XSHARPNESS - RAGE128_CAP0_FIRST)
            return &dev->cap_port[n][(off - base) >> 2];
    }
    return NULL;
}

/* Register reads. VID_BUFFER_CONTROL's CAPn_BUFFER_EMPTY bits read 0,
   empty (RRG: VID_BUFFER_CONTROL, p. 3-222 / PDF 240), and no capture
   event is ever pending in CAP_INT_STATUS. */
int
rage128_cap_reg_read(rage128_t *dev, uint32_t off, uint32_t *val)
{
    uint32_t *r = cap_port_reg(dev, off);

    if (r) {
        *val = *r;
        return 1;
    }
    switch (off) {
        case RAGE128_VID_BUFFER_CONTROL:
            *val = dev->vid_buffer_control;
            return 1;
        case RAGE128_CAP_INT_CNTL:
            *val = dev->cap_int_cntl;
            return 1;
        case RAGE128_CAP_INT_STATUS:
            *val = 0x00000000;
            return 1;
        default:
            return 0;
    }
}

/* Register writes. VID_BUFFER_CONTROL keeps its documented fields; a
   write of 1 to CAP_INT_STATUS acknowledges an event, of which there are
   none. */
int
rage128_cap_reg_write(rage128_t *dev, uint32_t off, uint32_t val, uint32_t mask)
{
#define MERGE(field, m) ((field) = ((field) & ~(mask & (m))) | (val & mask & (m)))
    uint32_t *r = cap_port_reg(dev, off);

    if (r) {
        MERGE(*r, 0xffffffffu);
        return 1;
    }
    switch (off) {
        case RAGE128_VID_BUFFER_CONTROL:
            MERGE(dev->vid_buffer_control, RAGE128_VID_BUFFER_CONTROL_MASK);
            return 1;
        case RAGE128_CAP_INT_CNTL:
            MERGE(dev->cap_int_cntl, 0xffffffffu);
            return 1;
        case RAGE128_CAP_INT_STATUS:
            return 1;
        default:
            return 0;
    }
#undef MERGE
}

/* Reset: both water marks 1, every other field 0 (RRG:
   VID_BUFFER_CONTROL, p. 3-222 / PDF 240). The port registers have no
   documented reset values; they start at 0. */
void
rage128_cap_reset(rage128_t *dev)
{
    dev->vid_buffer_control = RAGE128_VID_BUFFER_CONTROL_DEFAULT;
    dev->cap_int_cntl       = 0x00000000;
    memset(dev->cap_port, 0, sizeof(dev->cap_port));
}
