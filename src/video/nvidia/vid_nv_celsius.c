/*
 * 86Box NVIDIA NV10 and NV15 Celsius 3D (classes 56h and 96h).
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <86box/86box.h>
#include "vid_nv.h"

enum {
    NV10_PRIMITIVE_POINTS = 1,
    NV10_PRIMITIVE_LINES = 2,
    NV10_PRIMITIVE_LINE_LOOP = 3,
    NV10_PRIMITIVE_LINE_STRIP = 4,
    NV10_PRIMITIVE_TRIANGLES = 5,
    NV10_PRIMITIVE_TRIANGLE_STRIP = 6,
    NV10_PRIMITIVE_TRIANGLE_FAN = 7,
    NV10_PRIMITIVE_QUADS = 8,
    NV10_PRIMITIVE_QUAD_STRIP = 9,
    NV10_PRIMITIVE_POLYGON = 10
};

static int
nv10_graph_read_texture_dma(void *device, unsigned instance, uint32_t offset, uint8_t *dest, uint32_t size)
{
    nv_t *d = device;
    nv_dma_t dma;
    return nv_dma_load(d, instance, &dma) && nv_dma_read(d, &dma, offset, dest, size);
}

static int
nv10_graph_draw_primitive(nv_t *d, unsigned subchannel, const nv10_celsius_t *celsius,
                          const nv10_celsius_vertex_t *vertices, unsigned count)
{
    const nv_graph_t *graph = &d->graph;
    const nv10_celsius_raster_t *raster = &celsius->raster;
    const unsigned format = (graph->surface_format >> 8) & 15;
    const unsigned color_bytes = format == 5 ? 2 : 4;
    // NV10 and NV15 derive depth precision from the color surface format.
    const unsigned depth_bits = color_bytes == 2 ? 16 : 24;
    const int stencil = depth_bits == 24 && (raster->raster_enables & NV10_CELSIUS_STENCIL_ENABLE);
    const unsigned depth_bytes = (raster->depth_enable || stencil) ? color_bytes : 0;
    nv4_triangle_target_t target;
    nv_triangle_bounds_t bounds;
    const int ready = nv_target_surfaces(d, color_bytes, depth_bytes, celsius->target_clip, &target, &bounds);
    if (ready <= 0) {
        if (ready < 0 && d->trace_errors && !d->trace_method_blocked)
            pclog("NV10 CELSIUS TARGET format=%x valid=%x color_pitch=%x zeta_pitch=%x depth_bits=%u\n",
                  format, graph->context_valid, graph->surface_pitch[2], graph->surface_pitch[3], depth_bits);
        return ready == 0;
    }

    const uint32_t memory_size = d->svga.vram_mask + 1;
    target.depth_bits = depth_bits;
    target.texture_dma_read = nv10_graph_read_texture_dma;
    target.texture_device = d;
    for (unsigned unit = 0; unit < 2; unit++) {
        const nv10_celsius_texture_t *texture = &raster->texture[unit];
        if (!(texture->control_a & 0x40000000))
            continue;
        /* The bundle keeps bit 1 of the method's one-hot DMA selector. */
        const unsigned binding = (texture->format & 2) ? 2 : 1;
        if (!nv_target_texture(d, subchannel, unit, binding, texture->offset, &target)) {
            if (d->trace_errors && !d->trace_method_blocked)
                pclog("NV10 CELSIUS TEXTURE unit=%u format=%08x offset=%08x context_c=%08x\n",
                      unit, texture->format, texture->offset, nv_pgraph_object(d, subchannel)[2]);
            return 0;
        }
    }

    const uint32_t *blocks = d->graph_map.active ? d->graph_map.blocks : NULL;
    nv10_raster_batch_t *batch = NULL;
    nv10_raster_gpu_t *gpu = NULL;
    const int dma_texture = target.texture_dma[0] || target.texture_dma[1];
    const int host_dma = d->chip->chipset >= 0x15 && d->raster_gpu;
    if ((!dma_texture || host_dma) && !d->trace && nv_pfifo_dma_active(d) && (!blocks || !d->graph_map.aliases)) {
        if (dma_texture) {
            /* System-memory snapshots are local to nv10_render_primitive. */
            nv10_pgraph_flush_raster(d);
        } else {
            if (!d->raster_batch)
                d->raster_batch = nv10_raster_batch_create();
            batch = d->raster_batch;
        }
        gpu = d->raster_gpu;
    } else {
        nv10_pgraph_flush_raster(d);
        nv10_raster_gpu_flush(d->raster_gpu);
        if (dma_texture && d->raster_gpu_defer)
            nv10_raster_gpu_memory_changed(d->raster_gpu, memory_size);
    }
    nv10_raster_work_t work = { 0, 0 };
    const int pixels = nv10_render_primitive(d->svga.vram, memory_size, blocks, raster, &target, vertices,
                                            count, batch, gpu, &work);
    nv10_pgraph_charge_raster(d, work);
    if (pixels < 0) {
        if (d->trace_errors && !d->trace_method_blocked)
            pclog("NV10 CELSIUS RASTER format=%x texture_formats=%08x,%08x blend=%08x\n",
                  format, raster->texture[0].format, raster->texture[1].format, raster->blend);
        return 0;
    }
    if (d->trace && d->trace_celsius_draws++ < 8) {
        pclog("NV10 CELSIUS DRAW pixels=%d color=%08x scanout=%08x clip=%d,%d,%d,%d\n",
              pixels, target.color_offset, d->pcrtc_start, target.left, target.top, target.right, target.bottom);
    }
    if (pixels)
        nv_target_dirty(d, &target, &bounds, depth_bytes && (raster->depth_write || stencil));
    return 1;
}

static int
nv10_graph_submit_quad(nv_t *d, unsigned subchannel, nv10_celsius_t *celsius,
                       const nv10_celsius_vertex_t *vertex)
{
    nv10_celsius_vertex_t *quad = celsius->assembly;
    quad[celsius->vertex_count] = *vertex;
    if (celsius->vertex_count < 3) {
        celsius->vertex_count++;
        return 1;
    }

    const int strip = celsius->primitive == NV10_PRIMITIVE_QUAD_STRIP;
    const nv10_celsius_vertex_t first[3] = { quad[0], quad[1], quad[strip ? 3 : 2] };
    const nv10_celsius_vertex_t second[3] = { quad[0], first[2], quad[strip ? 2 : 3] };
    if (!nv10_graph_draw_primitive(d, subchannel, celsius, first, 3) ||
        !nv10_graph_draw_primitive(d, subchannel, celsius, second, 3))
        return 0;

    if (strip) {
        quad[0] = quad[2];
        quad[1] = quad[3];
    }
    celsius->vertex_count = strip ? 2 : 0;
    return 1;
}

static int
nv10_graph_submit_vertex(nv_t *d, unsigned subchannel, nv10_celsius_t *celsius,
                         const nv10_celsius_vertex_t *vertex)
{
    if (!celsius->primitive)
        return 1;
    if (celsius->primitive == NV10_PRIMITIVE_POINTS) {
        celsius->assembly[0] = *vertex;
        return nv10_graph_draw_primitive(d, subchannel, celsius, celsius->assembly, 1);
    }
    if (celsius->primitive == NV10_PRIMITIVE_LINE_LOOP) {
        if (!celsius->vertex_count) {
            /* Keep the first vertex for the edge emitted by END. */
            celsius->assembly[2] = *vertex;
            celsius->vertex_count = 1;
        } else {
            celsius->assembly[1] = *vertex;
            if (!nv10_graph_draw_primitive(d, subchannel, celsius, celsius->assembly, 2))
                return 0;
            celsius->vertex_count = 2;
        }
        celsius->assembly[0] = *vertex;
        return 1;
    }
    if (celsius->primitive == NV10_PRIMITIVE_QUADS || celsius->primitive == NV10_PRIMITIVE_QUAD_STRIP)
        return nv10_graph_submit_quad(d, subchannel, celsius, vertex);
    const int line_strip = celsius->primitive == NV10_PRIMITIVE_LINE_STRIP;
    const unsigned count = (line_strip || celsius->primitive == NV10_PRIMITIVE_LINES) ? 2 : 3;
    celsius->assembly[celsius->vertex_count] = *vertex;
    if (celsius->vertex_count < count - 1) {
        celsius->vertex_count++;
        return 1;
    }
    if (count == 2) {
        if (!nv10_graph_draw_primitive(d, subchannel, celsius, celsius->assembly, count))
            return 0;
        if (line_strip)
            celsius->assembly[0] = *vertex;
        else
            celsius->vertex_count = 0;
        return 1;
    }

    const int swap = celsius->primitive == NV10_PRIMITIVE_TRIANGLE_STRIP && celsius->odd_triangle;
    if (swap) {
        const nv10_celsius_vertex_t first = celsius->assembly[0];
        celsius->assembly[0] = celsius->assembly[1];
        celsius->assembly[1] = first;
    }
    const int drawn = nv10_graph_draw_primitive(d, subchannel, celsius, celsius->assembly, count);
    if (swap) {
        const nv10_celsius_vertex_t first = celsius->assembly[0];
        celsius->assembly[0] = celsius->assembly[1];
        celsius->assembly[1] = first;
    }
    if (!drawn)
        return 0;

    if (celsius->primitive == NV10_PRIMITIVE_TRIANGLES) {
        celsius->vertex_count = 0;
    } else {
        if (celsius->primitive == NV10_PRIMITIVE_TRIANGLE_STRIP) {
            celsius->assembly[0] = celsius->assembly[1];
            celsius->odd_triangle ^= 1;
        }
        celsius->assembly[1] = *vertex;
    }
    return 1;
}

static int
nv10_graph_celsius_vertex(nv_t *d, unsigned subchannel, nv10_celsius_t *celsius, unsigned component,
                          unsigned last_component, uint32_t data)
{
    celsius->vertex.position[component] = data;
    if (component != last_component)
        return 1;
    if (last_component == 2)
        celsius->vertex.position[3] = 0x3f800000;
    return nv10_graph_submit_vertex(d, subchannel, celsius, &celsius->vertex);
}

static int
nv10_graph_vertex_read(const nv_t *d, const nv_dma_t *dma, uint64_t offset,
                      unsigned fields, unsigned field_bytes, uint32_t *result)
{
    if (dma->target && !(dma->flags & 0x2000)) {
        // Vertex offsets in paged PCI objects already include the initial page offset.
        const unsigned adjust = dma->flags >> 20;
        if (offset < adjust)
            return 0;
        offset -= adjust;
    }
    const unsigned bytes = fields * field_bytes;
    const unsigned field_shift = field_bytes == 4 ? 2 : 1;
    memset(result, 0, fields * sizeof(*result));
    for (unsigned i = 0; i < bytes;) {
        uint32_t address;
        unsigned length = nv_dma_span(d, dma, offset + i, 0, &address);
        if (!length)
            return 0;
        if (length > bytes - i)
            length = bytes - i;
        const uint8_t *memory = dma->target ? nv_dma_system_ptr(d, address, length) : NULL;
        if (d->raster_gpu_defer) {
            if (!dma->target)
                nv10_raster_gpu_synchronize(d->raster_gpu, address, length);
            else if (!memory)
                nv10_raster_gpu_flush(d->raster_gpu);
        }
        for (unsigned lane = 0; lane < length; lane++) {
            const uint32_t value = memory ? memory[lane] :
                                   dma->target ? nv_dma_bus_readb(d, address + lane) : nv_pfb_graph_readb(d, address + lane);
            const unsigned byte = i + lane;
            result[byte >> field_shift] |= value << ((byte & (field_bytes - 1)) * 8);
        }
        i += length;
    }
    return 1;
}

static unsigned
nv10_vertex_color_byte(uint32_t data)
{
    float scalar;
    memcpy(&scalar, &data, sizeof(scalar));
    return scalar >= 1 ? 255 : scalar > 0 ? (unsigned) (scalar * 255 + 0.5f) : 0;
}

static void
nv10_graph_vertex_attribute(nv10_celsius_vertex_t *vertex, unsigned attr, unsigned type, unsigned fields,
                            uint32_t value[4])
{
    if (type == 0 || type == 4) {
        uint32_t color = value[0];
        if (type == 0)
            color = (color & 0xff00ff00u) | ((color & 255) << 16) | ((color >> 16) & 255);
        if (attr == 1)
            vertex->color = color;
        else
            vertex->secondary = color;
        return;
    }
    if (type == 1) {
        for (unsigned component = 0; component < fields; component++) {
            const int16_t integer = value[component];
            const float normalized = integer == INT16_MIN ? -1.0f : integer / 32767.0f;
            memcpy(&value[component], &normalized, sizeof(normalized));
        }
    }
    switch (attr) {
        case 0: memcpy(vertex->position, value, sizeof(vertex->position)); break;
        case 1:
        case 2: {
            uint32_t color = 0;
            for (unsigned component = 0; component < 4; component++)
                color |= nv10_vertex_color_byte(value[component]) << (component * 8);
            if (attr == 1)
                vertex->color = color;
            else
                vertex->secondary = color;
            break;
        }
        case 3:
        case 4: memcpy(vertex->texture[attr - 3], value, sizeof(vertex->texture[0])); break;
        case 5: memcpy(vertex->normal, value, sizeof(vertex->normal)); break;
        case 6: vertex->weight = value[0]; break;
        case 7: vertex->fog = value[0]; break;
    }
}

static int
nv10_graph_fetch_vertex(nv_t *d, const nv10_celsius_t *celsius, uint32_t index, nv10_celsius_vertex_t *vertex)
{
    nv_dma_t dma;
    if (!nv_dma_load(d, celsius->vertex_dma, &dma))
        return 0;

    *vertex = celsius->vertex;
    for (unsigned attr = 0; attr < 8; attr++) {
        const uint32_t format = celsius->vertex_format[attr];
        const unsigned fields = (format >> 4) & 7;
        const unsigned type = format & 7;
        if (!fields)
            continue;

        const uint64_t offset = celsius->vertex_offset[attr] + (uint64_t) index * ((format >> 8) & 0xfc);
        uint32_t value[4] = { 0, 0, 0, 0x3f800000 };
        if (fields > 4)
            return 0;
        if (type == 0 || type == 4) {
            if ((attr != 1 && attr != 2) || !nv10_graph_vertex_read(d, &dma, offset, 1, 4, value))
                return 0;
        } else {
            if (type != 1 && type != 2)
                return 0;
            if (!nv10_graph_vertex_read(d, &dma, offset, fields, type == 1 ? 2 : 4, value))
                return 0;
        }
        nv10_graph_vertex_attribute(vertex, attr, type, fields, value);
    }
    return 1;
}

static int
nv10_graph_celsius_inline(nv_t *d, unsigned subchannel, nv10_celsius_t *celsius, uint32_t data)
{
    const unsigned count = celsius->inline_vertex_words;
    if (!celsius->primitive || !count || celsius->inline_words >= count)
        return 0;
    celsius->inline_data[celsius->inline_words] = data;
    if (celsius->inline_words + 1 < count) {
        celsius->inline_words++;
        return 1;
    }

    // The inline stream serializes enabled attributes from fog down to position.
    nv10_celsius_vertex_t vertex = celsius->vertex;
    unsigned word = 0;
    for (int attr = 7; attr >= 0; attr--) {
        const uint32_t format = celsius->vertex_format[attr];
        const unsigned fields = (format >> 4) & 7;
        const unsigned type = format & 7;
        if (!fields)
            continue;
        uint32_t value[4] = { 0, 0, 0, 0x3f800000 };
        if (type == 0 || type == 4) {
            value[0] = celsius->inline_data[word++];
        } else if (type == 1) {
            for (unsigned field = 0; field < fields; field++)
                value[field] = (celsius->inline_data[word + field / 2] >> ((field & 1) * 16)) & 0xffff;
            word += (fields + 1) / 2;
        } else {
            for (unsigned field = 0; field < fields; field++)
                value[field] = celsius->inline_data[word++];
        }
        nv10_graph_vertex_attribute(&vertex, attr, type, fields, value);
    }
    if (!nv10_graph_submit_vertex(d, subchannel, celsius, &vertex))
        return 0;
    celsius->inline_words = 0;
    return 1;
}

static void
nv10_celsius_vertex_layout(nv10_celsius_t *celsius)
{
    unsigned last = 0;
    unsigned words = 0;
    int inline_valid = 1;
    uint32_t components = 0;
    for (unsigned attr = 0; attr < 8; ++attr) {
        const uint32_t format = celsius->vertex_format[attr];
        const unsigned count = (format >> 4) & 7;
        if (!count)
            continue;
        last = attr;
        components |= count << (attr * 4);
        switch (format & 7) {
            case 0:
            case 4:
                inline_valid &= attr == 1 || attr == 2;
                words++;
                break;
            case 1: words += (count + 1) / 2; break;
            case 2: words += count; break;
            default: inline_valid = 0; break;
        }
        inline_valid &= count <= 4;
    }
    celsius->inline_vertex_words = inline_valid ? words : 0;
    celsius->pipe_vertex_state = (celsius->pipe_vertex_state & ~0x1f1fu) | last;
    celsius->pipe_vertex_components = components;
}

static unsigned
nv10_celsius_blend_factor(uint32_t value)
{
    if (value <= 1)
        return value;
    if (value >= 0x300 && value <= 0x308)
        return value - 0x300 + 2;
    if (value >= 0x8001 && value <= 0x8004)
        return value - 0x8001 + 12;
    return 1;
}

static uint32_t *
nv10_celsius_texture_word(nv10_celsius_texture_t *texture, unsigned word, uint32_t *mask)
{
    static const struct {
        size_t offset;
        uint32_t mask;
    } registers[] = {
        { offsetof(nv10_celsius_texture_t, offset),    0xffffffffu },
        { offsetof(nv10_celsius_texture_t, palette),   0xffffffc1u },
        { offsetof(nv10_celsius_texture_t, format),    0xffffffd6u },
        { offsetof(nv10_celsius_texture_t, control_a), 0x7fffffffu },
        { offsetof(nv10_celsius_texture_t, control_b), 0xffff0000u },
        { offsetof(nv10_celsius_texture_t, control_c), 0xffffffffu },
        { offsetof(nv10_celsius_texture_t, size),      0x07ff07ffu },
        { offsetof(nv10_celsius_texture_t, filter),    0x77001fffu },
    };

    *mask = registers[word].mask;
    return (uint32_t *) ((char *) texture + registers[word].offset);
}

static uint32_t *
nv10_celsius_combiner_word(gfx3d_register_combiner_t *combiner, unsigned word, uint32_t *mask)
{
    const unsigned stage = word & 1;

    *mask = 0xffffffffu;
    switch (word >> 1) {
        case 0: return &combiner->input_alpha[stage];
        case 1: return &combiner->input_color[stage];
        case 2: return &combiner->constant[stage];
        case 3:
            *mask = 0x0003cfff;
            return &combiner->output_alpha[stage];
        case 4:
            *mask = stage ? 0x3803ffff : 0x0003ffff;
            return &combiner->output_color[stage];
        default:
            *mask = stage ? 0x3f3f3fe0 : 0x3f3f3f3f;
            return &combiner->final[stage];
    }
}

static int
nv10_celsius_method(nv_t *d, const nv_class_t *cls, unsigned channel, unsigned subchannel, unsigned method, uint32_t data)
{
    nv_graph_t *graph = &d->graph;
    nv10_celsius_t *celsius = &graph->celsius[channel];
    nv10_celsius_raster_t *raster = &celsius->raster;

    if (method >= 0x1800)
        return nv10_graph_celsius_inline(d, subchannel, celsius, data);

    if (method >= 0x218 && method < 0x258) {
        static const uint8_t bundle_word[] = { 0, 2, 3, 4, 5, 6, 7, 1 };
        nv10_celsius_texture_t *texture = &raster->texture[(method >> 2) & 1];
        const unsigned word = bundle_word[(method - 0x218) >> 3];
        uint32_t mask;
        uint32_t *reg = nv10_celsius_texture_word(texture, word, &mask);
        if (word == 0)
            mask &= ~0x7fu;
        *reg = data & mask;
        return 1;
    }
    if (method >= 0x260 && method < 0x290) {
        gfx3d_register_combiner_t *combiner = &raster->combiner;
        uint32_t mask;
        uint32_t *reg = nv10_celsius_combiner_word(combiner, (method - 0x260) >> 2, &mask);
        *reg = data & mask;
        combiner->enabled = 1;
        return 1;
    }
    if (method >= 0xd00 && method < 0xd40) {
        const unsigned attr = (method - 0xd00) >> 3;
        if (method & 4) {
            celsius->vertex_format[attr] = data & 0x0100fc77;
            nv10_celsius_vertex_layout(celsius);
        } else {
            celsius->vertex_offset[attr] = data & 0x0ffffffc;
            celsius->pipe_vertex_state &= ~0x1f00u;
        }
        return 1;
    }
    if (method >= 0xe00 && method < 0x1000) {
        nv10_celsius_vertex_t vertex[2];
        return nv10_graph_fetch_vertex(d, celsius, data & 0xffff, &vertex[0]) &&
               nv10_graph_fetch_vertex(d, celsius, data >> 16, &vertex[1]) &&
               nv10_graph_submit_vertex(d, subchannel, celsius, &vertex[0]) &&
               nv10_graph_submit_vertex(d, subchannel, celsius, &vertex[1]);
    }
    if (method >= 0x1100 && method < 0x1200) {
        nv10_celsius_vertex_t vertex;
        return nv10_graph_fetch_vertex(d, celsius, data, &vertex) &&
               nv10_graph_submit_vertex(d, subchannel, celsius, &vertex);
    }
    if (method >= 0x1400 && method < 0x1600) {
        const unsigned first = data & 0xffff;
        const unsigned count = (data >> 24) + 1;
        nv10_celsius_vertex_t vertices[256];
        for (unsigned i = 0; i < count; i++) {
            if (!nv10_graph_fetch_vertex(d, celsius, first + i, &vertices[i]))
                return 0;
        }
        for (unsigned i = 0; i < count; i++) {
            if (!nv10_graph_submit_vertex(d, subchannel, celsius, &vertices[i]))
                return 0;
        }
        return 1;
    }
    if (method >= 0x400 && method < 0x500) {
        const unsigned word = (method & 0x3f) >> 2;
        const unsigned matrix = (method >> 6) & 1;
        if (method & 0x80)
            raster->inverse_modelview[matrix][word] = data;
        else
            raster->modelview[matrix][word] = data;
        return 1;
    }
    if (method >= 0x3c0 && method < 0x3e0) {
        const unsigned index = (method - 0x3c0) >> 2;
        raster->texgen_mode[index >> 2][index & 3] = data;
        return 1;
    }
    if (method >= 0x600 && method < 0x680) {
        const unsigned index = (method - 0x600) >> 2;
        raster->texgen_coeff[index >> 4][index & 15] = data;
        return 1;
    }
    if (method >= 0x680 && method <= 0x688) {
        raster->fog_coeff[(method - 0x680) >> 2] = data;
        return 1;
    }
    if (method >= 0x6a0 && method < 0x6b8) {
        raster->shininess[(method - 0x6a0) >> 2] = data;
        return 1;
    }
    if (method >= 0x6c4 && method <= 0x6cc) {
        raster->scene_ambient[(method - 0x6c4) >> 2] = data;
        return 1;
    }
    if (method >= 0x800 && method < 0xc00) {
        nv10_celsius_light_t *light = &raster->light[(method - 0x800) >> 7];
        const unsigned offset = method & 0x7f;
        if (offset < 0xc) {
            light->ambient[offset >> 2] = data;
            return 1;
        }
        if (offset < 0x18) {
            light->diffuse[(offset - 0xc) >> 2] = data;
            return 1;
        }
        if (offset < 0x24) {
            light->specular[(offset - 0x18) >> 2] = data;
            return 1;
        }
        if (offset == 0x24) {
            light->local_range = data;
            return 1;
        }
        if (offset >= 0x28 && offset < 0x34) {
            light->half_vector[(offset - 0x28) >> 2] = data;
            return 1;
        }
        if (offset >= 0x34 && offset < 0x40) {
            light->direction[(offset - 0x34) >> 2] = data;
            return 1;
        }
        if (offset >= 0x5c && offset < 0x68) {
            const unsigned component = (offset - 0x5c) >> 2;
            celsius->light_position_staging[component] = data;
            if (component == 2)
                memcpy(light->position, celsius->light_position_staging, sizeof(light->position));
            return 1;
        }
        if (offset >= 0x68 && offset < 0x74) {
            // Positional lights use the same vector slot as the distant half vector.
            light->half_vector[(offset - 0x68) >> 2] = data;
            return 1;
        }
        return 0;
    }
    if (method >= 0x3a8 && method <= 0x3b4) {
        raster->material_factor[(method - 0x3a8) >> 2] = data;
        return 1;
    }
    if (method >= 0x540 && method < 0x5c0) {
        const unsigned word = (method - 0x540) >> 2;
        raster->texture_matrix[word >> 4][word & 15] = data;
        return 1;
    }
    if (method >= 0x360 && method <= 0x378) {
        raster->stencil[(method - 0x360) >> 2] = data;
        return 1;
    }
    if ((method >= 0xc50 && method <= 0xc68) || (method >= 0xc80 && method <= 0xc88)) {
        const unsigned component = (method & 0xf) >> 2;
        const unsigned shift = component * 8;
        uint32_t *color = method < 0xc80 ? &celsius->vertex.color : &celsius->vertex.secondary;
        *color = (*color & ~(0xffu << shift)) | (nv10_vertex_color_byte(data) << shift);
        if (method == 0xc68)
            *color |= 0xff000000u;
        return 1;
    }
    if ((method >= 0xca0 && method <= 0xcac) || (method >= 0xcc8 && method <= 0xcd4)) {
        const unsigned unit = method >= 0xcc8;
        const unsigned component = (method - (unit ? 0xcc8 : 0xca0)) >> 2;
        celsius->vertex.texture[unit][component] = data;
        return 1;
    }
    if ((method >= 0xc90 && method <= 0xc94) || (method >= 0xcb8 && method <= 0xcbc)) {
        const unsigned unit = method >= 0xcb8;
        const unsigned component = (method - (unit ? 0xcb8 : 0xc90)) >> 2;
        celsius->vertex.texture[unit][component] = data;
        celsius->vertex.texture[unit][2] = 0;
        celsius->vertex.texture[unit][3] = 0x3f800000;
        return 1;
    }
    if (method >= 0xc30 && method <= 0xc38) {
        celsius->vertex.normal[(method - 0xc30) >> 2] = data;
        return 1;
    }
    if (method >= 0x500 && method < 0x540) {
        raster->projection[(method - 0x500) >> 2] = data;
        return 1;
    }
    if (method >= 0x68c && method < 0x69c) {
        raster->fog_plane[(method - 0x68c) >> 2] = data;
        return 1;
    }
    if (method >= 0x718 && method < 0x728) {
        celsius->eye_position[(method - 0x718) >> 2] = data;
        return 1;
    }
    if (method >= 0x6e8 && method < 0x6f8) {
        raster->viewport_translate[(method - 0x6e8) >> 2] = data;
        return 1;
    }
    if (method >= 0xc00 && method <= 0xc08)
        return nv10_graph_celsius_vertex(d, subchannel, celsius, (method - 0xc00) >> 2, 2, data);
    if (method >= 0xc18 && method <= 0xc24)
        return nv10_graph_celsius_vertex(d, subchannel, celsius, (method - 0xc18) >> 2, 3, data);
    if (method >= 0x2c0 && method < 0x300) {
        const unsigned index = (method - 0x2c0) >> 2;
        celsius->viewport_clip[index >> 3][index & 7] = data & 0x0fff0fff;
        return 1;
    }

    switch (method) {
        case 0x110:
            return data == 0;
        case 0x184:
        case 0x188:
            return nv_bind_dma(d, subchannel, method == 0x184 ? 1 : 2, 2, data);
        case 0x18c:
        case 0x190: {
            const unsigned dma_class = nv_ramin_readl(d, data << 4) & 0xfff;
            const unsigned expected = method == 0x18c ? 2 : 3;
            if (dma_class != 0x30 && dma_class != 0x3d && dma_class != expected)
                return 0;
            uint16_t *instance = method == 0x18c ? &celsius->vertex_dma : &celsius->state_dma;
            *instance = dma_class == 0x30 ? 0 : data;
            return 1;
        }
        case 0x194:
        case 0x198:
            return nv_surface_bind(d, method == 0x194 ? 2 : 3, 0, 63, data);
        case 0x200:
        case 0x204: {
            const unsigned axis = (method - 0x200) >> 2;
            const int origin = (int16_t) data;
            celsius->target_clip[axis] = origin;
            celsius->target_clip[axis + 2] = origin + (data >> 16);
            return 1;
        }
        case 0x208:
            return !(data & 0xf0) && nv_surface_3d_format(d, data);
        case 0x20c:
            if (data & 0x003f003f)
                return 0;
            graph->surface_pitch[2] = data & 0xffff;
            graph->surface_pitch[3] = data >> 16;
            return 1;
        case 0x210:
        case 0x214:
            if (data & 63)
                return 0;
            graph->surface_offset[method == 0x210 ? 2 : 3] = data & d->chip->surface_offset_mask;
            return 1;
        case 0x290:
            celsius->config = data & 0x01111101;
            return 1;
        case 0x294: raster->light_model = data & 0x10007; return 1;
        case 0x298: raster->color_material = data & 0xf; return 1;
        case 0x29c: raster->fog_mode = data; return 1;
        case 0x2a0: raster->fog_source = data; return 1;
        case 0x2a4: raster->fog_enable = data & 1; return 1;
        case 0x2a8: raster->fog_color = data; return 1;
        case 0x2b4:
            if (data > 1)
                return 0;
            celsius->viewport_clip_mode = data;
            return 1;
        case 0x300: raster->alpha_enable = data & 1; return 1;
        case 0x304:
            raster->blend = (raster->blend & ~NV10_CELSIUS_BLEND_ENABLE) |
                            ((data & 1) ? NV10_CELSIUS_BLEND_ENABLE : 0);
            return 1;
        case 0x308: raster->cull_enable = data & 1; return 1;
        case 0x30c: raster->depth_enable = data & 1; return 1;
        case 0x310: raster->dither = data & 1; return 1;
        case 0x314: raster->lighting = data & 1; return 1;
        case 0x318:
        case 0x31c:
        case 0x320:
        case 0x324:
        case 0x328:
        case 0x32c:
        case 0x330:
        case 0x334:
        case 0x338: {
            const unsigned bit = (method - 0x318) >> 2;
            raster->raster_enables = (raster->raster_enables & ~(1u << bit)) | ((data & 1) << bit);
            return 1;
        }
        case 0x33c: raster->alpha_func = data; return 1;
        case 0x340: raster->alpha_ref = data & 0xff; return 1;
        case 0x344:
        case 0x348: {
            const unsigned shift = method - 0x340;
            raster->blend = (raster->blend & ~(15u << shift)) | (nv10_celsius_blend_factor(data) << shift);
            return 1;
        }
        case 0x34c: raster->blend_color = data; return 1;
        case 0x350: {
            static const uint8_t equations[] = { NV10_CELSIUS_BLEND_ADD, 3, 4, 7, 0, 1 };
            const unsigned index = data - 0x8006;
            raster->blend = (raster->blend & ~7u) | (index < sizeof(equations) ? equations[index] : 7);
            return 1;
        }
        case 0x354: raster->depth_func = data; return 1;
        case 0x358: raster->color_mask = data & 0x01010101; return 1;
        case 0x35c: raster->depth_write = data & 1; return 1;
        case 0x37c: raster->shade_model = data; return 1;
        case 0x380: raster->line_width = data & 0xff; return 1;
        case 0x384:
        case 0x388:
            raster->polygon_offset[(method - 0x384) >> 2] = data;
            return 1;
        case 0x38c:
        case 0x390:
            raster->polygon_mode[(method - 0x38c) >> 2] = data;
            return 1;
        case 0x394:
        case 0x398:
            raster->depth_range[(method - 0x394) >> 2] = data;
            return 1;
        case 0x39c: raster->cull_face = data; return 1;
        case 0x3a0: raster->front_face = data; return 1;
        case 0x3a4: raster->normalize = data & 1; return 1;
        case 0x3b8: raster->specular = data & 1; return 1;
        case 0x3bc: raster->lights = data & 0xffff; return 1;
        case 0x3e0:
        case 0x3e4:
            raster->texture_matrix_enable[(method - 0x3e0) >> 2] = data & 1;
            return 1;
        case 0x3e8: raster->tl_mode = data & 7; return 1;
        case 0x3ec:
            if (celsius->primitive || data >= 0x200)
                return 0;
            raster->point_size = data;
            return 1;
        case 0x3f0:
            if (data >= 4 || celsius->primitive)
                return 0;
            celsius->raster_control = data;
            return 1;
        case 0x3f4:
            if (data > 1)
                return 0;
            raster->provoking_vertex = data;
            return 1;
        case 0xc6c: celsius->vertex.color = data; return 1;
        case 0xc8c: celsius->vertex.secondary = data; return 1;
        case 0xce0: celsius->vertex.fog = data; return 1;
        case 0xce4: celsius->vertex.weight = data; return 1;
        case 0xcec: celsius->edge_flag = data & 1; return 1;
        case 0xcf0:
            return data == 0;
        case 0xcf4:
            return !celsius->primitive;
        case 0xcf8:
        case 0xcfc:
            celsius->transform_latch = data;
            return 1;
        case 0xdfc:
        case 0x10fc:
        case 0x13fc:
        case 0x17fc:
            if (data > NV10_PRIMITIVE_POLYGON)
                return 0;
            if (!data && celsius->primitive == NV10_PRIMITIVE_LINE_LOOP && celsius->vertex_count == 2) {
                celsius->assembly[1] = celsius->assembly[2];
                if (!nv10_graph_draw_primitive(d, subchannel, celsius, celsius->assembly, 2))
                    return 0;
            }
            celsius->primitive = data;
            celsius->pipe_vertex_state &= ~0x70000000u;
            celsius->vertex_count = celsius->odd_triangle = celsius->inline_words = 0;
            return 1;
        default:
            return 0;
    }
}

static nv10_celsius_t *
nv10_celsius_current(nv_t *d)
{
    const unsigned channel = (d->graph.ctx_user >> 24) & d->channel_mask;
    return &d->graph.celsius[channel];
}

static uint32_t *
nv10_celsius_texture_register(nv_t *d, uint32_t addr, uint32_t *mask)
{
    nv10_celsius_texture_t *texture = &nv10_celsius_current(d)->raster.texture[(addr >> 2) & 1];
    return nv10_celsius_texture_word(texture, (addr - 0xe00) >> 3, mask);
}

static uint32_t *
nv10_celsius_pipe_word(nv_t *d)
{
    nv10_celsius_t *celsius = nv10_celsius_current(d);
    const unsigned address = d->graph.pipe_address;
    if (address < 0x40) {
        const unsigned attribute = address >> 3;
        return address & 4 ? &celsius->vertex_format[attribute] : &celsius->vertex_offset[attribute];
    }
    if (address == 0x40)
        return &celsius->primitive;
    if (address == 0x44)
        return &celsius->edge_flag;
    if (address == 0x48)
        return &celsius->pipe_vertex_control;
    if (address == 0x4c)
        return &celsius->pipe_vertex_state;
    if (address == 0x653c)
        return &celsius->pipe_vertex_components;
    if (address >= 0x6640 && address < 0x66c0 && (address & 0xf) < 12)
        return &celsius->raster.light[(address - 0x6640) >> 4].position[(address & 0xf) >> 2];
    if (address >= 0x6830 && address < 0x6a6c && (address - 0x6830) % 0x50 < 12)
        return &celsius->raster.light[(address - 0x6830) / 0x50].half_vector[(address & 0xf) >> 2];
    if (address == 0x6c10)
        return &celsius->raster.light_range_scale;
    if (address >= 0x7030 && address <= 0x70a0 && !(address & 0xf))
        return &celsius->raster.light[(address - 0x7030) >> 4].local_range;
    if (address >= 0x6740 && address < 0x6750)
        return &celsius->eye_position[(address - 0x6740) >> 2];
    if (address >= 0x6780 && address < 0x6790)
        return &celsius->raster.fog_plane[(address - 0x6780) >> 2];
    if (address >= 0x6790 && address < 0x67a0)
        return &celsius->raster.viewport_translate[(address - 0x6790) >> 2];
    if (address >= 0x6a80 && address < 0x6a8c)
        return &celsius->raster.distant_eye[(address - 0x6a80) >> 2];
    return NULL;
}

static uint32_t *
nv10_celsius_clip_word(nv_t *d, uint32_t addr, uint32_t *mask)
{
    // Celsius 0200h/0204h keep the target clip here: X and Y minimum, then maximum.
    const unsigned field = (addr - 0x550) >> 2;
    *mask = field < 2 ? 0xffff : 0x3ffff;
    return (uint32_t *) &nv10_celsius_current(d)->target_clip[field];
}

/* PGRAPH registers that hold Celsius state: the target clip, the texture,
   combiner and blend words, the DMA objects and the pipe window.
   `completes` is set when the access reads the register's last byte. */
uint32_t
nv10_celsius_register_read(nv_t *d, uint32_t addr, int completes)
{
    uint32_t mask;
    if (addr >= 0x550 && addr < 0x560)
        return *nv10_celsius_clip_word(d, addr, &mask);
    if (addr >= 0xe00 && addr < 0xe40)
        return *nv10_celsius_texture_register(d, addr, &mask);
    if (addr >= 0xe40 && addr < 0xe70)
        return *nv10_celsius_combiner_word(&nv10_celsius_current(d)->raster.combiner,
                                           (addr - 0xe40) >> 2, &mask);
    switch (addr) {
        case 0xe80: return nv10_celsius_current(d)->raster.blend;
        case 0xe84: return nv10_celsius_current(d)->raster.blend_color;
        case NV10_PGRAPH_CELSIUS_DMA: {
            const nv10_celsius_t *state = nv10_celsius_current(d);
            return state->vertex_dma | ((uint32_t) state->state_dma << 16);
        }
        case NV10_PGRAPH_PIPE_ADDRESS: return d->graph.pipe_address;
        case NV10_PGRAPH_PIPE_DATA: {
            const uint32_t *word = nv10_celsius_pipe_word(d);
            const uint32_t value = word ? *word : 0;
            if (completes)
                d->graph.pipe_address += 4;
            return value;
        }
        default: return 0;
    }
}

void
nv10_celsius_register_write(nv_t *d, uint32_t addr, uint32_t value)
{
    nv_graph_t *graph = &d->graph;
    uint32_t mask;
    if (addr >= 0x550 && addr < 0x560) {
        uint32_t *word = nv10_celsius_clip_word(d, addr, &mask);
        *word = value & mask;
        return;
    }
    if (addr >= 0xe00 && addr < 0xe40) {
        uint32_t *reg = nv10_celsius_texture_register(d, addr, &mask);
        *reg = value & mask;
        return;
    }
    if (addr >= 0xe40 && addr < 0xe70) {
        gfx3d_register_combiner_t *combiner = &nv10_celsius_current(d)->raster.combiner;
        uint32_t *reg = nv10_celsius_combiner_word(combiner, (addr - 0xe40) >> 2, &mask);
        *reg = value & mask;
        if (*reg)
            combiner->enabled = 1;
        return;
    }
    switch (addr) {
        case 0xe80:
            nv10_celsius_current(d)->raster.blend = value & (d->chip->chipset >= 0x15 ? 0x1ffff : 0xfff);
            return;
        case 0xe84:
            nv10_celsius_current(d)->raster.blend_color = value;
            return;
        case NV10_PGRAPH_CELSIUS_DMA: {
            nv10_celsius_t *state = nv10_celsius_current(d);
            state->vertex_dma = value & 0xffff;
            state->state_dma = value >> 16;
            return;
        }
        case NV10_PGRAPH_PIPE_ADDRESS:
            graph->pipe_address = value & ~3u;
            return;
        case NV10_PGRAPH_PIPE_DATA: {
            uint32_t *word = nv10_celsius_pipe_word(d);
            if (word)
                *word = value;
            if (graph->pipe_address < 0x40 && (graph->pipe_address & 4))
                nv10_celsius_vertex_layout(nv10_celsius_current(d));
            graph->pipe_address += 4;
            return;
        }
        default: return;
    }
}

const nv_class_t nv10_celsius_class = {
    .id       = 0x56,
    .rules    = NV_CLASS_NOTIFY_DMA | NV_CLASS_CELSIUS,
    .gpu_safe = { 0x18c, 0x190 },
    .software = { { 0x72c, 0x734 }, { 0x1638, 0x1644 } },
    .method   = nv10_celsius_method
};

const nv_class_t nv15_celsius_class = {
    .id        = 0x96,
    .flip_base = 20,
    .rules     = NV_CLASS_NOTIFY_DMA | NV_CLASS_CELSIUS,
    .gpu_safe  = { 0x18c, 0x190 },
    .software  = { { 0x72c, 0x734 }, { 0x1638, 0x1644 } },
    .method    = nv10_celsius_method
};
