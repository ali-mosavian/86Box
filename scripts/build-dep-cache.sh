# Sourced by scripts/build-dep.sh: a cache of build trees shared by every
# worktree and every build running at once.
#
# cached DIR PRODUCER [ARG...]: DIR holds what PRODUCER made, complete or not
# at all. DIR is named for what it is made from and never changed after; it
# counts only once DIR/.complete, written last, exists. One process produces
# at a time, holding a lock file with its pid; the others wait and use its
# result. A dead owner's lock is taken over once it has stayed the same for a
# second. PRODUCER runs as `PRODUCER ARG... DIR`, DIR empty. Returns PRODUCER's
# failure, leaving no DIR.

# claimed FILE: this process made FILE, holding its pid. The shell's noclobber
# opens it with O_EXCL, so of concurrent callers exactly one succeeds.
claimed() {
    (set -C; echo $$ > "$1") 2> /dev/null
}

cached() {
    dir=$1
    shift
    [ -f "$dir/.complete" ] && return 0
    mkdir -p "$(dirname "$dir")"
    lock="$dir.lock"
    until claimed "$lock"; do
        [ -f "$dir/.complete" ] && return 0
        owner=$(cat "$lock" 2> /dev/null || true)
        if [ -n "$owner" ] && ! kill -0 "$owner" 2> /dev/null; then
            # an owner that finished has removed its lock, and another may hold a new one
            sleep 1
            if [ "$(cat "$lock" 2> /dev/null || true)" = "$owner" ] && [ ! -f "$dir/.complete" ]; then
                rm -f "$lock"
            fi
        fi
        sleep 1
    done
    failed=0
    if [ ! -f "$dir/.complete" ]; then
        rm -rf "$dir"
        mkdir -p "$dir"
        if "$@" "$dir"; then
            touch "$dir/.complete"
        else
            failed=1
            rm -rf "$dir"
        fi
    fi
    rm -f "$lock"
    return $failed
}
