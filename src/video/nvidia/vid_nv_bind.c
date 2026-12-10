/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV4 to NV15 object binding: the context words of bound
 *          objects.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include "vid_nv.h"

/* Method 0 loads the words of the object at instance `data` into the
   subchannel's context cache. */
void
nv_bind_load(nv_t *d, unsigned subchannel, uint32_t data)
{
    const uint32_t instance = (data & 0xffff) << 4;
    uint32_t      *context  = nv_pgraph_context(d, subchannel);
    context[0]              = nv_ramin_readl(d, instance) & d->chip->graph_ctx_class_mask;
    context[1]              = nv_ramin_readl(d, instance + 4) & 0xffff3f03;
    context[2]              = nv_ramin_readl(d, instance + 8);
    context[3]              = data & 0xffff;
    if (d->chip->graph_ctx_words > 4)
        context[4] = nv_ramin_readl(d, instance + 12);
}

/* Replaces the `mask` bits of word `field` of the bound object with `value` in the context cache. */
static void
nv_bind_cache(nv_t *d, unsigned subchannel, unsigned field, uint32_t mask, uint32_t value)
{
    uint32_t *context                       = nv_pgraph_object(d, subchannel);
    context[field]                          = (context[field] & ~mask) | value;
    nv_pgraph_context(d, subchannel)[field] = context[field];
}

/* Replaces the `mask` bits of word `field` of the bound object with `value`
   and stores the word back in the context cache and in RAMIN. */
void
nv_bind_update(nv_t *d, unsigned subchannel, unsigned field, uint32_t mask, uint32_t value)
{
    nv_bind_cache(d, subchannel, field, mask, value);
    const uint32_t *context = nv_pgraph_object(d, subchannel);
    const uint32_t  address = ((context[3] & 0xffff) << 4) + field * 4;
    nv_pfb_vram_writel(d, nv_ramin_address(d, address), context[field]);
}

/* A bind replaces the `mask` bits of word `field` with `value`, also when the bound object has the wrong class
   (`wrong`): PGRAPH takes it as if the class were right. With DEBUG_3 bit 23 (DMA_CHECK_ENABLE) set, a wrong one
   raises DATA_ERROR instead and leaves the context cache alone; NV5 has written the word to RAMIN first. A notifier
   bind while a Celsius warning is armed (`in_use`) writes RAMIN, unless the class check failed first, then raises
   NOTIFY_IN_USE and leaves the cache alone (envytools' hwtest nv04_pgraph_set_ctx, MthdCtxSurf2D and MthdDmaNotify,
   nvhw pgraph_grobj_set_dma_pre and _post). */
static void
nv_bind_store(nv_t *d, unsigned subchannel, int wrong, int in_use, unsigned field, uint32_t mask, uint32_t value)
{
    const int refused = wrong && (d->graph.debug[3] & NV4_PGRAPH_DEBUG_3_DMA_CHECK);
    if (!refused && !in_use) {
        nv_bind_update(d, subchannel, field, mask, value);
        return;
    }
    if (!refused || d->chip->graph_bind_stores_first) {
        const uint32_t address = nv_ramin_address(d, ((nv_pgraph_object(d, subchannel)[3] & 0xffff) << 4) + field * 4);
        nv_pfb_vram_writel(d, address, (nv_pfb_vram_readl(d, address) & ~mask) | value);
    }
    if (in_use)
        nv_pgraph_error(d, NV4_PGRAPH_NOTIFY_IN_USE);
    if (refused)
        nv_pgraph_error(d, NV4_PGRAPH_DATA_ERROR);
}

static void
nv_bind_checked(nv_t *d, unsigned subchannel, int wrong, unsigned field, uint32_t mask, uint32_t value)
{
    nv_bind_store(d, subchannel, wrong, 0, field, mask, value);
}

/* The TNT's PATCH (10Ch; envytools' MthdPatch). Value 0 with DEBUG_1 bit 8 set clears PATCH_VALID (word A bit 24) in
   the subchannel's context cache; 0 without the bit, and 1, raise MISSING_HW; above 1 is a data error (is_valid_val).
   Unless one of those was raised, RAMIN's word A takes word A's bits 31:25, with PATCH_VALID clear. envytools clears
   the bit in the current object's word A too under DEBUG_1 bit 20; the TNT's model keeps no word A apart from the
   cache. The TNT2 raises MISSING_HW for any value (vid_nv_methods.c). */
void
nv4_bind_patch(nv_t *d, unsigned subchannel, uint32_t data)
{
    nv_graph_t *graph   = &d->graph;
    uint32_t   *context = nv_pgraph_context(d, subchannel);
    if (!nv_pgraph_data_valid(d, data < 2))
        return;
    if (data < 2) {
        if (data || !(graph->debug[1] & NV4_PGRAPH_DEBUG_1_PATCH_RESET)) {
            nv_pgraph_missing_hw(d);
            return;
        }
        context[0] &= ~NV4_PGRAPH_PATCH_VALID;
    }
    const uint32_t address = nv_ramin_address(d, (context[3] & 0xffff) << 4);
    nv_pfb_vram_writel(d, address, (nv_pfb_vram_readl(d, address) & 0x00ffffffu) | (context[0] & 0xfe000000u));
}

/* Binds DMA object `instance` to `slot`, an NV_BIND_* value. */
void
nv_bind_dma(nv_t *d, unsigned subchannel, unsigned slot, unsigned expected, uint32_t instance)
{
    const unsigned dma_class = nv_ramin_readl(d, instance << 4) & 0xfff;
    const int      wrong     = dma_class != expected && dma_class != NV3_DMA_IN_MEMORY_CLASS
        && dma_class != NV1_NULL_CLASS;
    if (dma_class == NV1_NULL_CLASS)
        instance = 0;

    switch (slot) {
        case NV_BIND_NOTIFIER:
            nv_bind_store(d, subchannel, wrong, (d->graph.notify & NV10_NOTIFY_WARNING_ARMED) != 0, 1, 0xffff0000u,
                          instance << 16);
            break;
        case NV_BIND_DMA_A:
            nv_bind_checked(d, subchannel, wrong, 2, 0xffff, instance);
            break;
        case NV_BIND_DMA_B:
            nv_bind_checked(d, subchannel, wrong, 2, 0xffff0000u, instance << 16);
            break;
        default:
            nv_bind_checked(d, subchannel, wrong, 2, UINT32_MAX, instance);
            break;
    }
}

/* Whether a DMA bind checks the object it binds for a protection error (envytools' check_prot): the TNT checks every
   object, NV5 neither NULL nor one of the wrong class, the NV10 family all but NULL. */
int
nv_dma_faults(const nv_t *d, int null, int wrong)
{
    const unsigned skip = d->chip->graph_dma_fault_skip;
    return !(null && (skip & NV_DMA_FAULT_SKIP_NULL)) && !(wrong && (skip & NV_DMA_FAULT_SKIP_WRONG));
}

/* Whether DMA object `instance` fails envytools' DMA_ALIGN check: its limit's low byte is not FFh, or word A has an
   adjust (bits 27:20). */
int
nv_dma_unaligned(nv_t *d, uint32_t instance)
{
    const unsigned object = instance << 4;
    return (nv_ramin_readl(d, object + 4) & 0xff) != 0xff || (nv_ramin_readl(d, object) & 0x0ff00000u);
}

/* A texture DMA bind (envytools' MthdDmaGrobj with DMA_ALIGN): bound as nv_bind_dma binds it; then, where the chip
   checks the object, an unaligned one is a protection error. */
void
nv_bind_dma_aligned(nv_t *d, unsigned subchannel, unsigned slot, unsigned expected, uint32_t instance)
{
    const unsigned dma_class = nv_ramin_readl(d, instance << 4) & 0xfff;
    const int      null      = dma_class == NV1_NULL_CLASS;
    nv_bind_dma(d, subchannel, slot, expected, instance);
    if (nv_dma_faults(d, null, !null && dma_class != NV3_DMA_IN_MEMORY_CLASS && dma_class != expected)
        && nv_dma_unaligned(d, instance))
        nv_pgraph_error(d, NV4_PGRAPH_PROTECTION_ERROR);
}

/* Whether a surface object of `surface_class` is swizzled: 52h, or 9Eh where the chip has it. */
static int
nv_bind_swizzled(nv_t *d, unsigned surface_class)
{
    return surface_class == NV4_SURFACE_SWZ_CLASS
        || (surface_class == NV15_SURFACE_SWZ_CLASS
            && !(nv_pgraph_class(d, NV15_SURFACE_SWZ_CLASS)->rules & NV_CLASS_ABSENT));
}

/* The 3D surface object of 54h and 55h (envytools' MthdCtxSurf3D): 53h, NULL, or for the NV10 family's 94h and 95h
   (`nv10`) also 93h. Another class binds all the same, or under DEBUG_3 bit 23 (DMA_CHECK) is a data error. Word A
   bit 25 says a surface is bound and bit 14 that it is swizzled. The TNT marks only 53h bound, and its context cache
   takes that also when DMA_CHECK refuses the class. */
void
nv_bind_surface_3d(nv_t *d, unsigned subchannel, int nv10, uint32_t instance)
{
    const unsigned surface_class = nv_ramin_readl(d, instance << 4) & 0xfff;
    const int      wrong         = surface_class != NV1_NULL_CLASS && surface_class != NV4_SURFACE_3D_CLASS
        && !(nv10 && surface_class == NV10_SURFACE_3D_CLASS);
    if (d->chip->graph_surface3d_53_only) {
        const uint32_t bound = surface_class == NV4_SURFACE_3D_CLASS ? 0x02000000u : 0;
        if (wrong && (d->graph.debug[3] & NV4_PGRAPH_DEBUG_3_DMA_CHECK)) {
            nv_pgraph_error(d, NV4_PGRAPH_DATA_ERROR);
            nv_bind_cache(d, subchannel, 0, 0x02000000u, bound);
        } else
            nv_bind_update(d, subchannel, 0, 0x02000000u, bound);
        return;
    }
    nv_bind_checked(d, subchannel, wrong, 0, 0x02004000u,
                    (surface_class != NV1_NULL_CLASS ? 0x02000000u : 0)
                        | (nv_bind_swizzled(d, surface_class) ? 0x4000u : 0));
}

/* NV10 patches the 2D surface an object draws to: 42h, NV10's surface pair (62h, or 82h under the alternative class
   IDs) or, where `swizzled` allows it, a swizzled 52h for texture uploads (envytools' MthdCtxSurf2D). */
void
nv10_bind_surface_2d(nv_t *d, unsigned subchannel, int swizzled, uint32_t instance)
{
    const unsigned surface_class = nv_ramin_readl(d, instance << 4) & 0xfff;
    const unsigned pair_class    = d->graph.debug[3] & NV10_PGRAPH_DEBUG_3_ALT_CLASSES ? NV10_SURFACE_2D_ALT_CLASS
                                                                                       : NV10_SURFACE_2D_CLASS;
    const int      swizzling     = nv_bind_swizzled(d, surface_class);
    const int      pair          = surface_class == pair_class && !(nv_pgraph_class(d, surface_class)->rules & NV_CLASS_ABSENT);
    const int      wrong         = (surface_class != NV1_NULL_CLASS && surface_class != NV4_SURFACE_2D_CLASS && !pair
                       && !swizzling)
        || (swizzling && !swizzled);
    nv_bind_checked(d, subchannel, wrong, 0, 0x02004000u,
                    (surface_class != NV1_NULL_CLASS ? 0x02000000u : 0) | (swizzling ? 0x4000u : 0));
}

/* NV10 patches the chroma, pattern, ROP, beta or clip object a 2D object uses, or an NV3 surface (envytools'
   nv04_pgraph_set_ctx and MthdCtxSurf): the slot's bit in word A, set unless the object is NULL (30h). A destination
   or colour surface also sets bit 14 for a swizzled one (52h, NV15's 9Eh), though only 58h or 5Ah is the right
   class. */
void
nv10_bind_context(nv_t *d, unsigned subchannel, unsigned slot, uint32_t instance)
{
    static const uint8_t  classes[]    = { NV4_CHROMA_CLASS, NV4_PATTERN_CLASS, NV3_ROP_CLASS,
                                           NV1_BETA_CLASS, NV4_BETA4_CLASS, NV1_CLIP_CLASS,
                                           NV1_PATTERN_CLASS, NV3_SURFACE_DST_CLASS, NV3_SURFACE_SRC_CLASS,
                                           0, NV3_SURFACE_COLOR_CLASS, NV3_SURFACE_ZETA_CLASS };
    static const uint32_t masks[]      = { 1u << 12, 1u << 27, 1u << 28, 1u << 29, 1u << 30, 1u << 13,
                                           1u << 27, 1u << 25, 1u << 26, 1u << 12, 1u << 25, 1u << 26 };
    const unsigned        object_class = nv_ramin_readl(d, instance << 4) & 0xfff;
    const unsigned        expected     = slot == NV1_2D_CHROMA ? d->chip->graph_nv1_chroma : classes[slot];
    const uint32_t        swizzle      = slot == NV3_2D_DST || slot == NV3_3D_COLOR ? 0x4000u : 0;
    nv_bind_checked(d, subchannel, object_class != NV1_NULL_CLASS && object_class != expected, 0, masks[slot] | swizzle,
                    (object_class != NV1_NULL_CLASS ? masks[slot] : 0)
                        | (nv_bind_swizzled(d, object_class) ? swizzle : 0));
}

/* OPERATION, with `operations` values, or else (0) the color conversion, of a 2D object (envytools' MthdOperation
   and MthdDither): 0-5, 0-2 on NV3's and the NV1-era classes, and 0-2, or a data error, taken all the same:
   OPERATION's bits 2:0 into word A bits 17:15, the conversion's bits 1:0 as 1-3 (3 for 3 too) into bits 21:20. */
void
nv10_bind_operation(nv_t *d, unsigned subchannel, unsigned operations, uint32_t data)
{
    if (data >= (operations ? operations : 3u))
        nv_pgraph_data_error(d);
    if (operations)
        nv_bind_update(d, subchannel, 0, 7u << 15, (data & 7) << 15);
    else
        nv_bind_update(d, subchannel, 0, 3u << 20, ((data & 3) == 3 ? 3 : (data & 3) + 1) << 20);
}
