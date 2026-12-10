#!/bin/sh
# build.sh OUT.EXE SOURCE.c...: a DOS guest program, its sources and this runtime compiled by clang for i386 (COFF),
# start.asm assembled by JWasm, linked by JWlink as an LE behind DOS/32A's stub. The program runs with DOS32A.EXE
# beside it or on the PATH. A compiler or linker warning fails the build.
#   CLANG   clang with the i386 target (default: clang)
#   JWASM   JWasm (default: jwasm on the PATH)
#   JWLINK  JWlink (default: jwlink on the PATH)
#   DOS32A  the directory holding DOS/32A's stub32a.exe
set -e
[ $# -ge 2 ] || { echo "build.sh OUT.EXE SOURCE.c..." >&2; exit 1; }
: "${DOS32A:?set DOS32A to the directory holding stub32a.exe}"
CLANG=${CLANG:-clang}
JWASM=${JWASM:-jwasm}
JWLINK=${JWLINK:-jwlink}
here=$(cd "$(dirname "$0")" && pwd)
exe=$(mkdir -p "$(dirname "$1")" && cd "$(dirname "$1")" && pwd)/$(basename "$1")
shift
obj=${exe%.*}.obj.d
mkdir -p "$obj"
flags="--target=i386-pc-win32 -march=pentium -mno-mmx -mno-sse -std=gnu11 -O2 -Wall -Wextra -Werror -ffreestanding
       -fno-builtin -fno-asynchronous-unwind-tables -fno-stack-protector -mno-stack-arg-probe -I$here"
"$JWASM" -q -c -Cp -Zg -omf -Fo"$obj/start.obj" "$here/start.asm"
echo "option quiet
format os2 le
name $exe
option stub=$DOS32A/stub32a.exe
file $obj/start.obj" > "$obj/link.lnk"
for c in "$here/dos.c" "$here/text.c" "$@"; do
    o=$obj/$(basename "${c%.c}").obj
    # shellcheck disable=SC2086
    "$CLANG" $flags -c "$c" -o "$o"
    echo "file $o" >> "$obj/link.lnk"
done
said=$("$JWLINK" "@$obj/link.lnk" 2>&1) || { echo "$said" >&2; exit 1; }
case "$said" in *Warning*) echo "$said" >&2; exit 1 ;; esac
echo "$exe"
