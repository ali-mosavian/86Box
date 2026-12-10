#!/bin/sh
# build.sh OUTDIR: builds TDGLIDE.EXE (DOS/4GW) with Open Watcom 1.9 and the Glide 2.4 SDK's DOS import library.
#   WATCOM     Open Watcom 1.9 (binl/, h/, lib386/ from its installer)
#   GLIDE_SDK  the SDK's Glide directory (Src/Sst1/include, Lib/Dos/Register/glide2x.lib)
# The SDK's headers are copied to OUTDIR/inc with lower-case names, as the sources include them.
set -e
OUT=$(mkdir -p "$1" && cd "$1" && pwd)
SRC=$(cd "$(dirname "$0")" && pwd)
: "${WATCOM:?set WATCOM to Open Watcom 1.9}" "${GLIDE_SDK:?set GLIDE_SDK to the Glide 2.4 SDK's Glide directory}"
export WATCOM PATH="$WATCOM/binl:$WATCOM/binw:$PATH" INCLUDE="$WATCOM/h"
mkdir -p "$OUT/inc" "$OUT/obj"
for f in "$GLIDE_SDK"/Src/Sst1/include/*; do
    cp "$f" "$OUT/inc/$(basename "$f" | tr A-Z a-z)"
done
OBJS=
for c in tdglide_core tdglide_glide tdglide_ref tdglide_texel tdglide_texmem tdglide_lfb tdglide_suite tdglide_dos; do
    wcc386 -q -bt=dos -zq -w4 -ox -5r -fp5 -i="$OUT/inc" "$SRC/$c.c" -fo="$OUT/obj/$c.obj"
    OBJS="$OBJS file $OUT/obj/$c.obj"
done
# shellcheck disable=SC2086
wlink system dos4g option quiet option nocaseexact option stack=64k name "$OUT/TDGLIDE.EXE" $OBJS \
    library "$GLIDE_SDK/Lib/Dos/Register/glide2x.lib"
echo "$OUT/TDGLIDE.EXE"
