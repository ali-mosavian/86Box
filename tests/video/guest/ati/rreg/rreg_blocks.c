/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          rreg's blocks in the order they run: the core's own checks
 *          first, then one entry a block (rreg_<block>.c).
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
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
