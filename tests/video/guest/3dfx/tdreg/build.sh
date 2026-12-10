#!/bin/sh
# build.sh OUTDIR: builds TDREG.EXE, tdreg's DOS/32A program, with the guest DOS runtime (tests/video/guest/dos,
# whose build.sh names the tools it needs).
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-$here/out}
sh "$here/../../dos/build.sh" "$out/TDREG.EXE" "$here"/tdreg*.c
