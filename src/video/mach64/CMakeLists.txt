#
# 86Box    A hypervisor and IBM PC system emulator that specializes in
#          running old operating systems and software designed for IBM
#          PC systems and compatibles from 1981 through fairly recent
#          system designs based on the PCI bus.
#
#          This file is part of the 86Box distribution.
#
#          CMake build script.
#

# The Mach64 card behind mach64_card_api.h: registers, 2D, 3D, bus master
# and CRTC, independent of the emulator.
add_library(mach64card OBJECT
    mach64_3d.cpp
    mach64_3d_state.cpp
    mach64_bm.cpp
    mach64_card.cpp
    mach64_card_api.cpp
    mach64_chip.cpp
    mach64_clock.cpp
    mach64_crtc.cpp
    mach64_gui.cpp
    mach64_overlay.cpp
    mach64_vga.cpp
)

target_link_libraries(86Box mach64card)
