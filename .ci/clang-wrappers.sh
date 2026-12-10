# Sourced by build.sh: wrappers that make a Clang on the host cross-compile,
# by passing it a configuration file with the target's settings.
#
# make_clang_wrappers DIR NAME: writes DIR/NAME.cfg from standard input, and
# DIR/NAME-clang and DIR/NAME-clang++ that run Clang with it. The compiler
# cache tells compilers apart by their files' size and time, or their
# content, so the wrappers name Clang's version and the settings, and only
# change along with them.

# write_if_changed FILE: writes standard input to FILE, unless FILE already
# holds the same.
write_if_changed() {
	cat > "$1.new" || return 1
	if cmp -s "$1.new" "$1"
	then
		rm -f "$1.new"
	else
		mv "$1.new" "$1"
	fi
}

make_clang_wrappers() {
	local cfg="$1/$2.cfg"
	local fingerprint tool
	write_if_changed "$cfg" || return 1
	fingerprint=$( (clang --version && cat "$cfg") | cksum) || return 1
	for tool in clang clang++
	do
		printf '#!/bin/sh\n# %s\nexec %s --config="%s" "$@"\n' "$fingerprint" $tool "$cfg" | write_if_changed "$1/$2-$tool" &&
			chmod +x "$1/$2-$tool" || return 1
	done
}
