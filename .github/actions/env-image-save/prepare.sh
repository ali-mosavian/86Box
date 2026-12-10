#!/bin/sh
#
# Readies build.sh's cache to go into a build environment image. It checks
# that build.sh set up the dependencies in this job (its build tags then
# hold the image name, which it got as BUILD_TAG), marks every setup step as
# done for that image, and removes what build.sh fetches anew: librashader's
# sources and build files (the library is kept apart), and mdsx and
# libaaruformat, which follow their repositories.
#
# Usage: prepare.sh <build.sh's cache directory> <image>
#
cache=$1
image=$2
command -v cygpath > /dev/null && cache=$(cygpath -u "$cache")

if ! grep -qsx "$image" "$cache"/buildtag.*
then
	echo "build.sh did not set up the dependencies, so the environment is not saved."
	exit 1
fi

for tag in "$cache"/buildtag.*
do
	echo "$image" > "$tag"
done
rm -rf "$cache/librashader" "$cache/mdsx" "$cache/libaaruformat"
