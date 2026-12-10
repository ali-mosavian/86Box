/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          NVIDIA device input recording and replay.
 *
 *          A recording is two gzip streams. The host stream holds
 *          accesses, timer and vblank events in the order the device saw
 *          them, each with its TSC. The device stream holds what the
 *          device itself asked for, in its own order: DMA read data and
 *          digests.
 *
 *          NV_TRACE_REBASELINE=<prefix> replays a recording and writes
 *          its device stream anew as <prefix>.device.gz: the DMA reads as
 *          recorded, and the digests this device takes in place of the
 *          recorded ones.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <zlib.h>
#include <86box/86box.h>
#include <86box/plat.h>
#include <86box/timer.h>
#include <86box/video.h>
#include "vid_nv_trace.h"

#define NV_TRACE_VERSION        1
#define NV_TRACE_BUFFER         (1u << 16)
#define NV_TRACE_MISMATCHES     8
#define NV_TRACE_CHECKPOINTS_HZ 100

enum {
    NV_TRACE_END,
    NV_TRACE_ACCESS,
    NV_TRACE_EVENT
};

enum {
    NV_TRACE_DMA_READ = 1,
    NV_TRACE_DIGEST
};

typedef struct {
    gzFile   file;
    uint8_t  buffer[NV_TRACE_BUFFER];
    unsigned used, size;
} nv_trace_stream_t;

#define NV_TRACE_FRAMES_AT 4096

struct nv_trace {
    nv_trace_device_t device;
    int               replaying, failed;
    nv_trace_stream_t host, dma;
    uint64_t          last_tsc, last_digest;
    uint64_t          dma_digest;
    uint64_t          events, digests, read_mismatches;
    /* NV_TRACE_FRAMES: where frames go, the digests that write them besides those that differ, and the digests that
       differed in VRAM, system memory and time */
    const char *frames;
    uint64_t    frames_at[NV_TRACE_FRAMES_AT];
    unsigned    frames_at_count;
    uint64_t    differ, differ_vram, differ_dma, differ_time;
    /* NV_TRACE_REBASELINE: the device stream written anew */
    int               rebaseline;
    nv_trace_stream_t rebaselined;
};

static uint64_t
nv_trace_hash(uint64_t hash, const uint8_t *data, size_t length)
{
    for (size_t i = 0; i < length; i++)
        hash = (hash ^ data[i]) * 0x100000001b3ull;
    return hash;
}

static uint64_t
nv_trace_vram_digest(const nv_trace_t *trace)
{
    const uint8_t *vram = trace->device.vram;
    uint64_t       hash = 0xcbf29ce484222325ull;
    for (uint32_t i = 0; i + 8 <= trace->device.vram_size; i += 8) {
        uint64_t word;
        memcpy(&word, vram + i, sizeof(word));
        hash = (hash ^ word) * 0x9e3779b97f4a7c15ull;
        hash ^= hash >> 29;
    }
    return hash;
}

static int
nv_trace_stream_open(nv_trace_stream_t *stream, const char *prefix, const char *suffix, const char *mode)
{
    char path[1024];
    snprintf(path, sizeof(path), "%s.%s.gz", prefix, suffix);
    stream->file = gzopen(path, mode);
    stream->used = stream->size = 0;
    if (!stream->file)
        always_log("NV TRACE cannot open %s\n", path);
    return stream->file != NULL;
}

static void
nv_trace_flush_stream(nv_trace_stream_t *stream)
{
    if (stream->used)
        gzwrite(stream->file, stream->buffer, stream->used);
    stream->used = 0;
}

static void
nv_trace_put(nv_trace_stream_t *stream, const void *data, unsigned length)
{
    const uint8_t *bytes = data;
    while (length) {
        if (stream->used == NV_TRACE_BUFFER)
            nv_trace_flush_stream(stream);
        const unsigned chunk = MIN(length, NV_TRACE_BUFFER - stream->used);
        memcpy(stream->buffer + stream->used, bytes, chunk);
        stream->used += chunk;
        bytes += chunk;
        length -= chunk;
    }
}

static void
nv_trace_put_byte(nv_trace_stream_t *stream, uint8_t value)
{
    nv_trace_put(stream, &value, 1);
}

static void
nv_trace_put_varint(nv_trace_stream_t *stream, uint64_t value)
{
    while (value >= 0x80) {
        nv_trace_put_byte(stream, (uint8_t) value | 0x80);
        value >>= 7;
    }
    nv_trace_put_byte(stream, (uint8_t) value);
}

static int
nv_trace_get(nv_trace_stream_t *stream, void *data, unsigned length)
{
    uint8_t *bytes = data;
    while (length) {
        if (stream->used == stream->size) {
            const int read = gzread(stream->file, stream->buffer, NV_TRACE_BUFFER);
            if (read <= 0)
                return 0;
            stream->size = read;
            stream->used = 0;
        }
        const unsigned chunk = MIN(length, stream->size - stream->used);
        memcpy(bytes, stream->buffer + stream->used, chunk);
        stream->used += chunk;
        bytes += chunk;
        length -= chunk;
    }
    return 1;
}

static int
nv_trace_get_byte(nv_trace_stream_t *stream, uint8_t *value)
{
    return nv_trace_get(stream, value, 1);
}

/* The next byte of a stream, left to read. */
static int
nv_trace_peek_byte(nv_trace_stream_t *stream, uint8_t *value)
{
    if (!nv_trace_get_byte(stream, value))
        return 0;
    stream->used--;
    return 1;
}

static int
nv_trace_get_varint(nv_trace_stream_t *stream, uint64_t *value)
{
    uint8_t byte;
    *value = 0;
    for (unsigned shift = 0; shift < 64; shift += 7) {
        if (!nv_trace_get_byte(stream, &byte))
            return 0;
        *value |= (uint64_t) (byte & 0x7f) << shift;
        if (!(byte & 0x80))
            return 1;
    }
    return 0;
}

static void
nv_trace_header(nv_trace_t *trace, nv_trace_stream_t *stream)
{
    nv_trace_put_varint(stream, NV_TRACE_VERSION);
    nv_trace_put_varint(stream, trace->device.board);
    nv_trace_put_varint(stream, trace->device.vram_size);
}

static int
nv_trace_check_header(nv_trace_t *trace, nv_trace_stream_t *stream)
{
    uint64_t version, board, vram;
    if (!nv_trace_get_varint(stream, &version) || !nv_trace_get_varint(stream, &board) || !nv_trace_get_varint(stream, &vram))
        return 0;
    if (version != NV_TRACE_VERSION || board != trace->device.board || vram != trace->device.vram_size) {
        always_log("NV TRACE recording is version %llu for board %llx with %llu bytes; this device is %x with %u\n",
                   (unsigned long long) version, (unsigned long long) board, (unsigned long long) vram,
                   trace->device.board, trace->device.vram_size);
        return 0;
    }
    return 1;
}

nv_trace_t *
nv_trace_open(const nv_trace_device_t *device)
{
    const char *record = getenv("NV_TRACE_RECORD");
    const char *replay = getenv("NV_TRACE_REPLAY");
    const char *prefix = replay ? replay : record;
    if (!prefix)
        return NULL;

    nv_trace_t *trace = calloc(1, sizeof(*trace));
    if (!trace)
        return NULL;
    trace->device     = *device;
    trace->replaying  = replay != NULL;
    trace->dma_digest = 0xcbf29ce484222325ull;
    const char *mode  = trace->replaying ? "rb" : "wb1";
    if (!nv_trace_stream_open(&trace->host, prefix, "host", mode) || !nv_trace_stream_open(&trace->dma, prefix, "device", mode)) {
        nv_trace_close(trace);
        return NULL;
    }
    if (trace->replaying) {
        if (!nv_trace_check_header(trace, &trace->host) || !nv_trace_check_header(trace, &trace->dma)) {
            nv_trace_close(trace);
            return NULL;
        }
        const char *rebaseline = getenv("NV_TRACE_REBASELINE");
        if (rebaseline) {
            if (!nv_trace_stream_open(&trace->rebaselined, rebaseline, "device", "wb1")) {
                nv_trace_close(trace);
                return NULL;
            }
            trace->rebaseline = 1;
            nv_trace_header(trace, &trace->rebaselined);
        }
        trace->frames = getenv("NV_TRACE_FRAMES");
        for (const char *at = getenv("NV_TRACE_FRAMES_AT"); at && *at && trace->frames_at_count < NV_TRACE_FRAMES_AT;) {
            char *end;
            trace->frames_at[trace->frames_at_count++] = strtoull(at, &end, 10);
            at                                         = *end ? end + 1 : end;
        }
    } else {
        nv_trace_header(trace, &trace->host);
        nv_trace_header(trace, &trace->dma);
    }
    trace->last_tsc = trace->last_digest = tsc;
    return trace;
}

/* Reads past a recorded digest, if one comes next, which a rebaseline replaces. */
static void
nv_trace_skip_digest(nv_trace_t *trace)
{
    uint8_t  kind;
    uint64_t when;
    uint8_t  digests[16];
    if (nv_trace_peek_byte(&trace->dma, &kind) && kind == NV_TRACE_DIGEST) {
        nv_trace_get_byte(&trace->dma, &kind);
        nv_trace_get_varint(&trace->dma, &when);
        nv_trace_get(&trace->dma, digests, sizeof(digests));
    }
}

/* Whether NV_TRACE_FRAMES_AT names digest `digest`. */
static int
nv_trace_frames_at(const nv_trace_t *trace, uint64_t digest)
{
    for (unsigned i = 0; i < trace->frames_at_count; i++)
        if (trace->frames_at[i] == digest)
            return 1;
    return 0;
}

/* Writes the frames of the current digest into the NV_TRACE_FRAMES directory. */
static void
nv_trace_write_frames(nv_trace_t *trace)
{
    char prefix[1024];
    snprintf(prefix, sizeof(prefix), "%s/%05llu", trace->frames, (unsigned long long) trace->digests);
    if (trace->device.frame)
        trace->device.frame(trace->device.priv, prefix);
}

static void
nv_trace_digest(nv_trace_t *trace, int force)
{
    const uint64_t interval = (uint64_t) (cpuclock / NV_TRACE_CHECKPOINTS_HZ);
    if (!force && tsc - trace->last_digest < interval)
        return;
    trace->last_digest = tsc;
    trace->device.flush(trace->device.priv);
    const uint64_t vram = nv_trace_vram_digest(trace);
    trace->digests++;
    if (!trace->replaying || trace->rebaseline) {
        nv_trace_stream_t *stream = trace->replaying ? &trace->rebaselined : &trace->dma;
        nv_trace_put_byte(stream, NV_TRACE_DIGEST);
        nv_trace_put_varint(stream, tsc);
        nv_trace_put(stream, &vram, sizeof(vram));
        nv_trace_put(stream, &trace->dma_digest, sizeof(trace->dma_digest));
        if (trace->replaying)
            nv_trace_skip_digest(trace);
        return;
    }
    uint8_t  kind;
    uint64_t when, recorded_vram, recorded_dma;
    if (!nv_trace_get_byte(&trace->dma, &kind) || kind != NV_TRACE_DIGEST || !nv_trace_get_varint(&trace->dma, &when) || !nv_trace_get(&trace->dma, &recorded_vram, sizeof(recorded_vram)) || !nv_trace_get(&trace->dma, &recorded_dma, sizeof(recorded_dma))) {
        always_log("NV TRACE FAIL: digest %llu at event %llu has no matching record\n",
                   (unsigned long long) trace->digests, (unsigned long long) trace->events);
        trace->failed = 1;
        return;
    }
    const int differs = recorded_vram != vram || recorded_dma != trace->dma_digest || when != tsc;
    if (differs) {
        always_log("NV TRACE %s: digest %llu at event %llu (tsc %llu, recorded %llu): VRAM %s, system memory %s\n",
                   trace->frames ? "DIFFERS" : "FAIL", (unsigned long long) trace->digests,
                   (unsigned long long) trace->events, (unsigned long long) tsc, (unsigned long long) when,
                   recorded_vram == vram ? "same" : "differs", recorded_dma == trace->dma_digest ? "same" : "differs");
        if (!trace->frames)
            trace->failed = 1;
        trace->differ++;
        trace->differ_vram += recorded_vram != vram;
        trace->differ_dma += recorded_dma != trace->dma_digest;
        trace->differ_time += when != tsc;
    }
    if (trace->frames && (differs || nv_trace_frames_at(trace, trace->digests)))
        nv_trace_write_frames(trace);
}

void
nv_trace_close(nv_trace_t *trace)
{
    if (!trace)
        return;
    if (!trace->replaying && trace->host.file && trace->dma.file) {
        nv_trace_digest(trace, 1);
        nv_trace_put_byte(&trace->host, NV_TRACE_END);
        nv_trace_put_varint(&trace->host, tsc - trace->last_tsc);
        nv_trace_put_byte(&trace->dma, NV_TRACE_END);
        nv_trace_flush_stream(&trace->host);
        nv_trace_flush_stream(&trace->dma);
    }
    if (trace->rebaselined.file)
        gzclose(trace->rebaselined.file);
    if (trace->host.file)
        gzclose(trace->host.file);
    if (trace->dma.file)
        gzclose(trace->dma.file);
    free(trace);
}

static void
nv_trace_host_record(nv_trace_t *trace, uint8_t kind)
{
    nv_trace_put_byte(&trace->host, kind);
    nv_trace_put_varint(&trace->host, tsc - trace->last_tsc);
    trace->last_tsc = tsc;
}

static unsigned
nv_trace_size_code(unsigned size)
{
    return size == 4 ? 2 : size == 2 ? 1
                                     : 0;
}

int
nv_trace_replaying(const nv_trace_t *trace)
{
    return trace && trace->replaying;
}

void
nv_trace_record_access(nv_trace_t *trace, nv_trace_space_t space, int write, uint32_t addr, unsigned size,
                       uint32_t value)
{
    if (trace->replaying)
        return;
    nv_trace_host_record(trace, NV_TRACE_ACCESS);
    nv_trace_put_byte(&trace->host, space | (write ? 8 : 0) | (nv_trace_size_code(size) << 4));
    nv_trace_put_varint(&trace->host, addr);
    nv_trace_put_varint(&trace->host, value);
}

void
nv_trace_record_event(nv_trace_t *trace, unsigned id)
{
    if (trace->replaying)
        return;
    nv_trace_host_record(trace, NV_TRACE_EVENT);
    nv_trace_put_byte(&trace->host, id);
}

void
nv_trace_record_dma(nv_trace_t *trace, uint32_t addr, const void *data, unsigned length)
{
    if (trace->replaying)
        return;
    nv_trace_put_byte(&trace->dma, NV_TRACE_DMA_READ);
    nv_trace_put_varint(&trace->dma, addr);
    nv_trace_put_varint(&trace->dma, length);
    nv_trace_put(&trace->dma, data, length);
}

int
nv_trace_replay_dma(nv_trace_t *trace, uint32_t addr, void *data, unsigned length)
{
    if (!trace->replaying)
        return 0;
    uint8_t  kind;
    uint64_t recorded_addr, recorded_length;
    if (trace->rebaseline)
        nv_trace_skip_digest(trace);
    if (trace->failed || !nv_trace_get_byte(&trace->dma, &kind) || kind != NV_TRACE_DMA_READ || !nv_trace_get_varint(&trace->dma, &recorded_addr) || !nv_trace_get_varint(&trace->dma, &recorded_length) || recorded_addr != addr || recorded_length != length || !nv_trace_get(&trace->dma, data, length)) {
        if (!trace->failed)
            always_log("NV TRACE FAIL: DMA read %08x+%u at event %llu does not match the recording\n", addr, length,
                       (unsigned long long) trace->events);
        trace->failed = 1;
        memset(data, 0, length);
    } else if (trace->rebaseline) {
        nv_trace_put_byte(&trace->rebaselined, NV_TRACE_DMA_READ);
        nv_trace_put_varint(&trace->rebaselined, addr);
        nv_trace_put_varint(&trace->rebaselined, length);
        nv_trace_put(&trace->rebaselined, data, length);
    }
    return 1;
}

void
nv_trace_written(nv_trace_t *trace, uint32_t addr, const void *data, unsigned length)
{
    trace->dma_digest = nv_trace_hash(trace->dma_digest, (const uint8_t *) &addr, sizeof(addr));
    trace->dma_digest = nv_trace_hash(trace->dma_digest, data, length);
}

void
nv_trace_digest_point(nv_trace_t *trace)
{
    if (!trace->failed)
        nv_trace_digest(trace, 0);
}

static void
nv_trace_compare_read(nv_trace_t *trace, nv_trace_space_t space, uint32_t addr, uint32_t recorded, uint32_t value)
{
    if (recorded == value)
        return;
    if (trace->read_mismatches++ < NV_TRACE_MISMATCHES)
        always_log("NV TRACE read of space %d at %08x returned %08x, recorded %08x (event %llu)\n", space, addr, value,
                   recorded, (unsigned long long) trace->events);
}

int
nv_trace_replay(nv_trace_t *trace)
{
    static const unsigned sizes[] = { 1, 2, 4, 4 };
    const uint32_t        start   = plat_get_ticks();
    uint8_t               kind, flags, id;
    uint64_t              delta, addr, value;

    while (!trace->failed && nv_trace_get_byte(&trace->host, &kind) && nv_trace_get_varint(&trace->host, &delta)) {
        tsc += delta;
        if (kind == NV_TRACE_END)
            break;
        trace->events++;
        if (kind == NV_TRACE_EVENT) {
            if (!nv_trace_get_byte(&trace->host, &id))
                break;
            trace->device.event(trace->device.priv, id);
            continue;
        }
        if (kind != NV_TRACE_ACCESS || !nv_trace_get_byte(&trace->host, &flags) || !nv_trace_get_varint(&trace->host, &addr) || !nv_trace_get_varint(&trace->host, &value))
            break;
        const nv_trace_space_t space = flags & 7;
        const unsigned         size  = sizes[(flags >> 4) & 3];
        if (flags & 8)
            trace->device.write(trace->device.priv, space, addr, size, value);
        else
            nv_trace_compare_read(trace, space, addr, value, trace->device.read(trace->device.priv, space, addr, size));
    }
    if (!trace->failed && kind != NV_TRACE_END) {
        always_log("NV TRACE FAIL: the host stream ends early at event %llu\n", (unsigned long long) trace->events);
        trace->failed = 1;
    }
    if (!trace->failed)
        nv_trace_digest(trace, 1);
    if (trace->rebaseline) {
        /* the emulator exits after a replay without closing the trace */
        nv_trace_put_byte(&trace->rebaselined, NV_TRACE_END);
        nv_trace_flush_stream(&trace->rebaselined);
        gzclose(trace->rebaselined.file);
        trace->rebaselined.file = NULL;
        trace->rebaseline       = 0;
    }
    char differ[128] = "";
    if (trace->frames)
        snprintf(differ, sizeof(differ), ", %llu digests differ (VRAM %llu, system memory %llu, time %llu)",
                 (unsigned long long) trace->differ, (unsigned long long) trace->differ_vram,
                 (unsigned long long) trace->differ_dma, (unsigned long long) trace->differ_time);
    always_log("NV TRACE %s: %llu events, %llu digests, %llu read mismatches%s, %u ms\n", trace->failed ? "FAIL" : "PASS",
               (unsigned long long) trace->events, (unsigned long long) trace->digests,
               (unsigned long long) trace->read_mismatches, differ, plat_get_ticks() - start);
    return trace->failed;
}
