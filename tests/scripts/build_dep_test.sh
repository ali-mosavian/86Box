#!/bin/sh
# Tests for scripts/build-dep.sh --print: where a dependency's tree goes, and
# that a changed recipe names a new tree. Nothing is fetched or built.
#   sh build_dep_test.sh path/to/scripts
T=$(mktemp -d "${TMPDIR:-/tmp}/build-dep-test.XXXXXX")
trap 'rm -rf "$T"' EXIT
cp "$1/build-dep.sh" "$1/build-dep-cache.sh" "$T"
export XDG_CACHE_HOME="$T/cache"
FAILS=0

check() {
    if eval "$2"; then
        echo "ok   $1"
    else
        echo "FAIL $1"
        FAILS=$((FAILS + 1))
    fi
}

a=$(sh "$T/build-dep.sh" --print sdl3)
check "a tree is NAME-KEY in the 86box cache" 'case "$a" in "$T/cache/86box/sdl3-"????????????) true ;; *) false ;; esac'
check "the same recipe names the same tree" '[ "$(sh "$T/build-dep.sh" --print sdl3)" = "$a" ]'
check "nothing is built" '[ ! -e "$T/cache" ]'

s=$(sh "$T/build-dep.sh" --print shadercross)
sed 's/-DSDL_TESTS=OFF/-DSDL_TESTS=OFF -DSDL_CHANGED=ON/' "$1/build-dep.sh" > "$T/build-dep.sh"
check "a changed recipe names a new tree" '[ "$(sh "$T/build-dep.sh" --print sdl3)" != "$a" ]'
check "and new trees for what depends on it" '[ "$(sh "$T/build-dep.sh" --print shadercross)" != "$s" ]'

if sh "$T/build-dep.sh" --print nosuch 2> /dev/null; then status=0; else status=$?; fi
check "an unknown dependency is a usage error" '[ $status -eq 2 ]'

[ $FAILS -eq 0 ]
