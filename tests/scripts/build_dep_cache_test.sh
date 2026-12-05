#!/bin/sh
# Tests for scripts/build-dep-cache.sh: a cached tree is complete or absent,
# concurrent callers build it once, and a dead owner's lock is taken over.
#   sh build_dep_cache_test.sh path/to/build-dep-cache.sh
. "$1"
T=$(mktemp -d "${TMPDIR:-/tmp}/build-dep-cache-test.XXXXXX")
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

# make_tree DIR: one file, and one line in $T/runs per call
make_tree() {
    echo run >> "$T/runs"
    sleep 1
    echo tree > "$1/file"
}

fail_tree() {
    echo half > "$1/file"
    return 1
}

cached "$T/a" make_tree
check "a producer's tree is complete" '[ -f "$T/a/.complete" ] && [ "$(cat "$T/a/file")" = tree ]'
check "the lock is gone" '[ ! -e "$T/a.lock" ]'
cached "$T/a" make_tree
check "a complete tree is not made again" '[ "$(wc -l < "$T/runs")" -eq 1 ]'

if cached "$T/b" fail_tree; then status=0; else status=1; fi
check "a failed producer fails the call" '[ $status -eq 1 ]'
check "a failed producer leaves no tree" '[ ! -e "$T/b" ] && [ ! -e "$T/b.lock" ]'

: > "$T/runs"
for i in 1 2 3 4; do
    (cached "$T/c" make_tree) &
done
wait
check "concurrent callers make the tree once" '[ "$(wc -l < "$T/runs")" -eq 1 ] && [ -f "$T/c/.complete" ]'

: > "$T/runs"
sh -c 'exit 0' &
dead=$!
wait $dead
echo $dead > "$T/d.lock"
cached "$T/d" make_tree
check "a dead owner's lock is taken over" '[ -f "$T/d/.complete" ] && [ "$(wc -l < "$T/runs")" -eq 1 ]'

[ $FAILS -eq 0 ]
