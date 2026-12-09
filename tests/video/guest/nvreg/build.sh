#!/bin/sh
# Builds nvreg, the register-level guest cases, into $1 (default: ./out).
#   greg   Linux i386, static, no C library (sysfs resource0/1 of the board, port I/O through iopl)
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-$here/out}
mkdir -p "$out"
flags="-std=gnu99 -O2 -Wall -Wextra -ffreestanding -fno-builtin -march=pentium2 -mno-sse -mno-mmx"
cd "$here"
gcc -m32 $flags -fno-pic -no-pie -fno-stack-protector -fno-asynchronous-unwind-tables -nostdlib -static \
  -o "$out/greg" nvreg.c nvreg_bus.c nvreg_fifo.c nvreg_graph.c nvreg_display.c nvreg_class.c nvreg_linux.c
