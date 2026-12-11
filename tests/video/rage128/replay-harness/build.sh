#!/usr/bin/env bash
#
# 86Box    A hypervisor and IBM PC system emulator that specializes in
#          running old operating systems and software designed for IBM
#          PC systems and compatibles from 1981 through fairly recent
#          system designs based on the PCI bus.
#
#          This file is part of the 86Box distribution.
#
#          ATI Rage 128 Pro -- build script for the capture replay
#          harness.
#
# Authors: skiretic.
#
#          Copyright 2026 skiretic.
#

# Build the Rage 128 offline capture replay harness.
#
# Compiles the device sources at ../../../../src and shares host_stubs.c
# and include/ with ../reg-harness, so both use the same host services.
# Real pthread-backed 86Box thread primitives come from src/unix/unix_thread.c.
#
# -ffp-contract=off matches the production build flags for these files.
#
# -O2 rather than the register harness's -O1: a replay processes tens of
# millions of records and the difference is minutes.
set -euo pipefail
cd "$(dirname "$0")"
CC="${CC:-clang}"
# multi-word CC (e.g. CC='clang -arch x86_64'): the quoted "$CC" below must
# stay quoted, so route through a generated one-line wrapper script
case "$CC" in *" "*) CCW=$(mktemp); printf '#!/bin/sh\nexec %s "$@"\n' "$CC" >"$CCW"; chmod +x "$CCW"; CC="$CCW";; esac
SRC=../../../../src
STUBS=../reg-harness

# the triangle pipeline on its software backend, with the span compiler
# for the host where there is one, as src/video/gfx3d/CMakeLists.txt
# builds it
GFX3D="$SRC/video/gfx3d"
GFX3D_SRCS="$GFX3D/gfx3d_batch.c $GFX3D/gfx3d_combine.c $GFX3D/gfx3d_format.c $GFX3D/gfx3d_raster.c
    $GFX3D/gfx3d_renderer.c $GFX3D/gfx3d_software.c $GFX3D/gfx3d_state.c $GFX3D/gfx3d_texture.c
    $GFX3D/jit/gfx3d_jit.c $GFX3D/gpu/gfx3d_atlas.c $GFX3D/gpu/gfx3d_texcache.c"
GFX3D_JIT=""
case "$(uname -m)" in
    x86_64|amd64) GFX3D_JIT="-DGFX3D_JIT_X86_64 $GFX3D/jit/gfx3d_jit_rules.c $GFX3D/jit/gfx3d_jit_x86_64.c
        $GFX3D/jit/gfx3d_jit_x86_64_color.c $GFX3D/jit/gfx3d_jit_x86_64_combine.c
        $GFX3D/jit/gfx3d_jit_x86_64_soa.c $GFX3D/jit/gfx3d_jit_x86_64_texture.c" ;;
    arm64|aarch64) GFX3D_JIT="-DGFX3D_JIT_ARM64 $GFX3D/jit/gfx3d_jit_rules.c $GFX3D/jit/gfx3d_jit_arm64.c
        $GFX3D/jit/gfx3d_jit_arm64_color.c $GFX3D/jit/gfx3d_jit_arm64_combine.c
        $GFX3D/jit/gfx3d_jit_arm64_soa.c $GFX3D/jit/gfx3d_jit_arm64_texture.c" ;;
esac

"$CC" -O2 -g -ffp-contract=off -fno-common -Wall -Wno-unused-function \
    -I "$STUBS/include" -I "$SRC/include" -I "$SRC/video" -I "$SRC/cpu" -I "$SRC" \
    -DREG_HARNESS -DENABLE_RAGE128_LOG=1 \
    -o replay \
    replay.c \
    "$STUBS/host_stubs.c" \
    "$SRC/video/ati/vid_ati_rage128_vga.c" \
    "$SRC/video/ati/vid_ati_rage128_display.c" \
    "$SRC/video/ati/vid_ati_rage128_ov0.c" \
    "$SRC/video/ati/vid_ati_rage128_2d.c" \
    "$SRC/video/ati/vid_ati_2d.c" \
    "$SRC/video/ati/vid_ati_rage128_pm4.c" \
    "$SRC/video/ati/vid_ati_rage128_3d.c" \
    "$SRC/video/ati/vid_ati_rage128_mpeg.c" \
    "$SRC/video/ati/vid_ati_rage128_i2c.c" \
    "$SRC/video/ati/vid_ati_rage128_bm.c" \
    "$SRC/video/ati/vid_ati_rage128_vip.c" \
    "$SRC/video/ati/vid_ati_rage128_cap.c" \
    "$SRC/video/ati/vid_ati_rage128_raster.c" \
    "$SRC/video/ati/vid_ati_rage128_mem.c" \
    "$SRC/video/ati/vid_ati_rage128_gfx3d.c" \
    "$SRC/video/ati/vid_ati_bm.c" \
    "$SRC/video/ati/vid_ati_cursor.c" \
    "$SRC/video/ati/vid_ati_i2c.c" \
    "$SRC/video/ati/vid_ati_idct.c" \
    "$SRC/video/ati/vid_ati_mpeg.c" \
    "$SRC/video/ati/vid_ati_lane.c" \
    "$SRC/video/ati/vid_ati_pci.c" \
    "$SRC/video/ati/vid_ati_vram.c" \
    -I "$GFX3D" -I "$GFX3D/gpu" -I "$GFX3D/shaders" $GFX3D_SRCS $GFX3D_JIT \
    "$SRC/device/i2c.c" \
    "$SRC/device/i2c_gpio.c" \
    "$SRC/mem/i2c_eeprom.c" \
    "$SRC/video/vid_ddc.c" \
    "$SRC/unix/unix_thread.c" \
    -lpthread -lm
echo "built $(pwd)/replay"
