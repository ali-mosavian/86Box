#!/bin/sh
#
# Names a build's environment image: the platform, and a hash of what sets it
# up. Prints the outputs of the env-image action's "Determine image" step, as
# name=value lines, so the prepare job can name images the same way.
#
# Linux runners build for Linux, and cross-compile for Windows (against MSYS2)
# and macOS (against MacPorts), in containers that keep build.sh's cache.
# macOS runners only set MacPorts up: macOS containers copy it from that
# image, and the macOS SDK from the cache under the key printed here.
#
# Usage: image.sh <runner OS> <target OS> <architecture> [MSYS2 environment]
#
runner_os=$1
os=$2
arch=$3
msystem=$4
actions=$(dirname "$0")/..
macos_version=15

sha16() {
	cat "$@" | { command -v sha256sum > /dev/null && sha256sum || shasum -a 256; } | cut -c1-16
}

# What every image depends on, what MacPorts images depend on, and build.sh
# with what it sources. How Linux containers start doesn't change MacPorts,
# so changing it needs no Mac.
base="$actions/env-image/action.yml $actions/env-image/image.sh $actions/env-image-save/*"
build=".ci/build.sh .ci/clang-wrappers.sh .ci/qt-host-tools.sh"
macports="$actions/env-image/image.sh $actions/env-image-save/* .ci/dependencies_macports.txt $actions/setup-macports/action.yml"

repository=ghcr.io/$(echo "$GITHUB_REPOSITORY" | tr A-Z a-z)/build-env
case $runner_os-$os in
	Linux-Linux)
		platform=linux-$arch
		inputs=$(sha16 $base $build)
		;;
	Linux-Windows)
		platform=cross-windows-$msystem
		inputs=$(sha16 $base $build .ci/dependencies_msys.txt)
		;;
	Linux-macOS)
		platform=cross-macos-$arch
		inputs=$(sha16 $base $macports $build)
		macports_inputs=$(sha16 $macports)
		[ "$arch" = x86_64 ] && runner=macos-$macos_version-intel || runner=macos-$macos_version
		echo "macports-image=$repository:macos$macos_version-$arch-$macports_inputs"
		echo "macports-runner=$runner"
		echo "sdk-key=macos-sdk-$macos_version-$macports_inputs"
		;;
	macOS-macOS)
		platform=macos$macos_version-$arch
		inputs=$(sha16 $macports)
		;;
	*)
		echo "No environment image for $os builds on $runner_os." >&2
		exit 1
		;;
esac
platform=$(echo "$platform" | tr A-Z a-z)
echo "image=$repository:$platform-$inputs"
echo "main-image=$repository:$platform-main"
echo "build-cache-dir=/opt/86box-build-cache"
