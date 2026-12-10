# Sourced by the setup-macports action's steps: the Qt modules it builds
# from source with Vulkan support, which MoltenVK needs, and their check.
#
# qt6-qtbase is built with Vulkan, and qt6-qtdeclarative against it, as
# QtQuick only has its Vulkan device API then. The other modules come from
# binary archives.
qt_modules="qt6-qtbase qt6-qtdeclarative"
qt_lib=/opt/local/libexec/qt6/lib

# qt_has_vulkan MODULE: whether the installed MODULE has Vulkan support.
# grep reads all of nm's output: with -q it would stop at the first match,
# and nm's broken pipe would fail the check under pipefail.
qt_has_vulkan() {
	case $1 in
		qt6-qtbase) grep -qE '^#define QT_FEATURE_vulkan 1' "$qt_lib/QtGui.framework/Headers/qtgui-config.h" ;;
		qt6-qtdeclarative) nm -gU "$qt_lib/QtQuick.framework/QtQuick" | grep fromPhysicalDevice > /dev/null ;;
		*) false ;;
	esac 2> /dev/null
}
