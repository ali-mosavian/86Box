#!/bin/sh
# Tests for .ci/clang-wrappers.sh: a cross build's Clang wrappers keep their
# file times while Clang and the settings stay the same, as ccache tells
# compilers apart by them (rewriting them on every build made every compile
# miss), and change along with either. With ccache installed, also that
# wrappers a new build environment writes anew hit the cache, with the
# compiler check the ccache action sets (by time, nothing hit).
#   sh clang_wrappers_test.sh path/to/clang-wrappers.sh path/to/ccache/action.yml
. "$1"
T=$(mktemp -d "${TMPDIR:-/tmp}/clang-wrappers-test.XXXXXX")
trap 'rm -rf "$T"' EXIT
FAILS=0

check() {
    if eval "$2"; then
        echo "ok   $1"
    else
        echo "FAIL $1"
        FAILS=$((FAILS + 1))
    fi
}

# A Clang that prints its version from a file, preprocesses by printing the
# source, compiles by writing the object, and otherwise prints its arguments
mkdir -p "$T/bin" "$T/tc"
cat > "$T/bin/clang" << 'EOF'
#!/bin/sh
case " $* " in
    *" --version "*) cat "$(dirname "$0")/version" ;;
    *" -E "*) for file; do :; done; cat "$file" ;;
    *" -o "*) while [ "$1" != -o ]; do shift; done; echo object > "$2" ;;
    *) echo "$@" ;;
esac
EOF
chmod +x "$T/bin/clang"
echo "clang version 21.1.8" > "$T/bin/version"
PATH="$T/bin:$PATH"

# age: makes the wrappers older than $T/old; changed: lists those rewritten
age() {
    touch -t 200001010000 "$T/tc/"*
    touch -t 200001010001 "$T/old"
}
changed() {
    find "$T/tc" -type f -newer "$T/old" | LC_ALL=C sort
}

echo --target=x86_64-w64-mingw32 | make_clang_wrappers "$T/tc" x
check "the wrappers pass Clang the settings and the arguments" \
    '[ "$("$T/tc/x-clang" -c a.c)" = "--config=$T/tc/x.cfg -c a.c" ]'

age
echo --target=x86_64-w64-mingw32 | make_clang_wrappers "$T/tc" x
check "the same Clang and settings leave the wrappers' times" '[ -z "$(changed)" ]'

age
echo --target=aarch64-w64-mingw32 | make_clang_wrappers "$T/tc" x
check "new settings change the wrappers and their settings" \
    '[ "$(changed)" = "$(printf "%s\n" "$T/tc/x-clang" "$T/tc/x-clang++" "$T/tc/x.cfg")" ]'

age
echo "clang version 22.1.0" > "$T/bin/version"
echo --target=aarch64-w64-mingw32 | make_clang_wrappers "$T/tc" x
check "a new Clang changes the wrappers only" \
    '[ "$(changed)" = "$(printf "%s\n" "$T/tc/x-clang" "$T/tc/x-clang++")" ]'

# cached: compiles a.c with wrappers written anew, at time $1, through ccache;
# prints the cache hits
cached() {
    rm -rf "$T/tc" && mkdir "$T/tc"
    echo --target=aarch64-w64-mingw32 | make_clang_wrappers "$T/tc" x
    touch -t "$1" "$T/tc/"*
    ccache -z > /dev/null
    (cd "$T/src" && ccache "$T/tc/x-clang" -c a.c -o a.o)
    ccache --print-stats | awk '$1 ~ /^(direct|preprocessed)_cache_hit$/ { hits += $2 } END { print hits + 0 }'
}
if command -v ccache > /dev/null; then
    mkdir "$T/src"
    echo "int a;" > "$T/src/a.c"
    CCACHE_COMPILERCHECK=$(sed -n 's/.*echo "CCACHE_COMPILERCHECK=\(.*\)".*/\1/p' "$2")
    CCACHE_DIR="$T/ccache"
    export CCACHE_COMPILERCHECK="${CCACHE_COMPILERCHECK:-mtime}" CCACHE_DIR # mtime: ccache's default
    cached 200001010000 > /dev/null
    check "wrappers written anew hit the compiler cache" '[ "$(cached 200101010000)" = 1 ]'
else
    echo "skip wrappers written anew hit the compiler cache: no ccache"
fi

[ $FAILS -eq 0 ]
