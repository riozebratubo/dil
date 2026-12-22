#!/usr/bin/env bash
# Installs a DIL version: dil/ from the git tag of that name, with its dilc built, under ~/.dil/<version>
# ($DIL_HOME/<version> when DIL_HOME is set).
#
#     ./dil-install.sh 1.0.0
#     ./dil-install.sh 1.0.0 --force
#     ./dil-install.sh '1.*'         # a selector: the newest 1.x.x.x (DIL_VERSIONS.md)
#     ./dil-install.sh --list
#
# A thin wrapper around dil-install.cmake, which does the work -- and which an app's configure runs on its
# own, through dil-use.cmake, when its Manifest.json's "dil" names a version not installed yet. So this is
# only needed to install ahead of time, reinstall, or look. dil-install.cmake's header has the layout.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
command -v cmake >/dev/null || { echo "cmake not found (tools/linux/bootstrap.sh)" >&2; exit 1; }

version="" force="" list="" home=""
while [ $# -gt 0 ]; do
    case "$1" in
        --force) force=1 ;;
        --list) list=1 ;;
        --home) [ $# -ge 2 ] || { echo "--home needs a folder" >&2; exit 2; }; shift; home="$1" ;;
        -h|--help) sed -n '2,12p' "$0"; exit 0 ;;
        -*) echo "unknown option $1" >&2; exit 2 ;;
        *) version="$1" ;;
    esac
    shift
done

defs=()
[ -n "$home" ] && defs+=("-DDIL_HOME=$home")
if [ -n "$list" ]; then
    exec cmake -DLIST=ON ${defs[@]+"${defs[@]}"} -P "$here/dil-install.cmake"
fi
[ -n "$version" ] || { echo "usage: ./dil-install.sh <version> [--force] [--home <dir>]  |  ./dil-install.sh --list" >&2; exit 2; }
[ -n "$force" ] && defs+=(-DFORCE=ON)
exec cmake "-DVERSION=$version" ${defs[@]+"${defs[@]}"} -P "$here/dil-install.cmake"
