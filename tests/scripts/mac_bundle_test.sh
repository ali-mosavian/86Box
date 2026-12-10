#!/bin/sh
# Tests for cmake/MacBundle.cmake on a host that isn't a Mac: the bundle's
# libraries are found with otool and copied into it. Install scripts only
# know the host's platform, so on Linux BundleUtilities read the bundle with
# ldd and left its libraries out. The QML modules the app imports go in it
# too, which only macdeployqt did, and it only runs on Macs; links in Qt's
# QML folder are copied as the files they lead to. otool,
# install_name_tool and qmlimportscanner are stubs.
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

# Qt's QML folder, with QtQuick and the Controls module inside it, and QtQml,
# which the app doesn't import. The scanner finds QtQuick, its Controls, and
# the app's own module, which is in the app. As in Homebrew's Qt, the folder
# links to the modules' own: QtQuick's folder and the Controls plugin are
# relative links.
qml="$T/qt/qml"
mkdir -p "$T/qtdeclarative/qml/QtQuick/Controls" "$T/qtdeclarative/qml/QtQml" "$qml" "$T/quick"
for module in QtQuick QtQuick/Controls QtQml; do
    echo "module $module" > "$T/qtdeclarative/qml/$module/qmldir"
    cp /bin/sh "$T/qtdeclarative/qml/$module/lib$(basename "$module")plugin.dylib"
done
mv "$T/qtdeclarative/qml/QtQuick/Controls/libControlsplugin.dylib" "$T/qtdeclarative/libControlsplugin.dylib"
ln -s ../../../libControlsplugin.dylib "$T/qtdeclarative/qml/QtQuick/Controls/libControlsplugin.dylib"
ln -s ../../qtdeclarative/qml/QtQuick ../../qtdeclarative/qml/QtQml "$qml"
cat > "$T/bin/qmlimportscanner" << EOF
#!/bin/sh
[ "\$*" = "-rootPath $T/quick -importPath $qml" ] || exit 1
cat << JSON
[
    { "name": "QtQuick.Controls", "type": "module", "path": "$qml/QtQuick/Controls" },
    { "name": "Beigebox.Ui", "type": "module", "path": "$T/quick" },
    { "name": "QtQuick", "type": "module", "path": "$qml/QtQuick" },
    { "path": "$T/quick/Main.qml", "type": "javascript" }
]
JSON
EOF
chmod +x "$T/bin/otool" "$T/bin/install_name_tool" "$T/bin/qmlimportscanner"

PATH="$T/bin:$PATH" "$1" -DBUNDLE="$T/86Box.app" -DBUNDLE_PLUGINS= -DBUNDLE_DIRS="$T/lib" \
    -DBUNDLE_EXECUTABLE="$app/MacOS/86Box" -DINSTALL_NAME_TOOL="$T/bin/install_name_tool" \
    -DQML_IMPORT_SCANNER="$T/bin/qmlimportscanner" -DQML_SOURCES="$T/quick" -DQML_IMPORTS="$qml" \
    -P "$2" > "$T/out.log" 2>&1
check "the executable's library is copied into the bundle" '[ -f "$app/Frameworks/libfoo.1.dylib" ]'
check "the executable finds it by rpath" \
    'grep -q -- "-add_rpath @executable_path/../Frameworks/ $app/MacOS/86Box" "$T/bin/install_name_tool.log"'
check "the imported QML modules are copied into Resources/qml, links as files" \
    '[ -f "$app/Resources/qml/QtQuick/qmldir" ] && [ ! -L "$app/Resources/qml/QtQuick" ] &&
     [ -f "$app/Resources/qml/QtQuick/Controls/libControlsplugin.dylib" ] &&
     [ ! -L "$app/Resources/qml/QtQuick/Controls/libControlsplugin.dylib" ]'
check "nothing else is" '[ "$(ls "$app/Resources/qml")" = QtQuick ]'
check "their plugins find the libraries the bundle has" \
    'grep -q -- "^-change @rpath/libfoo.1.dylib @executable_path/../Frameworks/libfoo.1.dylib .* $app/Resources/qml/QtQuick/Controls/libControlsplugin.dylib\$" "$T/bin/install_name_tool.log"'

[ $FAILS -eq 0 ] || cat "$T/out.log"
[ $FAILS -eq 0 ]
