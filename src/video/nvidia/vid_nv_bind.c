/*
 * 86Box NVIDIA NV4 to NV15 object binding: the context words of bound objects.
 * SPDX-License-Identifier: GPL-2.0-or-later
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
    uint32_t *context = nv_pgraph_context(d, subchannel);
    context[0] = nv_ramin_readl(d, instance) & d->chip->graph_ctx_class_mask;
    context[1] = nv_ramin_readl(d, instance + 4) & 0xffff3f03;
    context[2] = nv_ramin_readl(d, instance + 8);
    context[3] = data & 0xffff;
    if (d->chip->graph_ctx_words > 4)
        context[4] = nv_ramin_readl(d, instance + 12);
}

/* Replaces the `mask` bits of word `field` of the bound object with `value`
   and stores the word back in the context cache and in RAMIN. */
void
nv_bind_update(nv_t *d, unsigned subchannel, unsigned field, uint32_t mask, uint32_t value)
{
    uint32_t *context = nv_pgraph_object(d, subchannel);
    context[field] = (context[field] & ~mask) | value;
    const uint32_t address = ((context[3] & 0xffff) << 4) + field * 4;
    nv_pgraph_context(d, subchannel)[field] = context[field];
    nv_pfb_vram_writel(d, nv_ramin_address(d, address), context[field]);
}

/* Binds DMA object `instance` to `slot`, an NV_BIND_* value. */
int
nv_bind_dma(nv_t *d, unsigned subchannel, unsigned slot, unsigned expected, uint32_t instance)
{
    const unsigned dma_class = nv_ramin_readl(d, instance << 4) & 0xfff;
    if (dma_class != expected && dma_class != 0x3d && dma_class != 0x30)
        return 0;
    if (dma_class == 0x30)
        instance = 0;

    switch (slot) {
        case NV_BIND_NOTIFIER: nv_bind_update(d, subchannel, 1, 0xffff0000u, instance << 16); break;
        case NV_BIND_DMA_A: nv_bind_update(d, subchannel, 2, 0xffff, instance); break;
        case NV_BIND_DMA_B: nv_bind_update(d, subchannel, 2, 0xffff0000u, instance << 16); break;
        default: nv_bind_update(d, subchannel, 2, UINT32_MAX, instance); break;
    }
    return 1;
}

/* NV10 patches the 2D surface an object draws to, or, when `swizzled` allows
   it, a swizzled one for texture uploads. */
int
nv10_bind_surface_2d(nv_t *d, unsigned subchannel, int swizzled, uint32_t instance)
{
    const unsigned surface_class = nv_ramin_readl(d, instance << 4) & 0xfff;
    swizzled = swizzled && surface_class == 0x52;
    if (surface_class != 0x30 && surface_class != 0x42 && surface_class != 0x62 && !swizzled)
        return 0;

    nv_bind_update(d, subchannel, 0, 0x02004000u,
                   (surface_class != 0x30 ? 0x02000000u : 0) | (swizzled ? 0x4000u : 0));
    return 1;
}

/* NV10 patches the chroma, pattern, ROP, beta or clip object a 2D object uses. */
int
nv10_bind_context(nv_t *d, unsigned subchannel, unsigned slot, uint32_t instance)
{
    static const uint8_t classes[] = { 0x57, 0x44, 0x43, 0x12, 0x72, 0x19 };
    static const uint32_t masks[] = { 1u << 12, 1u << 27, 1u << 28, 1u << 29, 1u << 30, 1u << 13 };
    const unsigned object_class = nv_ramin_readl(d, instance << 4) & 0xfff;
    if (object_class != 0x30 && object_class != classes[slot])
        return 0;

    nv_bind_update(d, subchannel, 0, masks[slot], object_class != 0x30 ? masks[slot] : 0);
    return 1;
}

/* NV10 sets the operation, or else the color conversion, of a 2D object. */
int
nv10_bind_operation(nv_t *d, unsigned subchannel, int operation, uint32_t data)
{
    const unsigned shift = operation ? 15 : 20;
    const uint32_t mask = (operation ? 7u : 3u) << shift;
    if (data >= (operation ? 6u : 3u))
        return 0;

    nv_bind_update(d, subchannel, 0, mask, (data + !operation) << shift);
    return 1;
}
