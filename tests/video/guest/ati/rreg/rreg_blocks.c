/* SPDX-License-Identifier: GPL-2.0-or-later */
/* rreg's blocks in the order they run: the core's own checks first, then one entry a block (rreg_<block>.c). */
#include "rreg.h"

const rr_block rr_blocks[] = {
    { "core",   rr_cases_core   },
    { "bus",    rr_cases_bus    },
    { "cp",     rr_cases_cp     },
    { "2d",     rr_cases_2d     },
    { "2dpkt",  rr_cases_2dpkt  },
    { "3dgeom", rr_cases_3dgeom },
    { "3dtex",  rr_cases_3dtex  },
    { "tcl",    rr_cases_tcl    },
    { "mpeg",   rr_cases_mpeg   },
    { "disp",   rr_cases_disp   },
    { "ovl",    rr_cases_ovl    },
    { 0,        0               }
};
