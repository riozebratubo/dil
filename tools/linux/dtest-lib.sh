# Shared by the generated suite scripts (tools/linux/ps1sh.py) and tests/dil-test.sh: what a raw-cl.exe
# `*-dtest.ps1` suite did, on Linux. Sourced, not run.
#
#   dtest_begin <name> <work dir name> <style>   paths, dilc, scratch dir
#   dtest_gen_controls <style>                    every control's C++ for a style, cached
#   dtest_dilc <args...>                          dilc, with @root/@here/@gen/@work expanded
#   dtest_sources <files...> --                   what to compile (everything dilc wrote is added)
#   dtest_flags <flags...>                        -D / -I (expanded)
#   dtest_sqlite | dtest_sqlite322 | dtest_py | dtest_cp
#   dtest_build ; dtest_run
# Environment: DTEST_ARCH (x86_64|aarch64), DTEST_ARGS (the runner's args), DILC, DTEST_REBUILD=1.

DTEST_LIB_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
DTEST_ROOT="$(cd "$DTEST_LIB_DIR/../.." && pwd)"
DTEST_ARCH="${DTEST_ARCH:-$(uname -m)}"
DILC="${DILC:-$DTEST_ROOT/build/dilc/bin/dilc}"

dtest_die() { echo "dtest: $*" >&2; exit 1; }

# Expands the placeholders ps1sh.py writes. A leading ./ is the repo root.
dtest_px() {
    local s="$1" pre=""
    case "$s" in -I*) pre="-I"; s="${s#-I}" ;; esac
    case "$s" in
        @root*) s="$DTEST_ROOT${s#@root}" ;;
        @here*) s="$DTEST_HERE${s#@here}" ;;
        @gen*)  s="$DTEST_GEN${s#@gen}" ;;
        @work*) s="$DTEST_WORK${s#@work}" ;;
        ./*)    s="$DTEST_ROOT/${s#./}" ;;
    esac
    # The Windows network backend's files, in a suite ported from Windows: Linux's own, which the
    # Mac shares but for reachability.
    case "$s" in
        */dil/net/dil_net_win32.cpp)
            local n="${s%dil_net_win32.cpp}"
            s="${n}dil_net_curl.cpp ${n}dil_net_h1.cpp ${n}dil_net_digest.cpp ${n}dil_net_ntlm.cpp ${n}dil_net_proxyauth.cpp ${n}dil_net_ws_frame.cpp ${n}dil_net_ws_stream.cpp ${n}dil_net_watchdog.cpp $DTEST_ROOT/dil/support/dil_dl.cpp" ;;
        */dil/net/dil_net_status_win32.cpp)
            if [ "$(uname -s)" = Darwin ]; then s="${s%dil_net_status_win32.cpp}dil_net_status_apple.mm"   # NWPathMonitor
            else s="${s%dil_net_status_win32.cpp}dil_net_status_linux.cpp $DTEST_ROOT/dil/support/dil_dbus.cpp"; fi ;;
        */dil/net/dil_net_ws_win32.cpp)     s="${s%dil_net_ws_win32.cpp}dil_net_ws_curl.cpp ${s%dil_net_ws_win32.cpp}dil_net_ws_stream.cpp ${s%dil_net_ws_win32.cpp}dil_net_ws_frame.cpp $DTEST_ROOT/dil/support/dil_dl.cpp" ;;
    esac
    printf '%s%s' "$pre" "$s"
}

dtest_begin() {
    DTEST_NAME="$1"; DTEST_WORKNAME="$2"; DTEST_STYLE="${3:-material}"
    DTEST_HERE="$(cd "$(dirname "${BASH_SOURCE[1]}")" && pwd)"
    local suffix=""; [ "$DTEST_ARCH" = "$(uname -m)" ] || suffix="-$DTEST_ARCH"
    export DTEST_WORK="$DTEST_ROOT/build/$DTEST_WORKNAME$suffix"
    DTEST_GEN="$DTEST_WORK/gen"
    DTEST_SRCS=(); DTEST_FLAGS=(); DTEST_SQLITE=0
    [ "${DTEST_REBUILD:-0}" != 1 ] || rm -rf "$DTEST_WORK"
    mkdir -p "$DTEST_GEN"
    [ -x "$DILC" ] || dtest_die "no dilc at $DILC (./build.sh --tools)"
    cd "$DTEST_ROOT"
}

dtest_gen_controls() {
    local style="$1"   # its own statement: $style is not set yet inside the `local` that assigns it
    local cache="$DTEST_ROOT/build/dtcache/controls-$style"
    local ctl="$DTEST_ROOT/dil/controls" stamp="$DTEST_ROOT/build/dtcache/controls-$style.stamp"
    # Regenerated when dilc or any control changed (the controls are the same for every suite).
    if [ ! -f "$stamp" ] || [ "$DILC" -nt "$stamp" ] || [ -n "$(find "$ctl" -newer "$stamp" -name '*.dil' -print -quit)" ]; then
        rm -rf "$cache"; mkdir -p "$cache"
        local f name
        [ -d "$ctl/$style" ] || dtest_die "no style '$style' in $ctl"
        # A style's own file shadows common/'s of the same name (no associative arrays: macOS has bash 3.2).
        for name in $( (cd "$ctl/common" && ls *.dil; cd "$ctl/$style" && ls *.dil) 2>/dev/null | sort -u); do
            f="$ctl/$style/$name"; [ -f "$f" ] || f="$ctl/common/$name"
            "$DILC" "$f" -o "$cache" --controls "$ctl" --style "$style" >"$cache.log" 2>&1 || {
                cat "$cache.log"; dtest_die "dilc failed on $name ($style)"; }
        done
        rm -f "$cache.log"; : > "$stamp"
    fi
    cp -al "$cache"/. "$DTEST_GEN"/ 2>/dev/null || cp -a "$cache"/. "$DTEST_GEN"/
}

dtest_dilc() {
    local args=() a
    for a in "$@"; do
        a="$(dtest_px "$a")"
        # An icon manifest written on the Windows box names its files as ...: point
        # them at this checkout (the manifest in the repo is left as it is).
        case "$a" in
            *manifest.txt)
                if grep -q '[A-Za-z]:\\' "$a" 2>/dev/null; then
                    sed -e "s#[A-Za-z]:\\\\dev\\\\dils\\\\dil\\\\#$DTEST_ROOT/#" -e 's#\\#/#g' "$a" > "$DTEST_WORK/manifest.txt"
                    a="$DTEST_WORK/manifest.txt"
                fi ;;
        esac
        args+=("$a")
    done
    "$DILC" "${args[@]}" || dtest_die "dilc failed on: ${args[*]}"
}

dtest_py() {
    local args=() a
    for a in "$@"; do args+=("$(dtest_px "$a")"); done
    python3 "${args[@]}" || dtest_die "python failed: ${args[*]}"
}

dtest_cp() { mkdir -p "$(dirname "$(dtest_px "$2")")"; cp -f "$(dtest_px "$1")" "$(dtest_px "$2")"; }

# Sources the Windows scripts list that do not belong on Linux.
dtest_skip_src() {
    case "$1" in
        *_win32*|*d3d11*|*dil_win32_*|*_dwrite*|*_android*) return 0 ;;
    esac
    return 1
}

dtest_sources() {
    local s
    while [ $# -gt 0 ] && [ "$1" != "--" ]; do
        s="$(dtest_px "$1")"
        s="${s//\\//}"
        for one in $s; do
            dtest_skip_src "$one" && continue
            case " ${DTEST_SRCS[*]} " in *" $one "*) continue ;; esac   # once, however many lines name it
            DTEST_SRCS+=("$one")
        done
        shift
    done
}

dtest_flags() { local f; for f in "$@"; do [ -z "$f" ] || DTEST_FLAGS+=("$(dtest_px "$f")"); done; }
dtest_sqlite() { DTEST_SQLITE=1; DTEST_FLAGS+=("-I$DTEST_ROOT/dil/third_party/sqlite"); }
# Android 9's SQLite 3.22.0 (the `SQLITE system` engine): its own object and header, and DIL_SQL_322 for dil_sql.cpp.
dtest_sqlite322() { DTEST_SQLITE=322; DTEST_FLAGS+=("-I$DTEST_ROOT/dil/third_party/sqlite-3.22.0" "-DDIL_SQL_322=1"); }

dtest_build() {
    # Everything dilc wrote into the scratch directory is part of the program.
    local g s have
    for g in "$DTEST_GEN"/*.cpp; do
        [ -e "$g" ] || continue
        have=0
        for s in ${DTEST_SRCS[@]+"${DTEST_SRCS[@]}"}; do [ "$s" = "$g" ] && have=1; done
        [ $have = 1 ] || DTEST_SRCS+=("$g")
    done
    DTEST_EXE="$DTEST_WORK/$DTEST_NAME"
    local extra=() fl=() f
    case "$DTEST_SQLITE" in 0) ;; 322) extra+=(--sqlite322) ;; *) extra+=(--sqlite) ;; esac
    for f in ${DTEST_FLAGS[@]+"${DTEST_FLAGS[@]}"}; do fl+=("--flag=$f"); done
    python3 "$DTEST_LIB_DIR/dtest_build.py" --arch "$DTEST_ARCH" --out "$DTEST_EXE" ${fl[@]+"${fl[@]}"} ${extra[@]+"${extra[@]}"} "${DTEST_SRCS[@]}" \
        || dtest_die "the test did not build"
}

# A fake server (tests/net-http/*.py): started in the background, stopped -- by its own pid -- when the script ends.
DTEST_SERVERS=()
dtest_stop_servers() { local p; for p in ${DTEST_SERVERS[@]+"${DTEST_SERVERS[@]}"}; do kill "$p" 2>/dev/null; done; }
dtest_server() {
    local args=() a
    for a in "$@"; do args+=("$(dtest_px "$a")"); done
    # A TLS server's certificate: self-signed for 127.0.0.1, made once, as the Windows scripts make it.
    local i
    for ((i = 0; i < ${#args[@]} - 1; i++)); do
        if [ "${args[$i]}" = "--cert" ] && [ ! -f "${args[$((i + 1))]}" ]; then
            local cert="${args[$((i + 1))]}" key="" j
            for ((j = 0; j < ${#args[@]} - 1; j++)); do [ "${args[$j]}" = "--key" ] && key="${args[$((j + 1))]}"; done
            mkdir -p "$(dirname "$cert")"
            openssl req -x509 -newkey rsa:2048 -nodes -keyout "${key:-${cert%.pem}.key}" -out "$cert" -days 30 \
                -subj '/CN=127.0.0.1' -addext 'subjectAltName=IP:127.0.0.1' -addext 'basicConstraints=critical,CA:TRUE' -addext 'extendedKeyUsage=serverAuth' -addext 'keyUsage=critical,digitalSignature,keyEncipherment,keyCertSign' >/dev/null 2>&1 \
                || dtest_die "openssl could not make a certificate"
        fi
    done
    python3 "${args[@]}" >/dev/null 2>&1 &
    DTEST_SERVERS+=($!)
    trap dtest_stop_servers EXIT
}
dtest_wait_port() {
    local i
    for i in $(seq 1 50); do
        (exec 3<>"/dev/tcp/127.0.0.1/$1") 2>/dev/null && return 0
        sleep 0.1
    done
    dtest_die "the server on $1 did not start"
}

# The `dilc --dump-qry` checks of the qry suites: dtest_dumpcheck <dilc args> -- <check>... (see dtest_dumpcheck.py)
dtest_dumpcheck() {
    local args=()
    while [ $# -gt 0 ] && [ "$1" != "--" ]; do args+=("$(dtest_px "$1")"); shift; done
    shift
    python3 "$DTEST_LIB_DIR/dtest_dumpcheck.py" "$DILC" "${args[@]}" -- "$@" || dtest_die "the dump is not what the .qry meant"
}

dtest_run() {
    local runner=()
    if [ "$DTEST_ARCH" != "$(uname -m)" ]; then
        runner=("$DTEST_ROOT/build/tools/qemu-$DTEST_ARCH-static" -L "$DTEST_ROOT/build/sysroot-$DTEST_ARCH")
    fi
    # The script's Push-Location, when it had one (fixtures the suite reads by a relative name).
    [ $# -eq 0 ] || cd "$(dtest_px "$1")"
    # shellcheck disable=SC2086
    "${runner[@]}" "$DTEST_EXE" ${DTEST_ARGS:-} 2>&1
    exit $?
}
