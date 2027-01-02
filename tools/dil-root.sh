# Which DIL checkout builds an app, for the build scripts (BUILD.md, "Which DIL builds an app").
# Source it. The first of:
#   1. --dil-root <dir> on the command line;
#   2. DIL_ROOT in the environment -- unless a DIL build script set it for its own children
#      (DIL_ROOT_SET_BY_SCRIPT holds that value);
#   3. dil-root.txt, the nearest at or above the app's folder: its first line that is neither empty
#      nor a # comment names the folder, relative to the file's own folder, or full;
#   4. the checkout whose script runs.
# find-dil.cmake follows the same order for an app configured without these scripts (an IDE), with
# a checkout at or above the app, or a dil/ beside it, in place of 4.

# A DIL checkout: dil-use.cmake and dil/CMakeLists.txt.
dil_is_checkout() { [ -f "$1/dil-use.cmake" ] && [ -f "$1/dil/CMakeLists.txt" ]; }

# The nearest dil-root.txt at or above the folder $1: prints "<folder it names><TAB><the file>";
# status 1 when there is none, 2 when it names nothing.
dil_root_file() {
    local d line
    d="$(cd "$1" 2>/dev/null && pwd)" || return 1
    while :; do
        if [ -f "$d/dil-root.txt" ]; then
            line="$(sed -e 's/\r$//' -e 's/^[[:space:]]*//' -e 's/[[:space:]]*$//' "$d/dil-root.txt" | grep -v -e '^#' -e '^$' | head -n 1 || true)"
            [ -n "$line" ] || { echo "$d/dil-root.txt names no folder" >&2; return 2; }
            case "$line" in /*|[A-Za-z]:*) ;; *) line="$d/$line" ;; esac
            printf '%s\t%s\n' "$line" "$d/dil-root.txt"
            return 0
        fi
        [ "$d" = / ] && return 1
        d="$(dirname "$d")"
    done
}

# resolve_dil_root <--dil-root or ''> <app folder or ''> <this checkout> <DIL_ROOT as the caller
# had it> <DIL_ROOT_SET_BY_SCRIPT as the caller had it>: prints the checkout, or says why not
# and fails.
resolve_dil_root() {
    local path='' from='' r st
    if [ -n "$1" ]; then
        path="$1" from=--dil-root
    elif [ -n "$4" ] && [ "$4" != "$5" ]; then
        path="$4" from=DIL_ROOT
    elif [ -n "$2" ] && [ -d "$2" ]; then
        st=0; r="$(dil_root_file "$2")" || st=$?
        [ "$st" = 2 ] && return 1
        [ "$st" = 0 ] && { path="${r%%$'\t'*}"; from="${r#*$'\t'}"; }
    fi
    if [ -z "$path" ]; then (cd "$3" && pwd); return 0; fi
    local full
    full="$(cd "$path" 2>/dev/null && pwd)" && dil_is_checkout "$full" || {
        echo "$from names $path, which is not a DIL checkout (no dil-use.cmake and dil/CMakeLists.txt in it)" >&2
        return 1
    }
    echo "$full"
}

# without_dil_root <args...>: prints the arguments, NUL-separated, without --dil-root and its value.
without_dil_root() {
    while [ $# -gt 0 ]; do
        case "$1" in
            --dil-root) shift 2 || shift ;;
            --dil-root=*) shift ;;
            *) printf '%s\0' "$1"; shift ;;
        esac
    done
}

# clear_moved_dil_build <build folder> <app folder>: deletes the build folder when it was configured
# for an app in another folder, so the configure that follows starts it again. The app has moved (a
# build folder is named after the app, not after where it is), or another app of the same name was
# built; CMake refuses such a folder ("does not match the source").
clear_moved_dil_build() {
    local had
    had="$(sed -n 's/^CMAKE_HOME_DIRECTORY:INTERNAL=//p' "$1/CMakeCache.txt" 2>/dev/null)" || return 0
    if [ -z "$had" ] || [ "$had" -ef "$2" ]; then return 0; fi
    echo "build/$(basename "$1") was made for this app in another folder; starting it again"
    rm -rf "$1"
}
