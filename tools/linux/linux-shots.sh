#!/usr/bin/env bash
# Screenshots of every built Linux app, taken inside a private headless gnome-shell so
# nothing appears on (or can upset) the desktop, at a fixed 1024x720 window and scale 1. With
# --windows-shots DIR, compares them to the Windows exe's shots (tools/windows/win-shots.ps1's output, same
# file names) with tools/windows/compare-shots.py.
#   tools/linux/linux-shots.sh [--arch x86_64|aarch64] [--backend wayland|x11] [--renderer gl|vulkan]
#                              [--windows-shots DIR] [app...]
set -uo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
arch="$(uname -m)" backend=wayland renderer=gl winshots='' apps=()
while [ $# -gt 0 ]; do
    case "$1" in
        --arch) arch="$2"; shift 2 ;;
        --backend) backend="$2"; shift 2 ;;
        --renderer) renderer="$2"; shift 2 ;;
        --windows-shots) winshots="$2"; shift 2 ;;
        *) apps+=("$1"); shift ;;
    esac
done
out="$root/build/linux-shots/$arch-$backend-$renderer"
mkdir -p "$out"
name=wl-shots-$$
log="$out/compositor.log"
x11=(--no-x11); [ "$backend" = x11 ] && x11=()
(XDG_SESSION_TYPE=wayland setsid dbus-run-session -- gnome-shell --headless "${x11[@]}" --wayland-display=$name \
    --virtual-monitor 1280x800 > "$log" 2>&1 &)
for i in $(seq 1 60); do [ -S "${XDG_RUNTIME_DIR:-/run/user/$(id -u)}/$name" ] && break; sleep 0.25; done
sleep 3
shell="$(pgrep -f "^gnome-shell --headless .*--wayland-display=$name" | head -1)"
[ -n "$shell" ] || { echo "no headless gnome-shell"; exit 1; }
xdisp=''
if [ "$backend" = x11 ]; then
    xdisp="$(sed -n 's/.*Using public X11 display \(:[0-9]*\).*/\1/p' "$log" | head -1)"
    export XAUTHORITY="$(ls -t "${XDG_RUNTIME_DIR:-/run/user/$(id -u)}"/.mutter-Xwaylandauth* | head -1)"
fi
fail=0
for d in "$root"/out/*-linux-"$arch"; do
    app="$(basename "$d" | sed "s/-linux-$arch\$//")"
    if [ ${#apps[@]} -gt 0 ]; then case " ${apps[*]} " in *" $app "*) ;; *) continue ;; esac; fi
    bin="$(find "$d" -maxdepth 1 -type f -name 'org.*' -perm -u+x | head -1)"
    [ -n "$bin" ] || continue
    run=("$bin"); [ "$arch" = "$(uname -m)" ] || run=("$root/build/tools/qemu-aarch64-static" -L "$root/build/sysroot-aarch64" "$bin")
    # A fresh data folder: no remembered size or settings from an earlier run.
    data="$(mktemp -d)"
    if XDG_DATA_HOME="$data" XDG_CACHE_HOME="$data/cache" WAYLAND_DISPLAY=$name DISPLAY="$xdisp" DIL_BACKEND=$backend \
         DIL_DECORATIONS=none LIBGL_ALWAYS_SOFTWARE=1 DIL_VULKAN_DEVICE=llvmpipe \
         timeout -s KILL 120 "${run[@]}" --renderer "$renderer" --shot "$out/$app.bmp" --shot-frames 12 \
         > "$out/$app.log" 2>&1; then
        printf '%-20s shot  %s\n' "$app" "$(sed -n 's/.*wrote .*(\(.*\))$/\1/p' "$out/$app.log")"
    else
        printf '%-20s FAIL  (see %s)\n' "$app" "$out/$app.log"; fail=$((fail + 1))
    fi
    rm -rf "$data"
done
kill "$shell" 2>/dev/null
if [ -n "$winshots" ]; then
    python3 "$root/tools/windows/compare-shots.py" "$winshots" "$out" --tolerance 2 --fraction 0.001 || fail=$((fail + 1))
fi
echo "shots in $out"
exit $fail
