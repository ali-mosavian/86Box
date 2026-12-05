#
# 86Box    A hypervisor and IBM PC system emulator that specializes in
#          running old operating systems and software designed for IBM
#          PC systems and compatibles from 1981 through fairly recent
#          system designs based on the PCI bus.
#
#          This file is part of the 86Box distribution.
#
#          CMake build script for the tests of the SDL frontend.
#
# Authors: Ali Mosavian
#
#          Copyright 2026 Ali Mosavian.
#

# Its SDL code compiles against the SDL3 the build found, wherever that keeps its headers.
add_test(NAME Unix.SDL3Headers COMMAND ${CMAKE_COMMAND} --build ${PROJECT_BINARY_DIR} --target plat ui osd_backend)
