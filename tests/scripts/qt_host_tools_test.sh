#!/bin/sh
# Tests for .ci/qt-host-tools.sh: Qt's host tools are built once per version,
# QML ones included. A cache built before the Qt Quick UI had lrelease, which
# was all that was checked, so cross builds went on without the QML tools.
# cmake and the source download are stubs.
#   sh qt_host_tools_test.sh path/to/qt-host-tools.sh
T=$(mktemp -d "${TMPDIR:-/tmp}/qt-host-tools-test.XXXXXX")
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

# cmake logs the modules it configures, makes the install folder, and fails
# for the module in FAIL
mkdir -p "$T/bin"
cat > "$T/bin/cmake" << 'EOF'
#!/bin/sh
for arg; do
    case $arg in
        CMAKE_INSTALL_PREFIX=*) mkdir -p "${arg#*=}" ;;
        */*-everywhere-src-*)
            module=$(basename "$arg" | sed 's/-everywhere-src-.*//')
            echo "$module" >> "$LOG"
            [ "$module" = "$FAIL" ] && exit 1
            ;;
    esac
done
exit 0
EOF
chmod +x "$T/bin/cmake"
PATH="$T/bin:$PATH"
export LOG="$T/log" FAIL=

cache_dir="$T/cache"
build_threads=1
download_source() { mkdir -p "$2"; }
. "$1"

all="qtbase qtshadertools qtdeclarative qttools"
built() { echo $(cat "$LOG" 2> /dev/null); rm -f "$LOG"; }

mkdir -p "$cache_dir"
qt_host_tools 6.12.1 > /dev/null
check "a new cache builds qtbase, the QML tools and qttools, in order" '[ "$(built)" = "$all" ]'
check "qt_host names it" '[ "$qt_host" = "$cache_dir/qt6-host-6.12.1" ]'

qt_host_tools 6.12.1 > /dev/null
check "a built cache is used as it is" '[ -z "$(built)" ]'

rm -rf "$cache_dir"/*
mkdir -p "$cache_dir/qt6-host-6.12.1/bin"
cp "$T/bin/cmake" "$cache_dir/qt6-host-6.12.1/bin/lrelease"
qt_host_tools 6.12.1 > /dev/null
check "a cache without the QML tools is built again" '[ "$(built)" = "$all" ]'

qt_host_tools 6.13.0 > /dev/null
built > /dev/null
check "a new version replaces the old one" '[ "$(ls "$cache_dir")" = qt6-host-6.13.0 ]'

rm -rf "$cache_dir"/*
FAIL=qtdeclarative
qt_host_tools 6.12.1 > /dev/null
status=$?
check "a failed build fails" '[ $status -ne 0 ] && [ "$(built)" = "qtbase qtshadertools qtdeclarative" ]'
FAIL=
qt_host_tools 6.12.1 > /dev/null
check "and is built again next time" '[ "$(built)" = "$all" ]'

[ $FAILS -eq 0 ]
