// SPDX-License-Identifier: GPL-2.0-or-later
// Drives a fixed branch trace through the production branch predictor and the
// predictor as first written (commit e3e6a1542, with 64-bit LRU stamps), and
// checks that every branch is charged the same misprediction penalty.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

extern "C" {
#include <86box/86box.h>
#include "cpu.h"
#include "../../src/codegen/codegen_bp.h"
void codegen_bp_test_set_clock(uint64_t clock);
}

cpu_state_t cpu_state;

namespace {

namespace ref {

struct p6_entry {
    uint32_t pc;
    uint64_t used;
    uint8_t  valid;
    uint8_t  history;
    uint8_t  counter[16];
};
p6_entry p6_btb[32][16];
uint64_t p6_btb_clock;

struct p5_entry {
    uint32_t pc;
    uint8_t  valid;
    uint8_t  counter;
};
p5_entry p5_btb[256];

void
reset()
{
    std::memset(p6_btb, 0, sizeof(p6_btb));
    std::memset(p5_btb, 0, sizeof(p5_btb));
}

int
predict_p6(uint32_t pc, int taken, int backward)
{
    const int set = (pc >> 4) & 31;
    int       way, victim = 0;

    for (way = 0; way < 16; way++) {
        if (p6_btb[set][way].valid && p6_btb[set][way].pc == pc) {
            uint8_t  *c         = &p6_btb[set][way].counter[p6_btb[set][way].history];
            const int predicted = *c >= 2;

            if (taken && *c < 3)
                (*c)++;
            else if (!taken && *c > 0)
                (*c)--;
            p6_btb[set][way].history = ((p6_btb[set][way].history << 1) | taken) & 15;
            p6_btb[set][way].used    = ++p6_btb_clock;
            return predicted;
        }
    }
    for (way = 0; way < 16; way++) {
        if (!p6_btb[set][way].valid) {
            victim = way;
            break;
        }
        if (p6_btb[set][way].used < p6_btb[set][victim].used)
            victim = way;
    }
    std::memset(&p6_btb[set][victim], 0, sizeof(p6_btb[set][victim]));
    p6_btb[set][victim].valid   = 1;
    p6_btb[set][victim].pc      = pc;
    p6_btb[set][victim].used    = ++p6_btb_clock;
    p6_btb[set][victim].history = taken;
    std::memset(p6_btb[set][victim].counter, 1, sizeof(p6_btb[set][victim].counter));
    return backward;
}

int
predict_p5(uint32_t pc, int taken, int backward)
{
    const int slot = (pc ^ (pc >> 8)) & 255;
    int       predicted;

    if (p5_btb[slot].valid && p5_btb[slot].pc == pc) {
        predicted = p5_btb[slot].counter >= 2;
        if (taken && p5_btb[slot].counter < 3)
            p5_btb[slot].counter++;
        else if (!taken && p5_btb[slot].counter > 0)
            p5_btb[slot].counter--;
    } else {
        predicted            = backward;
        p5_btb[slot].valid   = 1;
        p5_btb[slot].pc      = pc;
        p5_btb[slot].counter = taken ? 2 : 1;
    }
    return predicted;
}

} // namespace ref

struct rng {
    uint64_t s;
    uint32_t next()
    {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        return (uint32_t) (s >> 32);
    }
    uint32_t below(uint32_t n) { return next() % n; }
};

struct site {
    uint32_t pc;
    int      backward;
    int      period;  // > 0: repeats pattern; 0: random with bias
    uint32_t pattern; // the outcomes of one period, or the taken threshold out of 256
    uint32_t step;
};

struct branch {
    uint32_t pc;
    uint32_t flags;
};

// Loops with short periods (the local history learns them), branches with
// random or biased outcomes, more branches than the BTB holds crowded into a
// few sets (LRU replacement), branches whose addresses share their low 12 bits
// (the P6 way hint) and the zero address.
std::vector<branch>
make_trace(uint64_t seed, size_t n)
{
    rng               r { seed };
    std::vector<site> sites;

    for (int i = 0; i < 64; i++)
        sites.push_back({ r.next() & 0xfffff, (int) r.below(2), 1 + (int) r.below(8), r.next(), 0 });
    for (int i = 0; i < 64; i++)
        sites.push_back({ r.next(), (int) r.below(2), 0, r.below(257), 0 });
    for (int i = 0; i < 700; i++) {
        const uint32_t set = (i & 3) * 9;
        sites.push_back({ (r.next() & ~0x1f0u) | (set << 4), (int) r.below(2), (i & 1) ? 0 : 1 + (int) r.below(6), r.next() & 0xff, 0 });
    }
    for (int i = 0; i < 32; i++) {
        const uint32_t low = r.next() & 0xfff;
        for (uint32_t k = 0; k < 4; k++)
            sites.push_back({ low | (k << 12) | (r.next() & 0xffff0000u), (int) r.below(2), 0, r.below(257), 0 });
    }
    sites.push_back({ 0, 0, 0, 128, 0 });
    sites.push_back({ 0x10, 1, 3, 5, 0 });

    std::vector<branch> trace;
    trace.reserve(n);
    // Every tag is zero while the BTB is empty
    for (int i = 0; i < 16; i++)
        trace.push_back({ 0, r.below(2) });
    while (trace.size() < n) {
        site          &s     = sites[r.below((uint32_t) sites.size())];
        const uint32_t burst = (s.period > 0) ? 1 + r.below(40) : 1 + r.below(4);

        for (uint32_t i = 0; i < burst && trace.size() < n; i++) {
            int taken;

            if (s.period > 0)
                taken = (s.pattern >> (s.step++ % s.period)) & 1;
            else
                taken = r.below(256) < s.pattern;
            trace.push_back({ s.pc, (uint32_t) (taken | (s.backward << 1)) });
        }
    }
    return trace;
}

int failures;

void
check_model(const char *name, int model, int penalty, int (*reference)(uint32_t, int, int), uint64_t seed)
{
    const std::vector<branch> trace = make_trace(seed, 2000000);
    long                      charged = 0;

    codegen_bp_set_model(model);
    ref::reset();
    if (codegen_bp_penalty != penalty) {
        std::fprintf(stderr, "%s: penalty %d, expected %d\n", name, codegen_bp_penalty, penalty);
        failures++;
        return;
    }
    cycles = 0;
    for (size_t i = 0; i < trace.size(); i++) {
        const int taken    = trace[i].flags & 1;
        const int backward = (trace[i].flags >> 1) & 1;
        const int expected = (reference(trace[i].pc, taken, backward) != taken) ? penalty : 0;
        const int before   = cycles;

        codegen_bp_resolve(trace[i].pc, trace[i].flags);
        if (before - cycles != expected) {
            std::fprintf(stderr, "%s: branch %zu at %08x (taken %d) charged %d cycles, expected %d\n",
                         name, i, trace[i].pc, taken, before - cycles, expected);
            failures++;
            return;
        }
        charged += expected;
    }
    // A trace the predictor gets all right or all wrong checks little
    if (charged < (long) trace.size() / 50 * penalty || charged > (long) trace.size() / 2 * penalty) {
        std::fprintf(stderr, "%s: %ld cycles charged over %zu branches\n", name, charged, trace.size());
        failures++;
    }
}

} // namespace

int
charge(uint32_t pc)
{
    const int before = cycles;

    codegen_bp_resolve(pc, 1);
    return before - cycles;
}

// After 2^32 predictions a 32-bit LRU clock wrapped: the entries used since
// read as the oldest, so a new branch evicted the most recently used one.
void
check_lru_across_clock_wrap()
{
    // Sixteen forward branches, always taken, filling set 5; five hits teach
    // each one's counters to predict taken, which the static rule does not
    uint32_t a[17];

    for (uint32_t i = 0; i < 17; i++)
        a[i] = (i << 9) | (5 << 4);
    codegen_bp_set_model(CODEGEN_BP_P6);
    codegen_bp_test_set_clock(0);
    for (int i = 0; i < 16; i++)
        for (int k = 0; k < 6; k++)
            charge(a[i]);
    codegen_bp_test_set_clock(0xffffffffu);
    for (int i = 1; i < 16; i++)
        charge(a[i]);
    // a[0] is the least recently used, so the new branch takes its way
    charge(a[16]);
    for (int i = 1; i < 16; i++) {
        if (charge(a[i])) {
            std::fprintf(stderr, "LRU across the clock wrap: branch %d was evicted in place of branch 0\n", i);
            failures++;
            return;
        }
    }
    if (charge(a[0]) != 15) {
        std::fprintf(stderr, "LRU across the clock wrap: branch 0 was kept\n");
        failures++;
    }
}

int
main()
{
    check_lru_across_clock_wrap();
    check_model("P6", CODEGEN_BP_P6, 15, ref::predict_p6, 1);
    // Selecting the model again empties the BTB; the LRU clock runs on
    check_model("P6 after reset", CODEGEN_BP_P6, 15, ref::predict_p6, 2);
    check_model("P5", CODEGEN_BP_P5, 4, ref::predict_p5, 3);

    codegen_bp_set_model(CODEGEN_BP_NONE);
    cycles = 0;
    for (const branch &b : make_trace(4, 10000))
        codegen_bp_resolve(b.pc, b.flags);
    if (codegen_bp_penalty != 0 || cycles != 0) {
        std::fprintf(stderr, "no model: penalty %d, %d cycles charged\n", codegen_bp_penalty, -cycles);
        failures++;
    }

    if (failures)
        std::fprintf(stderr, "%d failures\n", failures);
    return failures ? 1 : 0;
}
