#!/bin/sh
# Tests for .ci/clang-wrappers.sh: a cross build's Clang wrappers keep their
# file times while Clang and the settings stay the same, as ccache tells
# compilers apart by them (rewriting them on every build made every compile
# miss), and change along with either.
#   sh clang_wrappers_test.sh path/to/clang-wrappers.sh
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

# A Clang that prints its version from a file, and otherwise its arguments
mkdir -p "$T/bin" "$T/tc"
cat > "$T/bin/clang" << 'EOF'
#!/bin/sh
if [ "$1" = --version ]; then cat "$(dirname "$0")/version"; else echo "$@"; fi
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

[ $FAILS -eq 0 ]
