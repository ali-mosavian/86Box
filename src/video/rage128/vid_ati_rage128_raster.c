/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          ATI Rage 128 Pro -- primitive submission.
 *
 *          Every primitive the 3D engine assembles enters through the
 *          submit functions here. They count it in COMPOSITE_SHADOW_ID,
 *          drop it when its AGP staging failed, apply the supersample
 *          scale and hand it to the triangle pipeline lane
 *          (vid_ati_rage128_gfx3d.c), which draws it.
 *
 *          rage128_raster_flush puts what the lane holds into video
 *          memory, recycles the texture staging arena, writes staged
 *          targets back and publishes the scratch fences written behind
 *          the draws. Other files call it for page flips and display
 *          waits, 2D operations, an empty command FIFO, a full texture
 *          staging arena, a Z or color restage, and an engine drain.
 *
 *          Relevant literature:
 *
 *          [1] ATI Technologies, "RAGE 128 PRO Register Reference Guide",
 *              RRG-G04500-C Rev 1.01, January 2000. Cited below as
 *              "RRG: <register>, p. <printed page> / PDF <viewer page>".
 *          [2] ATI Technologies, "RAGE 128 Register Reference Supplement:
 *              Registers for CCE 3D Packets", 1999. Cited by its title
 *              and register; it has no page numbers.
 *
 * Authors: skiretic,
 *          Ali Mosavian
 *
 *          Copyright 2026 skiretic.
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <86box/86box.h>
#include <86box/device.h>
#include <86box/mem.h>
#include <86box/timer.h>
#include <86box/thread.h>
#include <86box/video.h>
#include <86box/vid_svga.h>
#include "vid_ati_rage128.h"
#include "vid_ati_rage128_regs.h"

void
rage128_raster_flush(rage128_t *dev)
{
    rage128_flush_lock(dev);

    if (rage128_gfx3d_deferred(dev)) {
        /* cce_batch_flushing is set before the lane's draws land and
           stays set until the end of this function, so the status
           registers read busy from the moment cce_batch_pending drops
           below until the staged surfaces and the scratch fences are
           where the guest reads them (rage128_pm4_busy loads
           cce_batch_pending first, then this flag). Only this function
           writes the flag, with the flush mutex held. */
        atomic_store(&dev->cce_batch_flushing, 1);
        rage128_gfx3d_synchronize(dev);
    }
    atomic_store(&dev->cce_batch_pending, 0);

    /* Recycle the texture staging arena and start a new generation. The
       lane holds no draw past this point, so none reads a staged texel
       through an offset into the arena. */
    if (dev->tex_stage.used) {
        r128_texcache_lock(&dev->tex_stage);
        dev->tex_stage.n_rec_flush++;
        dev->tex_stage.used = 0;
        r128_texcache_reset_locked(&dev->tex_stage);
        dev->tex_stage.gen++;
        dev->tex_stage.tgen++;
        dev->tex_stage.src_lo = 0;
        dev->tex_stage.src_hi = 0;
        r128_texcache_unlock(&dev->tex_stage);
    }

    /* Write a staged Z or color buffer that lives in AGP memory back to
       guest memory, so every caller of the flush, such as a page flip, a
       2D operation or an engine drain, sees current guest surfaces. It
       must come before the next draw stages again: the write-back marks
       the stage inactive, and only an inactive stage is read from guest
       memory again. */
    rage128_z_stage_writeback(dev);
    rage128_c_stage_writeback(dev);

    /* Scratch fences written behind the draws become visible only now,
       after the write-back above, so a driver that sees one also finds
       the pixels of a target in AGP memory in guest memory. */
    rage128_pm4_scratch_apply(dev);

    /* The draws this flush took are in guest memory and their fences are
       visible: the engine stops reading busy on their account. */
    if (atomic_load(&dev->cce_batch_flushing))
        atomic_store(&dev->cce_batch_flushing, 0);

    rage128_flush_unlock(dev);
}

/* A GUI soft reset (rage128_pm4_gui_reset) discards work the engine
   accepted but has not drawn. The caller must have stopped the executor.
   The lane cannot drop the draws it holds: they are drawn, so no pixel
   lands after the engine reads idle, and the fences behind them go. */
void
rage128_raster_abandon(rage128_t *dev)
{
    rage128_gfx3d_synchronize(dev);
    atomic_store(&dev->cce_batch_pending, 0);
    rage128_pm4_scratch_drop(dev);
}

/* COMPOSITE_SHADOW_ID [23:0] is a count of executed 3D primitives, and
   while bit 27 is set the count does not increment (RRG:
   COMPOSITE_SHADOW_ID, p. 3-145 / PDF 163; the guide lists the bit as
   COMPOSITE_SHADOW_AUTO_INC, here RAGE128_SHADOW_AUTO_INC_DIS). The
   count wraps within its 24 bits and the upper bits keep their written
   value; the guide does not describe overflow. The three submit
   functions below run on the executor thread in submission order. A
   draw dropped for a failed AGP staging is still counted. A triangle
   removed by face culling never reaches these functions and is not
   counted; the guide does not say whether the chip counts it. */
static inline void
rage128_shadow_id_advance(rage128_t *dev)
{
    uint32_t id = dev->t3d.composite_shadow_id;

    if (id & RAGE128_SHADOW_AUTO_INC_DIS)
        return;
    dev->t3d.composite_shadow_id = (id & ~RAGE128_SHADOW_ID_MASK)
        | ((id + 1) & RAGE128_SHADOW_ID_MASK);
}

/* SUPERSAMPLE (PM4_VC_FPU_SETUP bit 11) multiplies vertex X and Y by 2
   or 4 before the float-to-integer conversion, per axis as XFACTOR (bit
   12) and YFACTOR (bit 13) select (Registers for CCE 3D Packets,
   PM4_VC_FPU_SETUP). The window offset (WINDOW_XY_OFFSET) is added later,
   to the scaled value, so it counts in subpixels of the scaled target;
   the documents do not say which order the chip uses. */
static const r3d_vtx_t *
supersample(const rage128_raster_state_t *rs, const r3d_vtx_t *v, r3d_vtx_t *out)
{
    uint32_t fs = rs->t3d.fpu_setup;

    if (!(fs & RAGE128_FPU_SUPERSAMPLE))
        return v;
    *out = *v;
    out->x *= (fs & RAGE128_FPU_XFACTOR_4) ? 4.0f : 2.0f;
    out->y *= (fs & RAGE128_FPU_YFACTOR_4) ? 4.0f : 2.0f;
    return out;
}

/* No face culling here. Every caller is a vertex walk in
   vid_ati_rage128_3d.c that has already applied the PM4_VC_FPU_SETUP
   face functions (r3d_vc_face_draw), so a triangle that arrives here is
   drawn whatever its winding. That function also covers the Windows 98
   Direct3D driver, which in the cases seen here writes 0x000403d8 (back
   faces set to cull) whatever the Direct3D cull-mode render state is and
   culls on the CPU itself. Bit 18 of that value, which the supplement
   lists as reserved, makes r3d_vc_face_fn draw both windings. */
void
rage128_raster_submit_tri(rage128_t *dev, const rage128_raster_state_t *rs,
                          const r3d_vtx_t *a, const r3d_vtx_t *b, const r3d_vtx_t *c)
{
    r3d_vtx_t ss[3];

    rage128_shadow_id_advance(dev);
    if (rs->stage_dead)
        return; /* AGP staging failed: drop, do not wrap onto local VRAM */
    a = supersample(rs, a, &ss[0]);
    b = supersample(rs, b, &ss[1]);
    c = supersample(rs, c, &ss[2]);
    if (dev->synctel)
        rage128_synctel_draw(dev, rs, a, b, c);
    rage128_gfx3d_tri(dev, rs, a, b, c);
}

void
rage128_raster_submit_line(rage128_t *dev, const rage128_raster_state_t *rs,
                           const r3d_vtx_t *a, const r3d_vtx_t *b)
{
    r3d_vtx_t ss[2];

    rage128_shadow_id_advance(dev);
    if (rs->stage_dead)
        return;
    a = supersample(rs, a, &ss[0]);
    b = supersample(rs, b, &ss[1]);
    if (dev->synctel)
        rage128_synctel_draw(dev, rs, a, b, NULL);
    rage128_gfx3d_line(dev, rs, a, b);
}

void
rage128_raster_submit_point(rage128_t *dev, const rage128_raster_state_t *rs,
                            const r3d_vtx_t *v)
{
    r3d_vtx_t ss;

    rage128_shadow_id_advance(dev);
    if (rs->stage_dead)
        return;
    v = supersample(rs, v, &ss);
    if (dev->synctel)
        rage128_synctel_draw(dev, rs, v, NULL, NULL);
    rage128_gfx3d_point(dev, rs, v);
}
