#!/bin/sh
# Builds the ATI Direct3D and DirectDraw probes into $1 (default: ./out), one Win32 EXE each, for Windows 98 and XP.
# They take no C library: kernel32, user32 and gdi32 are linked, the DirectX DLLs loaded at run time and
# opengl32.dll linked by GLSTATE.EXE.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-$here/out}
mkdir -p "$out"
cc="i686-w64-mingw32-gcc -Os -nostdlib -mwindows -e _start@0"
cd "$here"
for p in bumpenv cubeenv light mstage rstate vblend wdepth; do
    $cc $p.c -ldxguid -lkernel32 -luser32 -lgdi32 -lgcc -o "$out/$(echo $p | tr a-z A-Z).EXE"
done
for p in tween texstate; do
    $cc $p.c -lkernel32 -luser32 -lgdi32 -lgcc -o "$out/$(echo $p | tr a-z A-Z).EXE"
done
$cc ddovl.c -lkernel32 -luser32 -lgdi32 -o "$out/DDOVL.EXE"
$cc glstate.c -lopengl32 -lkernel32 -luser32 -lgdi32 -lgcc -o "$out/GLSTATE.EXE"
