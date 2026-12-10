#!/bin/sh
# Builds rreg, the Radeon R100 register-level guest cases, into $1 (default: ./out).
#   rreg   Linux i386, static, no C library (sysfs resource0/2 of the board, port E9h through iopl)
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-$here/out}
mkdir -p "$out"
flags="-std=gnu99 -O2 -Wall -Wextra -ffreestanding -fno-builtin -march=pentium2 -mno-sse -mno-mmx"
cd "$here"
gcc -m32 $flags -fno-pic -no-pie -fno-stack-protector -fno-asynchronous-unwind-tables -nostdlib -static \
  -o "$out/rreg" rreg_*.c
