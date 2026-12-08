#!/bin/sh
# Builds the nvdisp guest programs into $1 (default: ./out).
#   gsys-cur.exe  inverting pointers (V1)        gsys-dpm.exe  monitor power, interlaced modes (V3)
#   gsys-ovl.exe  DirectDraw YUY2 overlay (V4)   gsys-pwr.exe  standby and resume (F2)
#   gsys-mode.exe mode sets, palette, gamma, double scan, EDID   gsys-flip.exe DirectDraw page flips
# Windows 98 and XP, no C runtime. gsys-xv.c (Xv overlay on Linux) needs the guest's libX11 and libXv: the Linux job
# builds it in the guest (gcc -O -o gsys-xv gsys-xv.c /usr/lib/libXv.so.1 /usr/lib/libX11.so.6); here it is only
# checked.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-$here/out}
mkdir -p "$out"
flags="-std=gnu99 -O2 -Wall -Wextra -ffreestanding -fno-builtin -march=pentium2 -mno-sse -mno-mmx"
win="i686-w64-mingw32-gcc $flags -nostdlib -mwindows -e __start
  -Wl,--major-subsystem-version,4,--minor-subsystem-version,0,--major-os-version,4,--minor-os-version,0"
libs="-luser32 -lgdi32 -lkernel32 -lgcc"
cd "$here"
for p in cur dpm ovl pwr mode flip; do
    $win -o "$out/gsys-$p.exe" gsys-$p.c gsys_win.c $libs
done
gcc -std=gnu99 -O -Wall -Wextra -fsyntax-only gsys-xv.c
