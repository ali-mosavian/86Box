# Sourced by build.sh: Qt's host tools, which cross builds run, as the
# target's Qt only has its own. moc, rcc, uic and the rest come from qtbase,
# the QML ones from qtdeclarative (which needs qtshadertools), and lrelease
# and the rest from qttools. Uses build.sh's cache_dir, build_threads and
# download_source.

# qt_host_tools VERSION: builds Qt's host tools of VERSION into
# $cache_dir/qt6-host-VERSION, unless they are there already, and sets
# qt_host to it. Only the tools are used, so leave out what Qt does with the
# system, and the compiler cache, which they would fill.
qt_host_tools() {
	local version="$1"
	local modules="qtbase qtshadertools qtdeclarative qttools"
	local module source flags
	qt_host="$cache_dir/qt6-host-$version"
	[ "$(cat "$qt_host/modules.txt" 2> /dev/null)" = "$modules" ] && return 0
	echo [-] Building Qt [$version] host tools
	rm -rf "$cache_dir/qt6-host-"* # remove old versions
	for module in $modules
	do
		case $module in
			qtbase)
				flags="-D FEATURE_opengl=OFF -D INPUT_opengl=no -D FEATURE_vulkan=OFF -D FEATURE_xcb=OFF -D FEATURE_xlib=OFF
					-D FEATURE_dbus=OFF -D FEATURE_glib=OFF -D FEATURE_icu=OFF -D FEATURE_libudev=OFF -D FEATURE_xkbcommon=OFF
					-D FEATURE_openssl=OFF -D FEATURE_sql=OFF -D FEATURE_printsupport=OFF"
				;;
			qttools)
				flags="-D FEATURE_linguist=ON -D FEATURE_assistant=OFF -D FEATURE_designer=OFF -D FEATURE_pixeltool=OFF
					-D FEATURE_qtdiag=OFF -D FEATURE_qtplugininfo=OFF -D FEATURE_distancefieldgenerator=OFF -D FEATURE_qdoc=OFF
					-D FEATURE_clang=OFF -D FEATURE_qdbus=OFF -D FEATURE_qtattributionsscanner=OFF"
				;;
			*)
				flags=
				;;
		esac
		source="$cache_dir/$module-everywhere-src-$version"
		[ -d "$source" ] || download_source "https://download.qt.io/archive/qt/${version%.*}/$version/submodules/$module-everywhere-src-$version.tar.xz" "$source" || return 1
		CMAKE_C_COMPILER_LAUNCHER= CMAKE_CXX_COMPILER_LAUNCHER= cmake -G Ninja -S "$source" -B "$cache_dir/$module-build" \
			-D CMAKE_BUILD_TYPE=Release -D "CMAKE_PREFIX_PATH=$qt_host" -D "CMAKE_INSTALL_PREFIX=$qt_host" \
			-D QT_BUILD_EXAMPLES=OFF -D QT_BUILD_TESTS=OFF $flags &&
			cmake --build "$cache_dir/$module-build" -j $build_threads &&
			cmake --install "$cache_dir/$module-build" || return 1
		rm -rf "$source" "$cache_dir/$module-build"
	done
	echo "$modules" > "$qt_host/modules.txt"
}
