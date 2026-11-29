#!/bin/sh
# Build a dependency the host's package manager lacks, pinned to one commit,
# into a cache shared by every worktree, and print its install prefix:
#
#   scripts/build-dep.sh NAME          build it unless cached, print the prefix
#   scripts/build-dep.sh --print NAME  print the prefix, building nothing
#
#   cmake -B build -DCMAKE_PREFIX_PATH="$(scripts/build-dep.sh sdl3)"
#
# NAME is sdl3, spirv-cross or shadercross (SDL_shadercross, which turns
# SPIR-V into the Metal shading language for SDL's GPU API). Prefer a system
# package where there is one; this is for hosts without, such as Ubuntu 24.04
# for SDL3. The prefix is the only output on stdout; build logs go to stderr.
#
# Trees live in ${XDG_CACHE_HOME:-$HOME/.cache}/86box/NAME-KEY, KEY naming this
# script, which holds every pin and recipe, and NAME's dependencies' trees: a
# changed pin or recipe builds new trees and nothing goes stale
# (scripts/build-dep-cache.sh).
set -e
SCRIPTS=$(cd "$(dirname "$0")" && pwd)
CACHE=${XDG_CACHE_HOME:-$HOME/.cache}/86box
CMAKE=${CMAKE:-cmake}

PRINT=0
if [ "$1" = --print ]; then
    PRINT=1
    shift
fi
NAME=$1

case "$NAME" in
    sdl3)
        REPO=https://github.com/libsdl-org/SDL.git
        PIN=f00dc919ca35b9756316e86c4777392de442f9b2 # release-3.4.20
        DEPS=
        ARGS="-DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF"
        ;;
    spirv-cross)
        REPO=https://github.com/KhronosGroup/SPIRV-Cross.git
        PIN=1a6169566c73d3da552748fc372fe2bbb856e46e # the commit SDL_shadercross pins
        DEPS=
        ARGS="-DSPIRV_CROSS_SHARED=ON -DSPIRV_CROSS_CLI=ON -DSPIRV_CROSS_ENABLE_TESTS=OFF"
        ;;
    shadercross)
        REPO=https://github.com/libsdl-org/SDL_shadercross.git
        PIN=1ff05bec573988a98ef9e0260b4da44f512b8367
        DEPS="sdl3 spirv-cross"
        # DXC compiles HLSL only; the shaders here are GLSL
        ARGS="-DSDLSHADERCROSS_DXC=OFF -DSDLSHADERCROSS_VENDORED=OFF -DSDLSHADERCROSS_INSTALL=ON"
        ;;
    *)
        echo "usage: build-dep.sh [--print] sdl3|spirv-cross|shadercross" >&2
        exit 2
        ;;
esac

# the dependencies' trees, built first unless only printing
PREFIXES=
for DEP in $DEPS; do
    if [ $PRINT = 1 ]; then
        P=$("$SCRIPTS/build-dep.sh" --print "$DEP")
    else
        P=$("$SCRIPTS/build-dep.sh" "$DEP")
    fi
    PREFIXES="${PREFIXES:+$PREFIXES;}$P"
done
KEY=$({ cat "$0"; echo "$NAME"; echo "$PREFIXES"; } | git hash-object --stdin | cut -c1-12)
DIR=$CACHE/$NAME-$KEY
if [ $PRINT = 1 ]; then
    echo "$DIR"
    exit 0
fi

# stdout carries the prefix alone
exec 3>&1 1>&2
. "$SCRIPTS/build-dep-cache.sh"

# build PREFIX: the pinned commit, configured, built and installed into PREFIX,
# whose programs find its libraries and its dependencies' without a library path
build() {
    SRC=$(mktemp -d "${TMPDIR:-/tmp}/86box-dep.XXXXXX")
    git init -q "$SRC"
    git -C "$SRC" fetch -q --depth 1 "$REPO" "$PIN" &&
        git -C "$SRC" checkout -q FETCH_HEAD &&
        # shellcheck disable=SC2086
        "$CMAKE" -S "$SRC" -B "$SRC/build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$1" \
            -DCMAKE_INSTALL_LIBDIR=lib -DCMAKE_INSTALL_RPATH="$1/lib" -DCMAKE_INSTALL_RPATH_USE_LINK_PATH=ON \
            -DCMAKE_PREFIX_PATH="$PREFIXES" $ARGS &&
        "$CMAKE" --build "$SRC/build" --parallel &&
        "$CMAKE" --install "$SRC/build"
    STATUS=$?
    rm -rf "$SRC"
    return $STATUS
}
cached "$DIR" build
echo "$DIR" >&3
