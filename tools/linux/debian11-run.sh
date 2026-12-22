#!/usr/bin/env bash
# Runs a Linux build against a Debian 11 userland (glibc 2.31, Mesa 20.3 llvmpipe, libwayland 1.18, no
# libdecor, no fontconfig configuration) without root and without containers: the binary is started by
# Debian 11's own dynamic loader with only Debian 11's libraries on its path, so every library it links or
# dlopen()s is the old one. The clean-machine check where podman (and unprivileged user
# namespaces) are not available.
#   tools/linux/debian11-run.sh <binary> [args...]
# The rootfs is tools/linux/make-sysroot.py x86_64 --runtime --dest build/rootfs-x86_64. Use a private
# headless compositor (WAYLAND_DISPLAY), not your desktop.
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
rf="$root/build/rootfs-x86_64"
[ -d "$rf/usr/lib" ] || python3 "$root/tools/linux/make-sysroot.py" x86_64 --runtime --dest "$rf"
bin="$1"; shift
libs="$rf/lib/x86_64-linux-gnu:$rf/usr/lib/x86_64-linux-gnu:$(dirname "$(readlink -f "$bin")")"
exec env LIBGL_DRIVERS_PATH="$rf/usr/lib/x86_64-linux-gnu/dri" \
    __EGL_VENDOR_LIBRARY_DIRS="$rf/usr/share/glvnd/egl_vendor.d" \
    VK_ICD_FILENAMES="$rf/usr/share/vulkan/icd.d/lvp_icd.x86_64.json" \
    FONTCONFIG_PATH=/nonexistent LIBGL_ALWAYS_SOFTWARE=1 \
    "$rf/lib64/ld-linux-x86-64.so.2" --library-path "$libs" "$bin" "$@"
