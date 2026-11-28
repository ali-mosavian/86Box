/*
 * Branch prediction.
 *
 * P6 (Agner Fog, "The microarchitecture of Intel, AMD and VIA CPUs", PPro/P2/P3
 * branch prediction): 512-entry BTB, 16 ways * 32 sets, set = address bits 4-8,
 * entry allocated on first execution. Each entry is a two-level adaptive
 * predictor: a 4-bit local history picks one of 16 two-bit saturating
 * counters, so any repeating pattern of period 5 or less is predicted
 * perfectly. A misprediction "usually costs between 10 and 20 clock cycles";
 * 15 is used. A branch missing from the BTB is predicted by the static rule
 * (backward taken, forward not taken).
 *
 * P5: 256 entries of one two-bit counter, direct mapped, 4 cycle mispredict
 * (Agner Fog: 4 clocks in the U-pipe, 5 in the V-pipe).
 */
#include <stdint.h>
#include <string.h>
#include <86box/86box.h>
#include "cpu.h"

#include "codegen_bp.h"

#define P6_BTB_SETS    32
#define P6_BTB_WAYS    16
#define P5_BTB_ENTRIES 256
#define P6_MISPREDICT  15
#define P5_MISPREDICT  4

int        codegen_bp_penalty;
static int bp_two_level;

/*A two-bit saturating counter's next value, at bits 2 * (counter * 2 + taken)
  of COUNTER_NEXT. Looked up rather than branched on: the host predicts the
  outcome of a branch no better than the guest's predictor does.*/
#define COUNTER_NEXT 0xed84u

static inline uint8_t
counter_next(uint8_t counter, int taken)
{
    return (COUNTER_NEXT >> ((counter * 2 + taken) * 2)) & 3;
}

/*A set's tags lie together, so a lookup reads 64 contiguous bytes instead of
  striding over every entry's counters.*/
typedef struct {
    uint32_t pc[P6_BTB_WAYS];
    uint64_t used[P6_BTB_WAYS]; /*LRU stamp; 32 bits wrap every few emulated minutes*/
    uint16_t valid;             /*a bit per way*/
    uint8_t  history[P6_BTB_WAYS];
    uint8_t  counter[P6_BTB_WAYS][16];
} p6_btb_set_t;

static p6_btb_set_t p6_btb[P6_BTB_SETS];
static uint64_t     p6_btb_clock;

/*The way a branch was last found in, by the low bits of its address. Only a
  hint: a valid way whose tag is pc is the one way holding pc, so a hint that
  checks out gives what searching the set would, and one that does not is
  searched past. Spares the search for nearly every branch.*/
#define P6_WAY_HINTS 4096
static uint8_t p6_way_hint[P6_WAY_HINTS];

static struct {
    uint32_t pc;
    uint8_t  valid;
    uint8_t  counter;
} p5_btb[P5_BTB_ENTRIES];

static int
bp_predict_p6(uint32_t pc, int taken, int backward)
{
    p6_btb_set_t *set  = &p6_btb[(pc >> 4) & (P6_BTB_SETS - 1)];
    uint8_t      *hint = &p6_way_hint[pc & (P6_WAY_HINTS - 1)];
    uint32_t      hits = 0;
    int           way  = *hint, victim = 0;

    if ((set->pc[way] != pc) || !((set->valid >> way) & 1)) {
        for (way = 0; way < P6_BTB_WAYS; way++)
            hits |= (uint32_t) (set->pc[way] == pc) << way;
        hits &= set->valid;
        way = hits ? __builtin_ctz(hits) : -1;
    }
    if (way >= 0) {
        uint8_t  *c         = &set->counter[way][set->history[way]];
        const int predicted = *c >> 1;

        *c                = counter_next(*c, taken);
        set->history[way] = ((set->history[way] << 1) | taken) & 15;
        set->used[way]    = ++p6_btb_clock;
        *hint             = way;
        return predicted;
    }
    if (set->valid != (1u << P6_BTB_WAYS) - 1)
        victim = __builtin_ctz(~set->valid);
    else {
        for (way = 1; way < P6_BTB_WAYS; way++) {
            if (set->used[way] < set->used[victim])
                victim = way;
        }
    }
    *hint = victim;
    set->valid |= 1u << victim;
    set->pc[victim]      = pc;
    set->used[victim]    = ++p6_btb_clock;
    set->history[victim] = taken;
    memset(set->counter[victim], 1, sizeof(set->counter[victim]));
    return backward;
}

static int
bp_predict_p5(uint32_t pc, int taken, int backward)
{
    const int slot = (pc ^ (pc >> 8)) & (P5_BTB_ENTRIES - 1);
    int       predicted;

    if (p5_btb[slot].valid && p5_btb[slot].pc == pc) {
        predicted            = p5_btb[slot].counter >> 1;
        p5_btb[slot].counter = counter_next(p5_btb[slot].counter, taken);
    } else {
        predicted            = backward;
        p5_btb[slot].valid   = 1;
        p5_btb[slot].pc      = pc;
        p5_btb[slot].counter = 1 + taken;
    }
    return predicted;
}

void
codegen_bp_set_model(int model)
{
    codegen_bp_penalty = (model == CODEGEN_BP_P6) ? P6_MISPREDICT : (model == CODEGEN_BP_P5) ? P5_MISPREDICT : 0;
    bp_two_level       = model == CODEGEN_BP_P6;
    memset(p6_btb, 0, sizeof(p6_btb));
    memset(p5_btb, 0, sizeof(p5_btb));
}

void
codegen_bp_resolve(uint32_t pc, uint32_t flags)
{
    const int taken    = flags & 1;
    const int backward = (flags >> 1) & 1;

    if (codegen_bp_penalty) {
        const int predicted = bp_two_level ? bp_predict_p6(pc, taken, backward) : bp_predict_p5(pc, taken, backward);

        cycles -= codegen_bp_penalty & -(predicted ^ taken);
    }
}
