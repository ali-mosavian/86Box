# Install script for the macOS app bundle: copies the libraries the bundle
# and its plugins link into it (BundleUtilities), and points the executable
# at them. src/qt sets, before including it:
#   BUNDLE              the .app
#   BUNDLE_PLUGINS      the installed plugins and libraries loaded at runtime
#   BUNDLE_DIRS         where to look for the libraries
#   BUNDLE_EXECUTABLE   the executable
#   INSTALL_NAME_TOOL   install_name_tool, Apple's or LLVM's

# Install scripts only know the host's platform: BundleUtilities is told the
# bundle is a macOS one, for Linux hosts that cross-compiled it.
set(APPLE 1)
include(BundleUtilities)
fixup_bundle("${BUNDLE}" "${BUNDLE_PLUGINS}" "${BUNDLE_DIRS}")
execute_process(COMMAND "${INSTALL_NAME_TOOL}" -add_rpath "@executable_path/../Frameworks/" "${BUNDLE_EXECUTABLE}")
