#!/bin/sh
# Tests for cmake/MacBundle.cmake on a host that isn't a Mac: the bundle's
# libraries are found with otool and copied into it. Install scripts only
# know the host's platform, so on Linux BundleUtilities read the bundle with
# ldd and left its libraries out. otool and install_name_tool are stubs.
#   sh mac_bundle_test.sh path/to/cmake path/to/MacBundle.cmake
T=$(mktemp -d "${TMPDIR:-/tmp}/mac-bundle-test.XXXXXX")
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

# A bundle whose executable links libfoo, found in $T/lib. The executable is
# a copy of a host program, which file(1) calls an executable.
app="$T/86Box.app/Contents"
mkdir -p "$app/MacOS" "$T/lib" "$T/bin"
cp /bin/sh "$app/MacOS/86Box"
echo library > "$T/lib/libfoo.1.dylib"
cat > "$app/Info.plist" << 'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0">
<dict>
	<key>CFBundleExecutable</key>
	<string>86Box</string>
</dict>
</plist>
EOF

# otool -L: a file links libfoo by rpath, or by the name install_name_tool
# gave it. install_name_tool: logs its calls and keeps libfoo's new name.
cat > "$T/bin/otool" << 'EOF'
#!/bin/sh
for file; do :; done
state="$(dirname "$0")/$(basename "$file").name"
case "$*" in
    *-L*)
        echo "$file:"
        echo "	$(cat "$state" 2> /dev/null || echo @rpath/libfoo.1.dylib) (compatibility version 1.0.0, current version 1.0.0)"
        echo "	/usr/lib/libSystem.B.dylib (compatibility version 1.0.0, current version 1.0.0)"
        ;;
esac
EOF
cat > "$T/bin/install_name_tool" << 'EOF'
#!/bin/sh
echo "$*" >> "$(dirname "$0")/install_name_tool.log"
for file; do :; done
while [ $# -gt 1 ]; do
    case $1 in
        -id) echo "$2" > "$(dirname "$0")/$(basename "$file").name"; shift ;;
        -change) echo "$3" > "$(dirname "$0")/$(basename "$file").name"; shift 2 ;;
    esac
    shift
done
EOF
chmod +x "$T/bin/otool" "$T/bin/install_name_tool"

PATH="$T/bin:$PATH" "$1" -DBUNDLE="$T/86Box.app" -DBUNDLE_PLUGINS= -DBUNDLE_DIRS="$T/lib" \
    -DBUNDLE_EXECUTABLE="$app/MacOS/86Box" -DINSTALL_NAME_TOOL="$T/bin/install_name_tool" \
    -P "$2" > "$T/out.log" 2>&1
check "the executable's library is copied into the bundle" '[ -f "$app/Frameworks/libfoo.1.dylib" ]'
check "the executable finds it by rpath" \
    'grep -q -- "-add_rpath @executable_path/../Frameworks/ $app/MacOS/86Box" "$T/bin/install_name_tool.log"'

[ $FAILS -eq 0 ] || cat "$T/out.log"
[ $FAILS -eq 0 ]
