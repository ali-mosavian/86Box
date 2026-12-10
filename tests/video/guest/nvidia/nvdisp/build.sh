#!/bin/sh
# Builds the nvdisp guest programs into $1 (default: ./out).
#   gsys-cur.exe  inverting pointers (V1)        gsys-dpm.exe  monitor power, interlaced modes (V3)
#   gsys-ovl.exe  DirectDraw YUY2 overlay (V4)   gsys-pwr.exe  standby and resume (F2)
#   gsys-mode.exe mode sets, palette, gamma, double scan, EDID   gsys-flip.exe DirectDraw page flips
#   gsys-desk.exe YV12 and HD YUY2 overlays, 1600x1200, a full-screen DOS box
#   gsys-vbe.com  the DOS box's VBE pan
# Windows 98 and XP, no C runtime; gsys-vbe.com is a 16-bit DOS program (gcc -m16, no C library). gsys-xv.c (Xv
# overlay on Linux) needs the guest's libX11 and libXv: the Linux job builds it in the guest (gcc -O -o gsys-xv
# gsys-xv.c /usr/lib/libXv.so.1 /usr/lib/libX11.so.6); here it is only checked.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-$here/out}
mkdir -p "$out"
flags="-std=gnu99 -O2 -Wall -Wextra -ffreestanding -fno-builtin -march=pentium2 -mno-sse -mno-mmx"
win="i686-w64-mingw32-gcc $flags -nostdlib -mwindows -e __start
  -Wl,--major-subsystem-version,4,--minor-subsystem-version,0,--major-os-version,4,--minor-os-version,0"
libs="-luser32 -lgdi32 -lkernel32 -lgcc"
cd "$here"
for p in cur dpm pwr mode flip; do
    $win -o "$out/gsys-$p.exe" gsys-$p.c gsys_win.c $libs
done
for p in ovl desk; do
    $win -o "$out/gsys-$p.exe" gsys-$p.c gsys_win.c gsys_yuv.c $libs
done
# The .COM: 16-bit code at 100h, the entry first (gsys-vbe.c's top-level asm), text, read-only data and data.
gcc -std=gnu99 -m16 -march=i386 -Os -Wall -Wextra -ffreestanding -fno-builtin -fno-pic -fno-pie -fno-stack-protector \
  -fno-asynchronous-unwind-tables -fcf-protection=none -fno-toplevel-reorder -fno-reorder-functions \
  -fomit-frame-pointer -c -o "$out/gsys-vbe.o" gsys-vbe.c
ld -m elf_i386 -N --no-warn-rwx-segments -Ttext=0x100 -e _start -o "$out/gsys-vbe.elf" "$out/gsys-vbe.o"
objcopy -O binary -j .text -j .rodata -j .data "$out/gsys-vbe.elf" "$out/gsys-vbe.com"
rm -f "$out/gsys-vbe.o" "$out/gsys-vbe.elf"
gcc -std=gnu99 -O -Wall -Wextra -fsyntax-only gsys-xv.c
