/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA NV4 to NV15 PGRAPH: registers, context, traps and
 *          dispatch.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <86box/86box.h>
#include <86box/timer.h>
#include "vid_nv.h"

static unsigned
nv4_graph_subchannel(const nv_graph_t *graph)
{
    return (graph->ctx_user >> 13) & 7;
}

/* The context cache entry of `subchannel`. */
uint32_t *
nv_pgraph_context(nv_t *d, unsigned subchannel)
{
    return d->graph.context[subchannel];
}

/* The context words of the object bound to `subchannel`. */
uint32_t *
nv_pgraph_object(nv_t *d, unsigned subchannel)
{
    nv_graph_t *graph = &d->graph;
    if (d->chip->graph_current_object && subchannel == nv4_graph_subchannel(graph))
        return graph->current;
    return graph->context[subchannel];
}

/* Completes the armed notifier: writes its record where its DMA object takes it, disarms it, and with
   WRITE_AND_AWAKEN raises NOTIFY. */
static void
nv4_graph_complete_notify(nv_t *d, const nv_notifier_t *notifier)
{
    nv_graph_t *graph = &d->graph;
    nv_pgraph_settle(d);
    if (notifier->stored) {
        nv_dma_store_notifier(d, notifier, 0);
        if (!notifier->target)
            nv_gfx3d_written(d, 0, d->svga.vram_mask + 1);
    }
    if (graph->notify & NV4_NOTIFY_AWAKEN) {
        graph->source |= NV4_PGRAPH_NOTIFICATION;
        graph->intr |= NV4_PGRAPH_NOTIFY;
    }
    graph->notify &= ~NV4_NOTIFY_ARMED;
}

/* The NV10 family's alternative class IDs (envytools' nv04_pgraph_prep_mthd and nvhw/pgraph_class.c): with DEBUG_3
   bit 16 set, the second ID of each pair is the class, else the first. The ID not selected takes no methods, as a
   class the chip lacks: envytools gives it no class behaviour, and its method tests send the selected ID (inferred). */
static const uint8_t nv10_alt_classes[][2] = {
    { 0x56, 0x85 },
    { 0x62, 0x82 },
    { 0x63, 0x67 },
    { 0x89, 0x87 },
    { 0x7b, 0x79 }
};

/* The class ID whose class an object of class `id` is: the first of an alternative pair for the second. */
static unsigned
nv_pgraph_class_id(const nv_t *d, unsigned id)
{
    if (d->chip->graph_alt_classes && (d->graph.debug[3] & NV10_PGRAPH_DEBUG_3_ALT_CLASSES)) {
        for (unsigned i = 0; i < sizeof(nv10_alt_classes) / sizeof(nv10_alt_classes[0]); i++)
            if (id == nv10_alt_classes[i][1])
                return nv10_alt_classes[i][0];
    }
    return id;
}

/* How PGRAPH takes `method` of an object of class `id`, which is `cls` on the chip: a method the class's list lacks is
   illegal, and the DEBUG_3 bit of a gated kind must be set (envytools' ClassInvalidTests and the is_valid_mthd of its
   method tests). A class the chip lacks takes NOP alone. */
static int
nv_pgraph_method_kind(const nv_t *d, unsigned id, const nv_class_t *cls, unsigned method)
{
    static const uint32_t gates[] = {
        [NV_METHOD_CONTEXT]   = NV5_PGRAPH_DEBUG_3_CTX_METHODS,
        [NV_METHOD_OPERATION] = NV5_PGRAPH_DEBUG_3_OP_METHODS,
        [NV_METHOD_CLIP]      = NV5_PGRAPH_DEBUG_3_SURF3D_CLIP_METHODS,
        [NV_METHOD_PERFMON]   = NV10_PGRAPH_DEBUG_3_PM_TRIGGER,
        [NV_METHOD_PATCH]     = 0
    };
    if (cls->rules & NV_CLASS_ABSENT)
        return method == NV4_GRAPH_NOP ? NV_METHOD_HARDWARE : NV_METHOD_ILLEGAL;
    if (!d->chip->graph_methods)
        return NV_METHOD_HARDWARE;
    const nv_method_list_t *list = &d->chip->graph_methods[nv_pgraph_class_id(d, id)];
    if (!list->count)
        return NV_METHOD_HARDWARE;
    unsigned low = 0, high = list->count;
    while (low < high) {
        const unsigned           middle = (low + high) / 2;
        const nv_method_range_t *range  = &list->ranges[middle];
        if (method < range->first)
            high = middle;
        else if (method > range->last)
            low = middle + 1;
        else
            return (gates[range->kind] && !(d->graph.debug[3] & gates[range->kind])) ? NV_METHOD_ILLEGAL : range->kind;
    }
    return NV_METHOD_ILLEGAL;
}

/* Whether the bound object traps `method`: on the NV10 family, its word 3 (TRAPS) has the method's trap bit set
   (envytools' hwtest MthdTest::mutate). */
static int
nv_pgraph_trapped(nv_t *d, unsigned id, unsigned subchannel, unsigned method)
{
    const uint32_t traps = d->chip->graph_traps ? nv_pgraph_object(d, subchannel)[4] : 0;
    if (!traps)
        return 0;
    const nv_trap_list_t *list = &d->chip->graph_traps[nv_pgraph_class_id(d, id)];
    for (unsigned i = 0; i < list->count; i++) {
        const nv_method_trap_t *trap = &list->traps[i];
        if (method >= trap->first && method <= trap->last && !((method - trap->first) % trap->stride))
            return (traps >> trap->bit) & 1;
    }
    return 0;
}

static int
nv4_graph_trap_address(const nv_t *d, unsigned channel, uint32_t entry)
{
    return (channel << d->chip->graph_trap_channel_shift) | (((entry >> 13) & 7) << d->chip->graph_trap_subchannel_shift) | (entry & 0x1ffc);
}

/* An error, as envytools' nv04_pgraph_blowup: NSOURCE takes `source` and NSTATUS its kind, the chip's error interrupt
   is raised and FIFO access goes off until the driver turns it on again; the method is taken. NV4_TRACE logs it. */
void
nv_pgraph_error(nv_t *d, uint32_t source)
{
    nv_graph_t *graph = &d->graph;
    if (d->trace_errors)
        pclog("NV4 PGRAPH ERROR nsource=%08x addr=%08x data=%08x\n", source, graph->trap_addr, graph->trap_data);
    graph->source |= source;
    // NSTATUS by NSOURCE, as envytools' nv04_pgraph_blowup sets it.
    graph->status |= ((source & (NV4_PGRAPH_DOUBLE_NOTIFY | NV4_PGRAPH_NOTIFY_IN_USE) ? NV4_PGRAPH_STATE_IN_USE : 0) | (source & (NV4_PGRAPH_STATE_INVALID | NV4_PGRAPH_PATCH_EXCEPTION | NV4_PGRAPH_FORMAT_EXCEPTION | NV4_PGRAPH_METHOD_CNT) ? NV4_PGRAPH_INVALID_STATE : 0) | (source & NV4_PGRAPH_DATA_ERROR ? NV4_PGRAPH_BAD_ARGUMENT : 0) |
                      // LIMIT_COLOR's as nouveau logs it on NV25, NV31 and G71 blits
                      (source & (NV4_PGRAPH_ILLEGAL_METHOD | NV4_PGRAPH_LIMIT_COLOR) ? NV4_PGRAPH_PROTECTION_FAULT : 0) |
                      // INVALID_STATE on the NV10 family, whose NSTATUS sits higher
                      (source & NV4_PGRAPH_PROTECTION_ERROR ? (d->chip->graph_nstatus_shift ? NV4_PGRAPH_INVALID_STATE : NV4_PGRAPH_PROTECTION_FAULT) : 0))
        << d->chip->graph_nstatus_shift;
    graph->intr |= d->chip->graph_error_intr;
    graph->access = 0;
}

/* A method the chip leaves to the driver, as envytools' nv04_pgraph_missing_hw: PGRAPH_INTR bit 4 and FIFO access
   off; the method is taken without running. NV4_TRACE logs it. */
void
nv_pgraph_missing_hw(nv_t *d)
{
    if (d->trace_errors)
        pclog("NV4 PGRAPH MISSING_HW addr=%08x data=%08x\n", d->graph.trap_addr, d->graph.trap_data);
    d->graph.intr |= NV4_PGRAPH_MISSING_HW;
    d->graph.access = 0;
}

/* A method's value is not one it takes: DATA_ERROR with DEBUG_3 bit 20 set; without, PGRAPH takes it as it is
   (envytools' MthdTest::mutate and the is_valid_val of its method tests). */
void
nv_pgraph_data_error(nv_t *d)
{
    if (d->graph.debug[3] & NV4_PGRAPH_DEBUG_3_DATA_CHECK)
        nv_pgraph_error(d, NV4_PGRAPH_DATA_ERROR);
}

/* `valid`, or else a data error: whether PGRAPH goes on to store the value (envytools: an emulate_mthd that checks
   NSOURCE's DATA_ERROR bit). */
int
nv_pgraph_data_valid(nv_t *d, int valid)
{
    if (!valid)
        nv_pgraph_data_error(d);
    return !(d->graph.source & NV4_PGRAPH_DATA_ERROR);
}

/* A method arrived without the state it needs: STATE_INVALID under the chip's DEBUG_3 check bit (envytools'
   pgraph_state_error); without, PGRAPH takes it. */
void
nv_pgraph_state_error(nv_t *d)
{
    if (d->graph.debug[3] & d->chip->graph_state_check)
        nv_pgraph_error(d, NV4_PGRAPH_STATE_INVALID);
}

/* NOTIFY (envytools' MthdNotify): a value above 1 is a data error, a NOTIFY while one is armed raises DOUBLE_NOTIFY,
   and one without a notifier DMA object is a state error. Unless the value raised DATA_ERROR, the value's bits PGRAPH
   takes arm the notifier below 2 and disarm it above, and bit 0 asks for the interrupt. */
static void
nv_pgraph_notify(nv_t *d, unsigned subchannel, uint32_t data)
{
    nv_graph_t    *graph = &d->graph;
    const uint32_t value = data & d->chip->graph_notify_values;
    if (data > 1)
        nv_pgraph_data_error(d);
    if (graph->notify & NV4_NOTIFY_ARMED)
        nv_pgraph_error(d, NV4_PGRAPH_DOUBLE_NOTIFY);
    if (!(nv_pgraph_object(d, subchannel)[1] >> 16))
        nv_pgraph_state_error(d);
    if (graph->source & NV4_PGRAPH_DATA_ERROR)
        return;
    graph->notify = (graph->notify & ~(NV4_NOTIFY_ARMED | NV4_NOTIFY_AWAKEN)) | (value < 2 ? NV4_NOTIFY_ARMED : 0) | (value & 1 ? NV4_NOTIFY_AWAKEN : 0);
}

/* A Celsius warning (envytools' MthdTest::warn): the method is taken without effect, and NOTIFY bits 30:28 keep the
   first warning's code until software clears them: 1 a value the method does not take, 2 one out of range, 4 a
   state method inside a primitive. An armed report completes as a notifier does: it disarms, and if WARNING 2 asked
   for the interrupt NOTIFY rises with NSOURCE NOTIFICATION. envytools tests warnings only with the report disarmed;
   the resource managers take the interrupt as a notification with NOTIFY bits 16 and 20 clear. */
void
nv_pgraph_warning(nv_t *d, unsigned code)
{
    nv_graph_t *graph = &d->graph;
    if (!(graph->notify & NV10_NOTIFY_WARNING))
        graph->notify |= (code << NV10_NOTIFY_WARNING_SHIFT) & NV10_NOTIFY_WARNING;
    if (!(graph->notify & NV10_NOTIFY_WARNING_ARMED))
        return;
    graph->notify &= ~NV10_NOTIFY_WARNING_ARMED;
    if (graph->notify & NV10_NOTIFY_WARNING_AWAKEN) {
        graph->source |= NV4_PGRAPH_NOTIFICATION;
        graph->intr |= NV4_PGRAPH_NOTIFY;
    }
}

/* WARNING (envytools' MthdWarning): 0-2, else a data error; without a notifier DMA object a state error. Unless the
   value raised DATA_ERROR, 1 and 2 arm the warning report, 2 asks for its interrupt, and the warning code clears. */
void
nv_pgraph_warning_method(nv_t *d, unsigned subchannel, uint32_t data)
{
    nv_graph_t *graph = &d->graph;
    const int   valid = nv_pgraph_data_valid(d, data < 3);
    if (!(nv_pgraph_object(d, subchannel)[1] >> 16))
        nv_pgraph_state_error(d);
    if (!valid)
        return;
    graph->notify = (graph->notify & ~(NV10_NOTIFY_WARNING_ARMED | NV10_NOTIFY_WARNING_AWAKEN | NV10_NOTIFY_WARNING)) | ((data & 3) ? NV10_NOTIFY_WARNING_ARMED : 0) | ((data & 3) == 2 ? NV10_NOTIFY_WARNING_AWAKEN : 0);
}

/* Whether the object on `subchannel`, of class `class_id` (`cls`), may run a 3D method (envytools'
   pgraph_state3d_ok): with DEBUG_3 bit 27 set, a 3D class runs only while STATE3D names its instance as owner (IV,
   bit 24) or, with DEBUG_3 bit 13 clear, carries the class's flag: 48h's bit 28, 54h's and 94h's D5 (29), 55h's and
   95h's D6 (30). Where STATE3D has CV (bit 25, NV15), DEBUG_3 bit 9 asks CV and the owning channel instead. 48h is a
   3D class where STATE3D keeps bit 28 (NV10). */
static int
nv10_state3d_owned(nv_t *d, unsigned channel, unsigned subchannel, unsigned class_id, const nv_class_t *cls)
{
    const nv_graph_t *graph = &d->graph;
    const uint32_t    mask  = d->chip->graph_state3d_mask;
    if (!mask || !(graph->debug[3] & NV10_PGRAPH_DEBUG_3_STATE3D_CHECK))
        return 1;
    const unsigned id   = nv_pgraph_class_id(d, class_id);
    const uint32_t flag = (id == 0x48 && (mask & 0x10000000u)) ? 0x10000000u : (id == 0x54 || id == 0x94) ? 0x20000000u
        : (id == 0x55 || id == 0x95)                                                                      ? 0x40000000u
                                                                                                          : 0;
    if (!flag && !(cls->rules & NV_CLASS_CELSIUS))
        return 1;
    const uint32_t state3d = graph->state3d;
    int            owned   = (state3d & 0x01000000u) && (state3d & 0xffff) == (nv_pgraph_object(d, subchannel)[3] & 0xffff);
    if (flag && !(graph->debug[3] & NV10_PGRAPH_DEBUG_3_STATE3D_INSTANCE))
        owned = (state3d & flag) != 0;
    if ((mask & 0x02000000u) && (graph->debug[3] & NV15_PGRAPH_DEBUG_3_STATE3D_CHANNEL))
        owned = (state3d & 0x02000000u) && ((state3d >> 16) & 0x1f) == (channel & 0x1f);
    return owned;
}

static int nv_pgraph_volatile_reset(nv_t *d, int requested);

/* Runs a method PFIFO hands over, or says it waits. `gated`: it waits for FIFO access, as CACHE1's and the staged
   method do; CACHE0's does not (vid_nv_pfifo.c). */
int
nv_pgraph_method(nv_t *d, unsigned channel, uint32_t entry, uint32_t data, int gated)
{
    nv_graph_t *graph = &d->graph;
    if (!nv_pgraph_held_continues(d, channel, entry))
        nv_pgraph_settle(d);
    if (!nv_pmc_enabled(d, NV4_PGRAPH_ENABLE) || (gated && !graph->access) || graph->intr || graph->notify_deferred)
        return 0;

    graph->trap_addr = nv4_graph_trap_address(d, channel, entry);
    graph->trap_data = data;
    // The NV10 family traps the staged high data word too (envytools' nv04_pgraph_mthd: trap_data[1]).
    if (d->chip->graph_fifo_stage)
        graph->trap_data_high = graph->saved_words[(NV10_PGRAPH_FFINTFC_ST2_DH - NV4_PGRAPH_SAVED_BASE) >> 2];
    const unsigned subchannel = (entry >> 13) & 7;
    if (!nv_pgraph_loaded(d) || nv_pgraph_channel(d) != channel) {
        graph->intr |= NV4_PGRAPH_CONTEXT_SWITCH;
        graph->access = 0;
        if (d->trace)
            pclog("NV4 PGRAPH CONTEXT SWITCH addr=%08x data=%08x\n", graph->trap_addr, data);
        return 0;
    }
    const unsigned method          = entry & 0x1ffc;
    const int      complete_notify = (graph->notify & NV4_NOTIFY_ARMED) && method && method != NV3_GRAPH_NOTIFY && method != NV4_GRAPH_DMA_NOTIFY;
    nv_notifier_t  notifier;
    int            handled;
    if (complete_notify) {
        nv_gfx3d_flush(d);
        // PGRAPH writes the record once it is idle. A notifier DMA object that cannot take it, or none (NOTIFY's
        // state check off), gets no record: envytools leaves such a completion untested.
        if (timer_is_enabled(&d->graph_event))
            return 0;
        nv_dma_notifier_address(d, nv_pgraph_object(d, subchannel)[1] >> 16, 0, &notifier);
    }
    const int         notify_method = method == NV3_GRAPH_NOTIFY || method == NV4_GRAPH_NOP;
    const unsigned    class_id      = nv_pgraph_object(d, subchannel)[0] & 0xff;
    const nv_class_t *cls           = nv_pgraph_class(d, class_id);
    const int         celsius       = cls->rules & NV_CLASS_CELSIUS;
    const int         array_read    = celsius && ((method >= NV10_3D_VTXBUF_ELEMENT_U16 && method < NV10_3D_VTXBUF_ELEMENT_U16_END) || (method >= NV10_3D_VTXBUF_ELEMENT_U32 && method < NV10_3D_VTXBUF_ELEMENT_U32_END) || (method >= NV10_3D_VTXBUF_BATCH && method < NV10_3D_VTXBUF_BATCH_END));
    if (nv_gfx3d_active(d) && (method < NV4_GRAPH_CONTEXTS_END || !celsius || array_read)) {
        if (!complete_notify && !notify_method)
            nv_gfx3d_flush(d);
        const int bind = method == 0;
        // Completion synchronizes the notifier's own bytes; CPU and scanout reads synchronize their ranges.
        // Celsius vertex and state DMA binds only read a descriptor through the RAMIN barrier.
        const int gpu_safe = bind || notify_method || array_read || (method >= cls->gpu_safe[0] && method <= cls->gpu_safe[1]);
        if (!nv_gfx3d_deferred(d) || !gpu_safe)
            nv_gfx3d_release(d);
    }
    // An object switch: method 0, or a method of another subchannel. A notifier armed before it is still completed
    // by this method: envytools' method tests start with none armed.
    if (!method || subchannel != nv4_graph_subchannel(graph))
        nv_pgraph_volatile_reset(d, 1);
    const int kind = method ? nv_pgraph_method_kind(d, class_id, cls, method) : NV_METHOD_HARDWARE;
    // A method the object traps is missing hardware like the ones envytools models as missing (MthdTest::mutate).
    const int missing = kind == NV_METHOD_MISSING || (method && nv_pgraph_trapped(d, class_id, subchannel, method));
    // A 3D method of an object not owning STATE3D waits, but for the binds at 180h-1FFh; the driver hands STATE3D over
    // and turns FIFO access back on (envytools' MthdTest::mutate). The object's own bind is not checked.
    if (method && ((method & 0x1f80) != 0x180 || kind == NV_METHOD_ILLEGAL || missing) && !nv10_state3d_owned(d, channel, subchannel, class_id, cls)) {
        graph->intr |= NV10_PGRAPH_STATE3D_INTR;
        graph->access = 0;
        return 0;
    }
    // DATA_CHECK_FORCE_FAIL fails the data check of every method but the bind, a DATA_ERROR under DATA_CHECK; the
    // method still runs, and one that checks its value stores nothing (envytools' hwtest MthdTest::mutate).
    const uint32_t force_fail = NV4_PGRAPH_DEBUG_3_DATA_CHECK | NV4_PGRAPH_DEBUG_3_FORCE_FAIL;
    if (method && !missing && (graph->debug[3] & force_fail) == force_fail)
        nv_pgraph_error(d, NV4_PGRAPH_DATA_ERROR);
    if (method == 0) {
        nv_bind_load(d, subchannel, data);
    } else if (kind == NV_METHOD_ILLEGAL) {
        nv_pgraph_error(d, NV4_PGRAPH_ILLEGAL_METHOD);
        if (d->trace_errors)
            pclog("NV4 PGRAPH ILLEGAL class=%02x channel=%u subchannel=%u method=%04x data=%08x\n", class_id,
                  channel, subchannel, method, data);
    } else if (missing) {
        // envytools' MthdMissing, or a method the object traps.
        nv_pgraph_missing_hw(d);
    } else if (kind == NV_METHOD_PERFMON) {
        // PM_TRIGGER signals the performance counters, which PGRAPH's state does not include (envytools' MthdPmTrigger).
    } else if (kind == NV_METHOD_PATCH) {
        nv4_bind_patch(d, subchannel, data);
    } else if (method == NV3_GRAPH_NOTIFY) {
        nv_pgraph_notify(d, subchannel, data);
    } else if (method == NV4_GRAPH_NOP) {
        // Nop has no work. It still completes an armed notifier. Class 0 is a class the chip lacks like any other
        // (envytools' test_invalid_class), which takes NOP too.
    } else if ((cls->flip_base && method >= NV15_GRAPH_FLIP_SET_READ && method <= NV15_GRAPH_FLIP_WAIT) || ((cls->rules & NV_CLASS_FLIP_HEAD) && method == NV15_GRAPH_FLIP_CRTC_INCR_READ)) {
        if (!nv_surface_flip_method(d, cls->flip_base, method, data))
            return 0;
    } else if (method == NV4_GRAPH_DMA_NOTIFY && (cls->rules & NV_CLASS_NOTIFY_DMA)) {
        nv_bind_dma(d, subchannel, NV_BIND_NOTIFIER, 3, data);
    } else if (method == NV4_GRAPH_DMA_A && (cls->rules & NV_CLASS_DMA_A)) {
        nv_bind_dma(d, subchannel, NV_BIND_DMA_A, 2, data);
    } else if ((cls->rules & NV_CLASS_WAIT_IDLE) && method == NV10_GRAPH_WAIT_FOR_IDLE) {
        // WAIT_FOR_IDLE takes any value (envytools' MthdSync).
        if (timer_is_enabled(&d->graph_event))
            return 0;
    } else if (method == cls->surface2d_method) {
        nv10_bind_surface_2d(d, subchannel, cls->rules & NV_CLASS_SWIZZLED, data);
    } else if (method >= cls->context[0] && method <= cls->context[1]) {
        nv10_bind_context(d, subchannel, cls->context_slots[(method - cls->context[0]) >> 2], data);
    } else if (method == cls->conversion_method || method == cls->operation_method) {
        nv10_bind_operation(d, subchannel,
                            method != cls->operation_method ? 0 : (cls->rules & NV_CLASS_NV1_STYLE) ? 3
                                                                                                    : 6,
                            data);
    } else if ((handled = cls->method ? cls->method(d, cls, channel, subchannel, method, data) : 0) < 0) {
        return 0;
    } else if (!handled && !nv_ctx_2d_format(d, cls, subchannel, method, data)) {
        if (d->trace_errors && !d->trace_method_blocked) {
            pclog("NV4 PGRAPH BLOCKED class=%02x channel=%u subchannel=%u method=%04x data=%08x "
                  "context=%08x/%08x/%08x surface=%08x valid=%08x type=%08x\n",
                  class_id, channel, subchannel, method, data, nv_pgraph_object(d, subchannel)[0],
                  nv_pgraph_object(d, subchannel)[1], nv_pgraph_object(d, subchannel)[2], nv_surface_formats(d),
                  graph->context_valid, nv_surface_type(d));
            if (cls->report)
                cls->report(d, channel, subchannel, method);
            d->trace_method_blocked = 1;
        }
        return 0;
    }
    d->trace_method_blocked = 0;
    if (!d->chip->graph_current_object || !method || subchannel != nv4_graph_subchannel(graph))
        memcpy(graph->current, graph->context[subchannel], sizeof(graph->current));
    graph->ctx_user = (graph->ctx_user & ~0xe000u) | (subchannel << 13);
    if (complete_notify && !graph->intr) {
        nv_gfx3d_flush(d);
        if (timer_is_enabled(&d->graph_event)) {
            graph->deferred_notifier = notifier;
            graph->notify_deferred   = 1;
        } else
            nv4_graph_complete_notify(d, &notifier);
    }
    return 1;
}

/* Runs the method held in the FIFO stage, if any, and says whether one was held. */
int
nv10_pgraph_run_stage(nv_t *d)
{
    nv_graph_t *graph = &d->graph;
    if (!(graph->fifo_stage_method & NV10_PGRAPH_FIFO_STAGE_VALID))
        return 0;
    const unsigned channel    = (graph->fifo_stage_method >> 20) & d->channel_mask;
    const unsigned subchannel = (graph->fifo_stage_method >> 16) & 7;
    const uint32_t entry      = (subchannel << 13) | (graph->fifo_stage_method & 0x1ffc);
    // Stage 2 already contains a resolved method and bypasses the PFIFO puller.
    if (nv_pgraph_method(d, channel, entry, graph->fifo_stage_data, 1))
        graph->fifo_stage_method &= ~NV10_PGRAPH_FIFO_STAGE_VALID;
    return 1;
}

int
nv_pgraph_notify_armed(const nv_t *d)
{
    return (d->graph.notify & NV4_NOTIFY_ARMED) != 0;
}

/* Whether a FIFO entry is an inline vertex word for a Celsius object. */
int
nv10_pgraph_inline_vertex(nv_t *d, uint32_t entry)
{
    const unsigned subchannel = (entry >> 13) & 7;
    return (entry & 0x1ffc) >= NV10_3D_VTXBUF_DATA && (nv_pgraph_class(d, nv_pgraph_object(d, subchannel)[0] & 0xff)->rules & NV_CLASS_CELSIUS);
}

/* PGRAPH's state at reset: zero, but the surfaces' limits. */
static void
nv_pgraph_reset_state(nv_t *d)
{
    memset(&d->graph, 0, sizeof(d->graph));
    for (unsigned i = 0; i < 6; i++)
        d->graph.surface.limit[i] = d->chip->graph_surface_limit_reset;
    d->graph.access = d->chip->graph_fifo_access_reset;
}

void
nv_pgraph_reset(nv_t *d)
{
    timer_disable(&d->graph_event);
    nv_pgraph_reset_state(d);
    nv10_pfb_clear_graph_map(d);
    d->trace_method_blocked = 0;
}

int
nv_pgraph_pending(const nv_t *d)
{
    return (d->graph.intr & d->graph.intr_enable) != 0;
}

void
nv_pgraph_finish_work(void *priv)
{
    nv_t *d = priv;
    if (d->graph.notify_deferred) {
        d->graph.notify_deferred = 0;
        nv4_graph_complete_notify(d, &d->graph.deferred_notifier);
    }
    nv_pfifo_service(d);
}

static void
nv4_graph_add_block(nv_t *d, uint16_t first, uint16_t last, nv_register_read_fn read, nv_register_write_fn write)
{
    nv_register_block_t *block = &d->graph_blocks[d->graph_block_count++];
    block->first               = first;
    block->last                = last;
    block->read                = read;
    block->write               = write;
}

/* Classes the model lacks: NOP, NOTIFY and method 0 only. */
static const nv_class_t nv4_graph_no_class = { 0 };

/* Classes the chip lacks. */
static const nv_class_t nv_graph_absent_class = { .rules = NV_CLASS_ABSENT };

/* The class an object of class `id` is, under the chip's class numbering. */
const nv_class_t *
nv_pgraph_class(const nv_t *d, unsigned id)
{
    if (d->chip->graph_alt_classes) {
        const unsigned alt = (d->graph.debug[3] & NV10_PGRAPH_DEBUG_3_ALT_CLASSES) != 0;
        for (unsigned i = 0; i < sizeof(nv10_alt_classes) / sizeof(nv10_alt_classes[0]); i++) {
            if (id == nv10_alt_classes[i][alt])
                return d->classes[nv10_alt_classes[i][0]];
            if (id == nv10_alt_classes[i][!alt])
                return &nv_graph_absent_class;
        }
    }
    return d->classes[id];
}

/* Whether the chip has class `id`. */
static int
nv_pgraph_has_class(const nv_chip_t *chip, unsigned id)
{
    if (!chip->graph_hw_classes)
        return 1;
    for (const uint8_t *cls = chip->graph_hw_classes; *cls; cls++)
        if (*cls == id)
            return 1;
    return 0;
}

/* Maps class IDs to the chip's classes and lists the PGRAPH register
   blocks other modules own: their ranges do not overlap. */
void
nv_pgraph_init(nv_t *d)
{
    nv_pgraph_reset_state(d);
    for (unsigned i = 0; i < 256; i++)
        d->classes[i] = nv_pgraph_has_class(d->chip, i) ? &nv4_graph_no_class : &nv_graph_absent_class;
    for (const nv_class_t *const *cls = d->chip->classes; *cls; cls++)
        d->classes[(*cls)->id] = *cls;

    const uint16_t dma_pitch = d->chip->graph_dma_pitch;
    const uint16_t status    = d->chip->graph_status;
    nv4_graph_add_block(d, 0x400, 0x504, nv_xy_register_read, nv_xy_register_write);
    nv4_graph_add_block(d, 0x50c, 0x530, nv_xy_register_read, nv_xy_register_write);
    nv4_graph_add_block(d, 0x53c, 0x548, nv_ctx_register_read, nv_ctx_register_write);
    nv4_graph_add_block(d, 0x560, 0x56c, nv_ctx_register_read, nv_ctx_register_write);
    nv4_graph_add_block(d, 0x570, 0x574, nv_xy_register_read, nv_xy_register_write);
    nv4_graph_add_block(d, NV4_PGRAPH_MISC32_1, NV4_PGRAPH_MISC32_END - 4, nv_xy_register_read, nv_xy_register_write);
    nv4_graph_add_block(d, 0x600, 0x60c, nv_ctx_register_read, nv_ctx_register_write);
    nv4_graph_add_block(d, 0x640, 0x6a0, nv_surface_register_read, nv_surface_register_write);
    nv4_graph_add_block(d, 0x724, 0x724, nv_surface_register_read, nv_surface_register_write);
    nv4_graph_add_block(d, status, status, nv_surface_register_read, nv_surface_register_write);
    nv4_graph_add_block(d, 0x800, 0x814, nv_ctx_register_read, nv_ctx_register_write);
    nv4_graph_add_block(d, 0x828, 0x830, nv_ctx_register_read, nv_ctx_register_write);
    nv4_graph_add_block(d, 0x900, 0x9ff, nv_ctx_register_read, nv_ctx_register_write);
    nv4_graph_add_block(d, dma_pitch, dma_pitch + 8, nv_m2mf_register_read, nv_m2mf_register_write);
    nv4_graph_add_block(d, 0x1000, 0x100f, nv_m2mf_register_read, nv_m2mf_register_write);
    if (d->chip->tiling)
        nv4_graph_add_block(d, NV10_PGRAPH_TILE_BASE, NV10_PGRAPH_TILE_BASE + NV10_TILE_COUNT * 16 - 1,
                            nv10_pfb_graph_tile_read, nv10_pfb_graph_tile_write);
    if (!d->chip->celsius) {
        /* the TNT family's Direct3D registers */
        nv4_graph_add_block(d, 0x590, 0x59c, nv4_d3d_register_read, nv4_d3d_register_write);
        nv4_graph_add_block(d, 0x5a8, 0x5b4, nv4_d3d_register_read, nv4_d3d_register_write);
        nv4_graph_add_block(d, 0x5c0, 0x5e0, nv4_d3d_register_read, nv4_d3d_register_write);
        nv4_graph_add_block(d, 0x818, 0x824, nv4_d3d_register_read, nv4_d3d_register_write);
        nv4_graph_add_block(d, NV4_PGRAPH_D3D_VTX_U, NV4_PGRAPH_D3D_VTX_END - 1, nv4_d3d_register_read,
                            nv4_d3d_register_write);
        return;
    }
    nv4_graph_add_block(d, 0x550, 0x55f, nv10_celsius_register_read, nv10_celsius_register_write);
    nv4_graph_add_block(d, NV10_PGRAPH_TEX_OFFSET, NV10_PGRAPH_BUNDLE_END - 1, nv10_celsius_register_read,
                        nv10_celsius_register_write);
    /* the window clip, XFMODE0 and 1, GLOBALSTATE0 and 1 and the pipe window */
    nv4_graph_add_block(d, NV10_PGRAPH_WINDOW_CLIP, NV10_PGRAPH_PIPE_DATA + 3, nv10_celsius_register_read,
                        nv10_celsius_register_write);
}

static const nv_register_block_t *
nv4_graph_block(const nv_t *d, uint32_t addr)
{
    for (unsigned i = 0; i < d->graph_block_count; i++) {
        const nv_register_block_t *block = &d->graph_blocks[i];
        if (addr >= block->first && addr <= block->last)
            return block;
    }
    return NULL;
}

/* Words with no behaviour of their own, and the bits each keeps (envytools' hwtest pgraph_state.cc,
   pgraph_vstate_regs and pgraph_dma_nv4_regs): context words that only the drivers' channel save and restore use
   (NVIDIA's resource managers read each one on save and write it back on restore), and state the model does not run.
   The vertex RAM, XY_A to XY_D, the clip statuses, MISC24 and MISC32 are the XY module's, the clips the context
   module's and DMA_PITCH, DVD_FORMAT and SIFM_MODE the M2MF module's. */
static const nv_graph_saved_t nv_graph_saved_common[] = {
    { 0x534, 0x538, 0x0003ffff }, // ABS_ICLIP_XMAX, _YMAX
    { 0x1020, 0x1024, UINT32_MAX }, // M2MF data words
    { 0x1040, 0x1040, 0x0000ffff }, // DMA translation unit A: instance
    { 0x1044, 0x1044, 0xfff33000 }, // flags
    { 0x1048, 0x1048, UINT32_MAX }, // limit
    { 0x104c, 0x104c, 0xfffff002 }, // page entry
    { 0x1050, 0x1050, 0xfffff000 }, // its tag
    { 0x1054, 0x1058, UINT32_MAX }, // adjusted and physical address
    { 0x105c, 0x105c, 0x01ffffff }, // bytes
    { 0x1060, 0x1060, 0x000007ff }, // lines
    { 0x1080, 0x1080, 0x0000ffff }, // unit B, the same
    { 0x1084, 0x1084, 0xfff33000 },
    { 0x1088, 0x1088, UINT32_MAX },
    { 0x108c, 0x108c, 0xfffff002 },
    { 0x1090, 0x1090, 0xfffff000 },
    { 0x1094, 0x1098, UINT32_MAX },
    { 0x109c, 0x109c, 0x01ffffff },
    { 0x10a0, 0x10a0, 0x000007ff },
    { 0 }
};

const nv_graph_saved_t nv4_graph_saved[] = {
    { 0x578, 0x578, 0x1fffffff }, // VALID[1]
    { 0x754, 0x754, 0x000fffff }, // FFINTFC_ST2, the staged method: kept, never run
    { 0x758, 0x758, UINT32_MAX }, // FFINTFC_ST2_DL, its data
    { 0 }
};

const nv_graph_saved_t nv10_graph_saved[] = {
    { 0x578, 0x578, 0xdfffffff }, // VALID[1]
    { 0x588, 0x588, 0x0000ffff }, // DIMX_TEXTURE
    { 0x58c, 0x58c, 0x0001ffff }, // WDIMX_TEXTURE
    { 0x610, 0x610, 0xfffffff0 }, // LIMIT_VIOL_PIX
    { 0x614, 0x614, 0xc7fffff0 },
    { 0x730, 0x73c, 0x01171ffc }, // the input queue: FIFO_MTHD[0-3]
    { 0x740, 0x75c, UINT32_MAX }, // FIFO_DATA[0-3], low then high
    { 0x760, 0x760, 0x00000077 }, // FFINTFC_FIFO_PTR
    { 0x76c, 0x76c, UINT32_MAX }, // FFINTFC_ST2_DH
    { 0 }
};

static const nv_graph_saved_t *
nv_graph_saved_run(const nv_graph_saved_t *runs, uint32_t addr)
{
    for (; runs->last; runs++)
        if (addr >= runs->first && addr <= runs->last && !(addr & 3))
            return runs;
    return NULL;
}

static uint32_t *
nv_graph_saved(nv_t *d, uint32_t addr)
{
    return &d->graph.saved_words[(addr - NV4_PGRAPH_SAVED_BASE) >> 2];
}

static uint32_t *
nv_graph_saved_word(nv_t *d, uint32_t addr, uint32_t *mask)
{
    const nv_graph_saved_t *run = nv_graph_saved_run(nv_graph_saved_common, addr);
    if (!run)
        run = nv_graph_saved_run(d->chip->graph_saved, addr);
    if (!run)
        return NULL;
    *mask = run->mask;
    return nv_graph_saved(d, addr);
}

/* VALID2 (VALID[1], 400578h): which words of the Direct3D vertex in flight are set (envytools' MthdD3D56Tlv*). */
uint32_t
nv_pgraph_valid2(nv_t *d)
{
    return *nv_graph_saved(d, 0x578);
}

void
nv_pgraph_set_valid2(nv_t *d, uint32_t clear, uint32_t set)
{
    uint32_t *valid2 = nv_graph_saved(d, 0x578);
    *valid2          = (*valid2 & ~clear) | set;
}

/* What a DEBUG_0 write with bit 0 or 1 leaves of the vertex state on the TNT and TNT2: VALID and VALID[1] clear, and
   the XY logic resets (nv_xy_reset; envytools' hwtest pgraph_state.cc, Nv4DebugARegister). */
static void
nv_graph_reset_vertex_state(nv_t *d)
{
    *nv_graph_saved(d, 0x578) = 0;
    d->graph.vertex_valid     = 0;
    nv_xy_reset(d);
}

/* An object switch, `requested` when it asks for a volatile reset: with the chip's enable bit set, PGRAPH drops the
   volatile 2D state, VALID but for graph_volatile_valid's bits, VALID2 but for bits 31:30, the XY logic's
   (nv_xy_volatile_reset) and on the NV10 family the object clip; DEBUG_1 bit 0 says whether it did (envytools' hwtest
   nv04_pgraph_mthd, CtxSwitchARegister and pgraph_volatile_reset). Returns whether it did. */
static int
nv_pgraph_volatile_reset(nv_t *d, int requested)
{
    const nv_chip_t *chip  = d->chip;
    nv_graph_t      *graph = &d->graph;
    const int        reset = requested && (graph->debug[chip->graph_volatile_debug] & chip->graph_volatile_enable);
    graph->debug[1]        = (graph->debug[1] & ~NV4_PGRAPH_DEBUG_1_VOLATILE_RESET) | (reset ? NV4_PGRAPH_DEBUG_1_VOLATILE_RESET : 0);
    if (!reset)
        return 0;
    nv_pgraph_settle(d);
    *nv_graph_saved(d, 0x578) &= 0xc0000000u;
    graph->vertex_valid &= chip->graph_volatile_valid;
    nv_xy_volatile_reset(d);
    if (chip->graph_volatile_clip)
        nv_ctx_open_object_clip(d);
    return 1;
}

static uint32_t *
nv4_graph_context_register(nv_t *d, uint32_t addr, uint32_t *mask)
{
    nv_graph_t      *graph   = &d->graph;
    const nv_chip_t *chip    = d->chip;
    const unsigned   current = chip->graph_ctx_current;
    const unsigned   cache   = chip->graph_ctx_cache;
    *mask                    = UINT32_MAX;
    if (addr == chip->graph_ctx_control) {
        *mask = 0x11010103;
        return &graph->ctx_control;
    }
    if (addr == chip->graph_ctx_user) {
        *mask = (d->channel_mask << 24) | 0xe000 | chip->graph_ctx_user_bits;
        return &graph->ctx_user;
    }
    if (addr >= current && addr < current + chip->graph_ctx_words * 4) {
        const unsigned field = (addr - current) >> 2;
        if (field == 3)
            *mask = 0xffff;
        return &graph->current[field];
    }
    if (addr >= cache && addr < NV4_PGRAPH_CTX_CACHE_END) {
        static const uint32_t masks[5] = { 0, 0xffff3f03, UINT32_MAX, 0xffff, UINT32_MAX };
        const unsigned        field    = (addr - cache) >> 5;
        *mask                          = field ? masks[field] : chip->graph_ctx_cache_a_mask;
        return &graph->context[(addr >> 2) & 7][field];
    }
    return nv_graph_saved_word(d, addr, mask);
}

/* `completes` is set when the access reads the register's last byte. */
static uint32_t
nv_pgraph_read(nv_t *d, uint32_t addr, int completes)
{
    const nv_graph_t          *graph = &d->graph;
    const int                  stage = d->chip->graph_fifo_stage;
    const nv_register_block_t *block = nv4_graph_block(d, addr);
    if (block)
        return block->read(d, addr, completes);
    uint32_t        mask;
    const uint32_t *context = nv4_graph_context_register(d, addr, &mask);
    if (context)
        return *context;
    if (addr == d->chip->graph_status + 4)
        return graph->context_valid;
    if (addr == d->chip->graph_status + 8)
        return graph->notify;
    switch (addr) {
        case NV3_DEBUG_0:
        case NV3_DEBUG_1:
        case NV3_DEBUG_2:
        case NV3_DEBUG_3:
        case NV10_PGRAPH_DEBUG_4:
            return graph->debug[(addr - NV3_DEBUG_0) >> 2];
        case NV3_INTR:
            return graph->intr;
        case NV4_PGRAPH_NSTATUS:
            return graph->status;
        case NV4_PGRAPH_NSOURCE:
            return graph->source;
        case NV3_INTR_ENABLE:
            return graph->intr_enable;
        case NV3_VALID:
            return graph->vertex_valid;
        case NV4_PGRAPH_STATUS:
            return d->chip->graph_busy && timer_is_enabled(&d->graph_event) ? NV10_PGRAPH_BUSY : 0;
        case NV4_PGRAPH_TRAPPED_ADDR:
            return graph->trap_addr;
        case NV4_PGRAPH_TRAPPED_DATA:
            return graph->trap_data;
        case NV10_PGRAPH_TRAPPED_DATA_HIGH:
            return stage ? graph->trap_data_high : 0;
        case NV4_PGRAPH_FIFO_ACCESS:
            return graph->access;
        case NV10_PGRAPH_FFINTFC_ST2:
            return stage ? graph->fifo_stage_method : 0;
        case NV10_PGRAPH_FFINTFC_ST2_DL:
            return stage ? graph->fifo_stage_data : 0;
        case NV10_PGRAPH_STATE3D:
            return graph->state3d;
        default:
            return 0;
    }
}

/* DEBUG_0-DEBUG_4 keep their writable bits. On NV4 and NV5, DEBUG_0's bits 0 and 1 reset the vertex state and bits
   0 and 4 the surfaces; DEBUG_1's bit 4 clears XY_B[0] bit 0, and the NV10 family keeps its bits 30 and 31 swapped
   (envytools' hwtest pgraph_state.cc, Nv4DebugARegister, DebugBRegister and CelsiusDebugBRegister). */
static void
nv_pgraph_write_debug(nv_t *d, unsigned index, uint32_t value)
{
    const nv_chip_t *chip = d->chip;
    if (index == 1 && chip->graph_debug_1_swapped)
        value = (value & 0x3fffffffu) | ((value >> 30) & 1u) << 31 | ((value >> 31) & 1u) << 30;
    d->graph.debug[index] = value & chip->graph_debug_mask[index];
    if (index == 0 && chip->graph_debug_0_resets) {
        if (value & 0x3)
            nv_graph_reset_vertex_state(d);
        if (value & 0x11)
            nv_surface_reset(d);
    }
    if (index == 1 && (value & 0x10))
        nv_xy_change_b(d, 0, 1, 0);
}

static void
nv_pgraph_write(nv_t *d, uint32_t addr, uint32_t value)
{
    nv_graph_t                *graph = &d->graph;
    const nv_chip_t           *chip  = d->chip;
    const nv_register_block_t *block = nv4_graph_block(d, addr);
    if (block) {
        block->write(d, addr, value);
        return;
    }
    // envytools' CtxCacheRegister: the cache ignores writes while FIFO access is set.
    if (addr >= chip->graph_ctx_cache && addr < NV4_PGRAPH_CTX_CACHE_END && graph->access)
        return;
    uint32_t  mask;
    uint32_t *context = nv4_graph_context_register(d, addr, &mask);
    if (context) {
        *context = value & mask;
        // CTX_SWITCH_A's bit 31 is not stored: it asks for a volatile reset, which also clears NOTIFY bit 16.
        if (context == &graph->current[0]) {
            *context &= ~NV4_PGRAPH_CTX_SWITCH_A_VOLATILE_RESET;
            if (nv_pgraph_volatile_reset(d, (value & NV4_PGRAPH_CTX_SWITCH_A_VOLATILE_RESET) != 0))
                graph->notify &= ~NV4_NOTIFY_ARMED;
        }
        if (context == &graph->ctx_control || context == &graph->ctx_user)
            nv_pfifo_service(d);
        return;
    }
    if (addr == chip->graph_status + 4) {
        graph->context_valid = value & 0x0f731f3f;
        return;
    }
    if (addr == chip->graph_status + 8) {
        graph->notify = value & chip->graph_notify_mask;
        nv_pfifo_service(d);
        return;
    }
    switch (addr) {
        case NV3_DEBUG_0:
        case NV3_DEBUG_1:
        case NV3_DEBUG_2:
        case NV3_DEBUG_3:
        case NV10_PGRAPH_DEBUG_4:
            nv_pgraph_write_debug(d, (addr - NV3_DEBUG_0) >> 2, value);
            return;
        case NV3_INTR:
            graph->intr &= ~value;
            /* Acknowledging NOTIFY or the error bit (bit 20 on the NV10 family) clears the reason, so the next error
               does not add to it. Not settled by hardware tests: envytools leaves NSOURCE alone. */
            if (value & (NV4_PGRAPH_NOTIFY | chip->graph_error_intr)) {
                graph->status = 0;
                graph->source = 0;
            }
            break;
        case NV3_INTR_ENABLE:
            graph->intr_enable = value & chip->graph_intr_mask;
            break;
        case NV3_VALID:
            graph->vertex_valid = value & 0xf07fffff;
            return;
        case NV15_PGRAPH_FLIP_INCREMENT:
            if (!chip->graph_flip || !(value & 3))
                return;
            nv_surface_flip_increment(d, value);
            break;
        case NV4_PGRAPH_FIFO_ACCESS:
            graph->access = value & 1;
            break;
        case NV10_PGRAPH_FFINTFC_ST2:
            if (chip->graph_fifo_stage)
                graph->fifo_stage_method = value & 0x3ff71ffc;
            return;
        case NV10_PGRAPH_FFINTFC_ST2_DL:
            if (chip->graph_fifo_stage)
                graph->fifo_stage_data = value;
            return;
        case NV10_PGRAPH_STATE3D:
            graph->state3d = value & chip->graph_state3d_mask;
            // envytools' MMIOWriteControlNv4Test: on NV10, which lacks bit 29, bit 28 sets bits 30:28.
            if ((graph->state3d & 0x10000000) && !(chip->graph_state3d_mask & 0x20000000))
                graph->state3d |= 0x70000000;
            return;
        default:
            return;
    }
    nv_pfifo_service(d);
}

/* CTX_VALID: which surfaces and context objects are set. */
uint32_t
nv_pgraph_valid(const nv_t *d)
{
    return d->graph.context_valid;
}

void
nv_pgraph_set_valid(nv_t *d, uint32_t clear, uint32_t set)
{
    d->graph.context_valid = (d->graph.context_valid & ~clear) | set;
}

/* VALID1: which clip, surface and color registers are set. */
uint32_t
nv_pgraph_vertex_valid(const nv_t *d)
{
    return d->graph.vertex_valid;
}

void
nv_pgraph_set_vertex_valid(nv_t *d, uint32_t clear, uint32_t set)
{
    d->graph.vertex_valid = (d->graph.vertex_valid & ~clear) | set;
}

/* The channel whose context PGRAPH holds. */
unsigned
nv_pgraph_channel(const nv_t *d)
{
    return (d->graph.ctx_user >> 24) & d->channel_mask;
}

/* CTX_CONTROL bit 16: PGRAPH holds CTX_USER's channel (nouveau's nv10_gr_channel). It is clear while the resource
   manager saves and loads a context. */
int
nv_pgraph_loaded(const nv_t *d)
{
    return (d->graph.ctx_control >> 16) & 1;
}

/* Raises PGRAPH interrupts `intr`. */
void
nv_pgraph_interrupt(nv_t *d, uint32_t intr)
{
    d->graph.intr |= intr;
}

/* Keeps PGRAPH busy for `count` pieces of drawing, one after another, each
   of `core_cycles` and of `bytes` of memory traffic. */
void
nv10_pgraph_charge_each(nv_t *d, uint64_t core_cycles, uint64_t bytes, uint64_t count)
{
    if (!d->chip->graph_busy || !core_cycles || !count)
        return;
    const double core   = nv_pramdac_core_clock(d);
    const double memory = nv_pramdac_memory_clock(d) * 16;
    if (!core || !memory)
        return;

    // The SDR profile transfers up to 16 bytes per memory clock.
    const double scanout   = nv_pramdac_pixel_clock(d) * ((d->svga.bpp + 7) / 8);
    const double available = scanout < memory ? memory - scanout : memory;
    const double core_us   = (double) core_cycles * 1000000.0 / core;
    const double memory_us = (double) bytes * 1000000.0 / available;
    // Each relative timer delay is a signed 32:32 count of guest CPU cycles.
    const uint64_t delay = (uint64_t) MIN(MAX(core_us, memory_us) * TIMER_USEC, (double) (1ull << 62)) + 1;
    // The pieces in one delay while their sum stays a positive delay.
    const uint64_t together = MIN(count, (1ull << 62) / delay);
    uint64_t       pieces   = together ? together : 1;
    for (uint64_t charged = 0; charged < count; charged += pieces) {
        pieces = MIN(pieces, count - charged);
        if (timer_is_enabled(&d->graph_event))
            timer_advance_u64(&d->graph_event, delay * pieces);
        else
            timer_set_delay_u64(&d->graph_event, delay * pieces);
    }
}

void
nv10_pgraph_charge(nv_t *d, uint64_t core_cycles, uint64_t bytes)
{
    nv10_pgraph_charge_each(d, core_cycles, bytes, 1);
}

static uint32_t
nv4_graph_bar0_read(nv_t *d, uint32_t addr, int completes)
{
    return nv_pgraph_read(d, addr - 0x400000, completes);
}

static void
nv4_graph_bar0_write(nv_t *d, uint32_t addr, uint32_t value)
{
    nv_pgraph_write(d, addr - 0x400000, value);
}

/* PGRAPH register `addr` (from 400000h) as BAR0 reads and writes it, for a class that keeps its methods' values in the
   context words the resource managers save with a channel. */
uint32_t
nv_pgraph_register(nv_t *d, uint32_t addr)
{
    return nv_pgraph_read(d, addr, 1);
}

void
nv_pgraph_set_register(nv_t *d, uint32_t addr, uint32_t value)
{
    nv_pgraph_write(d, addr, value);
}

const nv_register_block_t nv_pgraph_registers = { 0x400000, 0x4010a3, nv4_graph_bar0_read, nv4_graph_bar0_write };
