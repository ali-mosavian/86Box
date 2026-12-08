#!/bin/sh
# Builds the nvclass guest programs into $1 (default: ./out).
#   nvclass9.exe  Windows 95/98, NV4 and later (nvarch32.dll NvIoControl)
#   nvclass3.exe  NV3: Windows 95/98 (NV3RM.VXD), Windows 2000/XP (nv3.dll escapes)
#   nvclassx.exe  Windows 2000/XP (ExtEscape into nv4_disp.dll)
#   nvclass       Linux i386, static, no C library (/dev/nvidiactl)
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-$here/out}
mkdir -p "$out"
common="nvclass_core.c nvclass_ref.c nvclass_2d.c nvclass_3d.c nvclass_pgraph.c nvclass_chan.c"
flags="-std=gnu99 -O2 -Wall -Wextra -ffreestanding -fno-builtin -march=pentium2 -mno-sse -mno-mmx"
win="i686-w64-mingw32-gcc $flags -nostdlib -mwindows -e __start
  -Wl,--major-subsystem-version,4,--minor-subsystem-version,0,--major-os-version,4,--minor-os-version,0"
cd "$here"
$win -o "$out/nvclass9.exe" $common nvclass_push.c nvclass_win32.c nvclass_win9x.c -lkernel32 -lgcc
$win -o "$out/nvclass3.exe" $common nvclass_push.c nvclass_win32.c nvclass_nv3.c -lkernel32 -luser32 -lgdi32 -lgcc
$win -o "$out/nvclassx.exe" $common nvclass_push.c nvclass_win32.c nvclass_xp.c -lkernel32 -luser32 -lgdi32 -lgcc
gcc -m32 $flags -fno-pic -no-pie -fno-stack-protector -fno-asynchronous-unwind-tables -nostdlib -static \
  -o "$out/nvclass" $common nvclass_push.c nvclass_linux.c
