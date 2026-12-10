/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Tests of the RIVA 128 (NV3) PGRAPH classes against oracle
 *          vectors. Each vector is a stream of register writes, instance
 *          memory writes and methods into a card set up as its driver
 *          sets it up, over video and system memory seeded from a
 *          number, with PGRAPH work taking guest time. After each method
 *          the replay runs time to the card's wakeup and clears any
 *          PGRAPH or PFIFO interrupt, as a resource manager would.
 *
 *          A 2D vector holds digests of all of video memory before and after,
 *          of system memory after, and of what the stream did besides:
 *          each wakeup, each interrupt with its trapped method, and the
 *          PGRAPH registers at the end. They must match exactly.
 *
 *          A Direct3D 5 (class 17h) vector holds the 32x32 X1R5G5B5
 *          target its triangles drew, which a renderer may draw within
 *          a tolerance per vector: a mean difference of at most 0.5 per
 *          8-bit channel, and at most 0.5% of the pixels with a channel
 *          more than 8 off; and the digest of its wakeups, interrupts and
 *          PGRAPH registers, which must match.
 *
 *          30 line and LIN vectors draw a polyline point after a LINE or
 *          LINE32 pair, which the oracle took as a new start; they hold
 *          what this core draws from the pair's end on. Since the vertex
 *          index and the slots holding a vertex follow envytools (a
 *          polyline or mesh vertex draws only with VALID bit 21 and the
 *          other slots held, else the missing-data interrupt; a mesh goes
 *          on from a triangle), 82 line, LIN and triangle vectors hold
 *          what this core draws; and one bitmap vector, whose Y16 colour
 *          0 now comes from BITMAP_COLOR_0.
 *          The state digests were regenerated ("states" mode) when the
 *          core clock moved from a fixed 100 MHz to MPLL's 100.227 MHz:
 *          the run checks that no drawing digest changed. They were
 *          regenerated again when M2MF's buffer notify moved to DMA_INTR
 *          bit 16, which the replay acknowledges as grDmaService does,
 *          when SIFM and ITM moved their parameters into PGRAPH's
 *          registers, when ITM's size moved to vertex 3, and when the
 *          image stream moved into PGRAPH's registers. Four line, LIN
 *          and triangle vectors hold no notify record where the draw
 *          check refused a draw (left pending for grService).
 *          16 Direct3D targets, point sampled with CONFIG's interpolator
 *          0 or 1, hold what this core draws since ZOH_MS (0) moved to
 *          Direct3D's texel grid and ZOH (1) to the centred one; the
 *          oracle had them the other way round.
 *          The vectors (nv3_vectors.h) were recorded from the C++ NV3
 *          core that drew every pixel itself, from seeded random method
 *          streams of every 2D class: rectangles, points, lines,
 *          triangles, GDI rectangles and monochrome text, blits, images
 *          from the CPU, stretched images, scaled images from memory,
 *          images to memory, memory to memory copies and Z points, under
 *          every surface format and colour format, raster operations,
 *          patterns, chroma keys, clips, cliprects, beta blends and
 *          destination masks; and of Direct3D 5 triangles with every
 *          texture format, filter, wrap, blend, fog, depth and alpha
 *          test.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vid_nv3_driver.h"

#define NV3_VECTOR_VRAM   0x40000u /* the seeded video memory the classes draw into */
#define NV3_D3D0_SIZE     32u      /* the Direct3D target, at offset 0 */
#define NV3_D3D0_PITCH    (NV3_D3D0_SIZE * 2)
#define NV3_D3D0_PIXELS   (NV3_D3D0_SIZE * NV3_D3D0_SIZE)
#define NV3_STREAM_METHOD 32u /* streamed data goes to methods m to m + 7Ch, round and round */

/* What an op of a vector does; its first word holds the kind in bits 31-28, a subchannel in bits 26-24 and a
   method or offset in bits 23-0, its second a value. */
enum {
    NV3_OP_METHOD, /* the method, with the value */
    NV3_OP_STREAM, /* value words of the vector's data stream to the method and on */
    NV3_OP_REG,    /* a BAR0 register write */
    NV3_OP_RAMIN,  /* an instance memory write */
    NV3_OP_OBJECT  /* object k of class c (bits 23-16 c, 15-0 k) with the value its first instance word, bound */
};

/* Object k of a vector: its handle hashes clear of the driver's objects, at instance 400h + k. */
#define NV3_VECTOR_HANDLE(k)              (0x80000240u + (k))
#define NV3_VECTOR_INST(k)                (0x400u + (k))

#define NV3_OP(kind, subchannel, address) (((uint32_t) (kind) << 28) | ((uint32_t) (subchannel) << 24) | (address))

typedef struct {
    uint8_t  cls;    /* the class drawn */
    uint8_t  format; /* driver_init's surface format */
    uint32_t world;  /* seed of video and system memory */
    uint32_t data;   /* seed of the data the ops stream */
    uint32_t first;  /* its ops, [first, first + count) of nv3_vector_ops */
    uint32_t count;
    uint64_t before; /* video memory as seeded */
    uint64_t vram;   /* after */
    uint64_t system;
    uint64_t state; /* the wakeups, interrupts and PGRAPH registers */
} nv3_vector_t;

typedef struct {
    uint32_t    world;
    uint32_t    data;
    uint32_t    first;
    uint32_t    count;
    uint64_t    state;
    const char *target; /* NV3_D3D0_PIXELS pixels, four hex digits each */
} nv3_d3d0_vector_t;

#include "nv3_vectors.h"

static int failures;

static uint64_t
next64(uint64_t *state)
{
    uint64_t z = (*state += 0x9e3779b97f4a7c15ull);

    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    return z ^ (z >> 31);
}

static uint64_t
mix(uint64_t hash, uint64_t value)
{
    return (hash ^ value) * 0x100000001b3ull + (hash >> 29);
}

static uint64_t
digest(uint64_t hash, const uint8_t *bytes, uint32_t size)
{
    uint64_t lane[4] = { hash, hash ^ 1, hash ^ 2, hash ^ 3 };

    for (uint32_t i = 0; i < size; i += 32)
        for (unsigned l = 0; l < 4; l++) {
            uint64_t word;

            memcpy(&word, bytes + i + 8 * l, 8);
            lane[l] = mix(lane[l], word);
        }
    return mix(mix(mix(lane[0], lane[1]), lane[2]), lane[3]);
}

/* All of video memory, which a class with a large pitch or a user clip reaches past the seeded part. */
static uint64_t
vram_digest(nv3_rig_t *r)
{
    return digest(0xcbf29ce484222325ull, vram(r), MB4);
}

static void
seed_world(nv3_rig_t *r, uint32_t seed)
{
    uint64_t state = seed;
    uint8_t *bytes = vram(r);

    for (uint32_t i = 0; i < NV3_VECTOR_VRAM; i += 8) {
        const uint64_t value = next64(&state);

        memcpy(bytes + i, &value, 8);
    }
    bytes = nv3_rig_system(r);
    for (uint32_t i = 0; i < NV3_RIG_SYSTEM_SIZE; i += 8) {
        const uint64_t value = next64(&state);

        memcpy(bytes + i, &value, 8);
    }
}

/* After a method: time runs to the card's wakeup, and its interrupts are cleared as a resource manager clears them.
   What it saw goes into the state. */
static void
settle(nv3_rig_t *r, uint64_t *state)
{
    const uint64_t wakeup = nv3_rig_wakeup(r);
    const uint32_t intr   = rd(r, PGRAPH_INTR);
    const uint32_t fifo   = rd(r, PFIFO_INTR_0);

    *state = mix(*state, wakeup);
    if (wakeup)
        nv3_rig_run_to(r, nv3_rig_now(r) + wakeup);
    // A buffer notify that awakens: grDmaService acks DMA_INTR bit 16 and lets PGRAPH go on.
    if (rd(r, PGRAPH_DMA_INTR) & PGRAPH_DMA_INTR_NOTIFY) {
        *state = mix(*state, PGRAPH_DMA_INTR_NOTIFY);
        *state = mix(*state, rd(r, PGRAPH_TRAPPED_ADDR));
        wr(r, PGRAPH_DMA_INTR, PGRAPH_DMA_INTR_NOTIFY);
        wr(r, PGRAPH_DMA_CONTINUE, 1);
    }
    if (intr) {
        *state = mix(*state, intr);
        *state = mix(*state, rd(r, PGRAPH_INVALID));
        *state = mix(*state, rd(r, PGRAPH_TRAPPED_ADDR));
        *state = mix(*state, rd(r, PGRAPH_TRAPPED_DATA));
        wr(r, PGRAPH_INTR, 0xffffffff);
        wr(r, PGRAPH_INVALID, 0xffffffff);
        wr(r, PGRAPH_FIFO, 1);
    }
    if (fifo) {
        *state = mix(*state, fifo);
        wr(r, PFIFO_INTR_0, fifo);
    }
}

static void
replay(nv3_rig_t *r, const uint32_t *ops, uint32_t count, uint32_t data_seed, uint64_t *state)
{
    uint64_t data = data_seed;

    for (uint32_t i = 0; i < count; i++) {
        const uint32_t head       = ops[2 * i];
        const uint32_t value      = ops[2 * i + 1];
        const unsigned subchannel = (head >> 24) & 7;
        const uint32_t address    = head & 0xffffff;

        switch (head >> 28) {
            case NV3_OP_METHOD:
                method(r, subchannel, address, value);
                settle(r, state);
                break;
            case NV3_OP_STREAM:
                for (uint32_t w = 0; w < value; w++) {
                    method(r, subchannel, address + 4 * (w % NV3_STREAM_METHOD), (uint32_t) next64(&data));
                    settle(r, state);
                }
                break;
            case NV3_OP_REG:
                wr(r, address, value);
                break;
            case NV3_OP_RAMIN:
                ramin_write(r, address, value);
                break;
            default:
                object(r, NV3_VECTOR_HANDLE(address & 0xffff), address >> 16, NV3_VECTOR_INST(address & 0xffff), value,
                       ramin_read(r, (NV3_VECTOR_INST(address & 0xffff) << 4) + 4));
                method(r, subchannel, 0, NV3_VECTOR_HANDLE(address & 0xffff));
                settle(r, state);
                break;
        }
    }
}

/* The PGRAPH registers and the PFIFO state a stream leaves. */
static uint64_t
end_state(nv3_rig_t *r, uint64_t state)
{
    for (uint32_t offset = 0x400000; offset < 0x402000; offset += 4)
        state = mix(state, rd(r, offset));
    state = mix(state, rd(r, PFIFO_INTR_0));
    state = mix(state, rd(r, PFIFO_CACHE1_GET));
    state = mix(state, rd(r, PFIFO_CACHE1_PUT));
    return mix(state, rd(r, PFIFO_RUNOUT_PUT));
}

/* A card as its driver set it up for the vector, over the vector's memory. */
static nv3_rig_t *
vector_card(unsigned format, uint32_t world)
{
    nv3_rig_t *r = driven(0, MB4, 1, format);

    seed_world(r, world);
    return r;
}

static const char *const class_names[32] = {
    [CLASS_BETA] = "beta", [CLASS_ROP] = "ROP", [CLASS_CHROMA] = "chroma", [CLASS_PLANE] = "plane", [CLASS_CLIP] = "clip", [CLASS_PATTERN] = "pattern", [CLASS_RECT] = "rect", [CLASS_POINT] = "point", [CLASS_LINE] = "line", [CLASS_LIN] = "lin", [CLASS_TRI] = "triangle", [CLASS_GDI] = "GDI", [CLASS_M2MF] = "M2MF", [CLASS_SIFM] = "SIFM", [CLASS_BLIT] = "blit", [CLASS_IFC] = "IFC", [CLASS_BITMAP] = "bitmap", [CLASS_ITM] = "ITM", [CLASS_SIFC] = "SIFC", [CLASS_D3D0] = "D3D0", [CLASS_ZPOINT] = "Z point", [CLASS_SURF] = "surface"
};

static const char *
class_name(unsigned cls)
{
    return class_names[cls & 31] ? class_names[cls & 31] : "?";
}

/* "states" mode: each vector's state digest as this core gives it, on stdout as "2d|d3d0 index digest" lines, for
   regenerating nv3_vectors.h when the model's timing changes. The drawing must still be the oracle's: a seeded, video
   or system memory digest that differs, or a Direct3D target out of tolerance, fails the run. */
static int states;

static int
run_2d(void)
{
    const unsigned count = sizeof(nv3_vectors) / sizeof(nv3_vectors[0]);
    unsigned       per_class[32];
    unsigned       failed[32];

    memset(per_class, 0, sizeof(per_class));
    memset(failed, 0, sizeof(failed));
    for (unsigned i = 0; i < count; i++) {
        const nv3_vector_t *v      = &nv3_vectors[i];
        nv3_rig_t          *r      = vector_card(v->format, v->world);
        uint64_t            state  = 0;
        const uint64_t      before = vram_digest(r);

        replay(r, &nv3_vector_ops[2 * v->first], v->count, v->data, &state);
        state                 = end_state(r, state);
        const uint64_t after  = vram_digest(r);
        const uint64_t system = digest(0xcbf29ce484222325ull, nv3_rig_system(r), NV3_RIG_SYSTEM_SIZE);
        per_class[v->cls]++;
        if (states) {
            printf("2d %u 0x%016llx\n", i, (unsigned long long) state);
            state = v->state;
        }
        if (before != v->before || after != v->vram || system != v->system || state != v->state) {
            if (failed[v->cls]++ < 4)
                fprintf(stderr, "vector %u (%s, format %u): %s%s%s%s differ\n", i, class_name(v->cls), v->format,
                        before != v->before ? "seeded memory " : "", after != v->vram ? "video memory " : "",
                        system != v->system ? "system memory " : "", state != v->state ? "state " : "");
            failures++;
        }
        nv3_rig_destroy(r);
    }
    for (unsigned c = 0; c < 32; c++)
        if (failed[c])
            fprintf(stderr, "%s: %u of %u vectors differ\n", class_name(c), failed[c], per_class[c]);
    return count;
}

static unsigned
hex_pixel(const char *text)
{
    unsigned value = 0;

    for (unsigned i = 0; i < 4; i++)
        value = (value << 4) | (unsigned) (text[i] <= '9' ? text[i] - '0' : text[i] - 'a' + 10);
    return value;
}

static unsigned
channel(unsigned pixel, unsigned shift)
{
    const unsigned v = (pixel >> shift) & 31;

    return (v << 3) | (v >> 2);
}

static int
run_d3d0(void)
{
    const unsigned count = sizeof(nv3_d3d0_vectors) / sizeof(nv3_d3d0_vectors[0]);

    for (unsigned i = 0; i < count; i++) {
        const nv3_d3d0_vector_t *v     = &nv3_d3d0_vectors[i];
        nv3_rig_t               *r     = vector_card(2, v->world);
        uint64_t                 state = 0;
        unsigned                 sum = 0, off = 0;

        replay(r, &nv3_vector_ops[2 * v->first], v->count, v->data, &state);
        state = end_state(r, state);
        for (unsigned p = 0; p < NV3_D3D0_PIXELS; p++) {
            const unsigned expected = hex_pixel(v->target + 4 * p);
            const unsigned drawn    = vram16(r, (p / NV3_D3D0_SIZE) * NV3_D3D0_PITCH + 2 * (p % NV3_D3D0_SIZE));
            unsigned       most     = 0;

            for (unsigned shift = 0; shift < 15; shift += 5) {
                const unsigned a = channel(expected, shift), b = channel(drawn, shift);
                const unsigned d = a > b ? a - b : b - a;

                sum += d;
                most = d > most ? d : most;
            }
            off += most > 8;
        }
        const double mean = (double) sum / (3.0 * NV3_D3D0_PIXELS);
        if (mean > 0.5 || off * 200 > NV3_D3D0_PIXELS) {
            fprintf(stderr, "Direct3D vector %u: mean difference %.3f, %u pixels more than 8 off\n", i, mean, off);
            failures++;
        }
        if (states)
            printf("d3d0 %u 0x%016llx\n", i, (unsigned long long) state);
        else if (state != v->state) {
            fprintf(stderr, "Direct3D vector %u: state differs\n", i);
            failures++;
        }
        nv3_rig_destroy(r);
    }
    return count;
}

int
main(int argc, char **argv)
{
    states         = argc > 1 && !strcmp(argv[1], "states");
    const int d3d0 = argc > 1 && !strcmp(argv[1], "d3d0");
    const int ran  = states ? run_2d() + run_d3d0() : d3d0 ? run_d3d0()
                                                           : run_2d();

    if (failures)
        fprintf(stderr, "%d of %d vectors failed\n", failures, ran);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
