#!/bin/sh
#
# Runs a command in the Linux build environment container started by the
# env-image action, in the current directory, with the environment build.sh
# and ccache take their settings from. The action puts "sh <this script>" in
# BUILD_ENV_RUN, so that build steps can prefix their commands with it.
#
exec docker exec -w "$PWD" \
	-e CI -e BUILD_TAG -e BUILD_CACHE_DIR -e MSYSTEM -e SDKROOT \
	-e CCACHE_DIR -e CCACHE_BASEDIR -e CCACHE_MAXSIZE -e CCACHE_STATSLOG -e CCACHE_COMPILERCHECK \
	-e CMAKE_C_COMPILER_LAUNCHER -e CMAKE_CXX_COMPILER_LAUNCHER \
	build-env "$@"
