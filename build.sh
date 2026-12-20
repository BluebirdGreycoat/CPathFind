#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"

# $1 is worldpath unless it looks like NAME=VALUE (in-tree CLI with overrides).
# Further args are NAME=VALUE exports that override the process environment.
# Autobuild passes cpathfind.* paths from minetest.conf this way.
if [ -n "${1-}" ] && [[ "$1" != *=* ]]; then
	export CPATHFIND_INCLUDEDIR="$1/include"
	export CPATHFIND_BUILDDIR="$1/build"
	export CPATHFIND_BINDIR="$1/bin"
	mkdir -p "$CPATHFIND_INCLUDEDIR" "$CPATHFIND_BUILDDIR" "$CPATHFIND_BINDIR"
	shift
fi

for assign in "$@"; do
	case "$assign" in
		ENGINE_ROOT=*|BOOST_INCLUDE=*|BOOST_LIBDIR=*)
			export -- "$assign"
			;;
		*)
			echo "cpathfind build.sh: unknown override: $assign" >&2
			exit 2
			;;
	esac
done

export BOOST_INCLUDE="${BOOST_INCLUDE:-/usr/include}"
export BOOST_LIBDIR="${BOOST_LIBDIR:-/usr/lib/x86_64-linux-gnu}"

# Host layout probe lives in src/deps/; keep it out of the .so Makefile.
dq=0
make -C src/deps --no-print-directory -q || dq=$?
if [ "$dq" -eq 1 ]; then
	make -C src/deps --no-print-directory
elif [ "$dq" -ne 0 ]; then
	exit "$dq"
fi

q=0
make -C src -q || q=$?
if [ "$q" -eq 0 ]; then
	exit 0
fi
if [ "$q" -eq 1 ]; then
	exec make -C src
fi
exit "$q"
