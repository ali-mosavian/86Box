/*The predictor with its LRU clock reachable, so a test can start it where
  2^32 predictions would have taken it*/
#include "../../src/codegen/codegen_bp.c"

void
codegen_bp_test_set_clock(uint64_t clock)
{
    p6_btb_clock = clock;
}
