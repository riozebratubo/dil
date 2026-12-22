#!/usr/bin/env bash
# dil::net on Linux and on the Mac (against the system libcurl): builds the
# net suites and runs them against local servers (and, with --live, the internet).
#
#   tools/linux/net-tests/run.sh [--arch x86_64|aarch64] [--live] [--only <suite>] [--no-build]
#
# aarch64 runs under qemu-user (build/tools/qemu-aarch64-static, from make-sysroot.py --qemu) against the Debian
# sysroot, with libcurl's arm64 runtime fetched by fetch-curl-runtime.py. Prints one line per suite and a total.
set -uo pipefail
[ -z "${DIL_NT_DEBUG:-}" ] || set -x
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd "$here/../../.." && pwd)"
arch="$(uname -m)"; live=0; only=''; build=1; targs=""; backend=''
# --backend apple (the Mac only): the NSURLSession backend instead of the system libcurl.
while [ $# -gt 0 ]; do
    case "$1" in
        --arch) arch="$2"; shift 2 ;;
        --live) live=1; shift ;;
        --only) only="$2"; shift 2 ;;
        --no-build) build=0; shift ;;
        --backend) backend="$2"; shift 2 ;;
        --args) targs="$2"; shift 2 ;;
        *) echo "unknown option $1"; exit 2 ;;
    esac
done
bld="$root/build/nt-${backend:+$backend-}$arch"
work="$root/build/nt-run-${backend:+$backend-}$arch"
sysroot="$root/build/sysroot-$arch"

mac=0; [ "$(uname -s)" = Darwin ] && mac=1
# `timeout` is GNU coreutils; the Mac has none.
tmo() { local t="$1"; shift; if command -v timeout >/dev/null; then timeout "$t" "$@"; else perl -e 'alarm shift; exec @ARGV or die' "$t" "$@"; fi; }
if [ "$build" = 1 ] && [ "$mac" = 1 ]; then
    # The Mac: Xcode's clang for this machine, the system libcurl.
    cmake -S "$here" -B "$bld" -G Ninja -DCMAKE_BUILD_TYPE=Release ${backend:+-DDIL_NET_BACKEND=$backend} >/dev/null || exit 1
    cmake --build "$bld" 2>&1 | grep -E "error|FAILED" ; [ "${PIPESTATUS[0]}" = 0 ] || exit 1
elif [ "$build" = 1 ]; then
    [ -d "$sysroot/usr/include" ] || python3 "$root/tools/linux/make-sysroot.py" "$arch" $([ "$arch" = aarch64 ] && echo --qemu)
    cmake -S "$here" -B "$bld" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$root/dil/cmake/linux-clang.cmake" \
        -DDIL_LINUX_ARCH="$arch" -DCMAKE_BUILD_TYPE=Release >/dev/null || exit 1
    cmake --build "$bld" 2>&1 | grep -E "error|FAILED|warning: unused" ; [ "${PIPESTATUS[0]}" = 0 ] || exit 1
fi

runner=()
if [ "$arch" != "$(uname -m)" ]; then
    qemu="$root/build/tools/qemu-aarch64-static"
    [ -x "$qemu" ] || { echo "no $qemu (make-sysroot.py aarch64 --qemu)"; exit 1; }
    rt="$root/build/curl-runtime-$arch"
    [ -d "$rt" ] || python3 "$here/fetch-curl-runtime.py" "$arch" || exit 1
    lib="$rt/usr/lib/$arch-linux-gnu:$rt/lib/$arch-linux-gnu"
    runner=("$qemu" -L "$sysroot" -E "LD_LIBRARY_PATH=$lib")
fi

rm -rf "$work"; mkdir -p "$work/build/net2-proxy" "$work/build/net2-ws" "$work/build/net-unit-dtest" "$work/build/net2-cache/default" \
    "$work/build/net2-cache/store" "$work/build/net2-cookies" "$work/certs" "$work/scratch"
# The suites name their scratch files and vectors relative to the repository root.
ln -s "$root/tools" "$work/tools"
mkdir -p "$work/build/net2-winhttp-proxy"; ln -s "$work/build/net2-proxy/proxy.log" "$work/build/net2-winhttp-proxy/proxy.log"
cd "$work"

# --- certificates (a self-signed one for 127.0.0.1, and another to be the wrong CA) ----------------------------------
for n in cert other; do
    openssl req -x509 -newkey rsa:2048 -nodes -keyout "certs/$n.key" -out "certs/$n.pem" -days 30 \
        -subj "/CN=127.0.0.1" -addext "subjectAltName=IP:127.0.0.1" -addext "basicConstraints=critical,CA:TRUE" -addext "extendedKeyUsage=serverAuth" -addext "keyUsage=critical,digitalSignature,keyEncipherment,keyCertSign" >/dev/null 2>&1 || { echo "openssl failed"; exit 1; }
done
spki="sha256/$(openssl x509 -in certs/cert.pem -pubkey -noout | openssl pkey -pubin -outform der | openssl dgst -sha256 -binary | base64)"
whole="cert-sha256/$(openssl x509 -in certs/cert.pem -outform der | openssl dgst -sha256 -binary | base64)"

# --- servers -------------------------------------------------------------------------------------------------------------
pids=()
start() { python3 "$@" >"$work/server.$$.${#pids[@]}.out" 2>&1 & pids+=($!); }
cleanup() { kill "${pids[@]}" 2>/dev/null; wait 2>/dev/null; }
trap cleanup EXIT
n2="$root/tests/net-http"
start "$here/http_server.py" --port 18080 --log "$work/http.log"
start "$here/http_server.py" --port 18443 --tls certs/cert.pem certs/cert.key --log "$work/https.log"
start "$n2/tls_log_server.py" --port 18444 --cert certs/cert.pem --key certs/cert.key --log "$work/tls.log" --seconds 600
start "$n2/ws_server.py" --port 18190 --log "$work/build/net2-ws/ws.log" --seconds 600
start "$n2/proxy_server.py" --origin 18180 --proxy basic:18181 --proxy digest:18182 --proxy ntlm:18183 \
    --proxy negotiate:18184 --proxy none:18185 --log "$work/build/net2-proxy/proxy.log" --seconds 600
cp -f /dev/null "$work/build/net2-ws/ws.log" 2>/dev/null
for port in 18080 18443 18444 18190 18183; do
    for i in $(seq 1 100); do
        (exec 3<>"/dev/tcp/127.0.0.1/$port") 2>/dev/null && break
        sleep 0.1
    done
done
sleep 0.5

export DIL_TEST_HTTP=http://127.0.0.1:18080 DIL_TEST_HTTPS=https://127.0.0.1:18443 DIL_TEST_HTTPS_LOG="$work/https.log"
export DIL_TEST_CERT="$work/certs/cert.pem" DIL_TEST_OTHER_CERT="$work/certs/other.pem"
export DIL_TEST_SPKI_PIN="$spki" DIL_TEST_CERT_PIN="$whole" DIL_TEST_SCRATCH="$work/scratch"
export DIL_TEST_TLS_LOG="$work/tls.log" DIL_TEST_TLS_LOG_URL=https://127.0.0.1:18444/secret

if [ "$live" = 1 ]; then
    # The roots for the custom-CA cases: httpbin.org's own, and any other one on this machine.
    python3 - >/dev/null 2>&1 <<'PY'
import socket, ssl, subprocess
try:
    pem = ssl.get_server_certificate(('httpbin.org', 443))
    open('certs/live-leaf.pem', 'w').write(pem)
except Exception:
    pass
PY
    if [ -s certs/live-leaf.pem ]; then
        # The chain's last certificate is the root: ask s_client for all of them.
        openssl s_client -showcerts -connect httpbin.org:443 -servername httpbin.org </dev/null 2>/dev/null \
            | python3 -c 'import sys,re; [open("certs/chain%d.pem" % (i + 1), "w").write(b + "\n") for i, b in enumerate(re.findall(r"-----BEGIN CERTIFICATE-----.*?-----END CERTIFICATE-----", sys.stdin.read(), re.S))]'
        last="$(ls certs/chain*.pem 2>/dev/null | sort -V | tail -1)"
        # s_client does not send the root: use the issuer's bundle entry by subject when it is there.
        issuer="$(openssl x509 -in "$last" -noout -issuer_hash 2>/dev/null)"
        for f in /etc/ssl/certs/${issuer}.0; do [ -e "$f" ] && cp "$f" certs/ca-right.pem; done
        [ -e certs/ca-right.pem ] || cp "$last" certs/ca-right.pem
        cp certs/cert.pem certs/ca-wrong.pem
        export DIL_TEST_CA_RIGHT="$work/certs/ca-right.pem" DIL_TEST_CA_WRONG="$work/certs/ca-wrong.pem"
    fi
fi

total_pass=0; total_fail=0; total_skip=0; failed=()
run_suite() {
    local name="$1"; shift
    [ -z "$only" ] || [ "$only" = "$name" ] || return 0
    (cd "$work" && tmo "${DIL_NT_TIMEOUT:-300}" ${runner[@]+"${runner[@]}"} "$bld/$name" $targs >"$work/$name.out" 2>&1); local rc=$?; local out; out="$(cat "$work/$name.out")"
    local pass fail skip
    pass="$(grep -cE '^\s*\[?\s*(PASS|OK)\b' <<<"$out")"
    summary="$(grep -iE 'passed|failed|skipped' <<<"$out" | tail -2 | tr '\n' ' ')"
    printf '%-24s rc=%d  %s\n' "$name" "$rc" "$summary"
    if [ "$rc" != 0 ]; then failed+=("$name"); grep -E 'FAIL|Loc:' <<<"$out" | cut -c1-240 | head -30 | sed 's/^/    /'; fi
}

# platform-free
for s in net_unit_dtest cookies_dtest cache_dtest json_unit_dtest json_stream_dtest; do run_suite "$s"; done
# over POSIX sockets, against the Python servers
run_suite proxy_dtest
# the libcurl backend
for s in curl_proxy_dtest pin_leak_dtest net_curl_local_dtest ws_curl_dtest; do run_suite "$s"; done
[ "$mac" = 1 ] || run_suite net_status_linux_dtest
run_suite ws_dtest
[ "$live" = 0 ] || run_suite net_curl_live_dtest

echo
if [ ${#failed[@]} -gt 0 ]; then echo "FAILED: ${failed[*]}"; exit 1; fi
echo "all suites passed ($arch)"
