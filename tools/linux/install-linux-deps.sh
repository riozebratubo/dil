#!/usr/bin/env bash
# Installs what building DIL apps for Linux needs on a Debian/Ubuntu host, then makes (or refreshes) the
# Debian 11 sysroots the build compiles against. Safe to run again.
#   tools/linux/install-linux-deps.sh [--arch x86_64|aarch64|both] [--no-apt] [--refresh-sysroot]
#
#   --arch              which sysroot(s) to make (default: this machine's)
#   --no-apt            skip the apt step (no sudo): only the sysroots
#   --refresh-sysroot   rebuild the sysroots even if they look complete
#
# A sysroot made before its package list grew (e.g. before PipeWire/PulseAudio were added for dil::audio)
# has no headers for them and the build fails with "'pipewire/pipewire.h' file not found"; this notices
# that and rebuilds it. tools/linux/bootstrap.sh --linux only checks and changes nothing.
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
arch="$(uname -m)" apt=1 refresh=0
while [ $# -gt 0 ]; do
    case "$1" in
        --arch) arch="$2"; shift 2 ;;
        --no-apt) apt=0; shift ;;
        --refresh-sysroot) refresh=1; shift ;;
        *) echo "install-linux-deps: unknown option $1" >&2; exit 2 ;;
    esac
done
archs=("$arch"); [ "$arch" != both ] || archs=(x86_64 aarch64)
for a in "${archs[@]}"; do
    case "$a" in x86_64|aarch64) ;; *) echo "install-linux-deps: --arch is x86_64, aarch64 or both" >&2; exit 2 ;; esac
done

# Host tools: the compiler and linker, the build system, and the packages bootstrap.sh checks for.
pkgs=(clang lld cmake ninja-build make git python3 unzip pkg-config libwayland-bin)
# The AppImage step (make-appimage.sh): curl fetches the runtime, mksquashfs packs; llvm-strip and readelf
# (build-linux.sh, check-glibc.sh).
pkgs+=(curl squashfs-tools llvm binutils)
# Headers for a build with the host's own toolchain (the Linux target itself compiles against the sysroot).
pkgs+=(libpipewire-0.3-dev libspa-0.2-dev libpulse-dev libasound2-dev)
# Only needed when an aarch64 sysroot is made: qemu runs its binaries.
case " ${archs[*]} " in *" aarch64 "*) [ "$(uname -m)" = aarch64 ] || pkgs+=(qemu-user) ;; esac

if [ "$apt" = 1 ]; then
    command -v apt-get >/dev/null || { echo "install-linux-deps: apt-get not found; install by hand: ${pkgs[*]} (or use --no-apt)" >&2; exit 1; }
    sudo=''; [ "$(id -u)" = 0 ] || sudo=sudo
    echo "apt: ${pkgs[*]}"
    $sudo apt-get update
    $sudo apt-get install -y "${pkgs[@]}"
fi

# Headers that must be in a sysroot for the whole library to compile; one missing means it is stale.
needed=(stdio.h wayland-client.h xkbcommon/xkbcommon.h EGL/egl.h alsa/asoundlib.h pulse/pulseaudio.h
        pipewire-0.3/pipewire/pipewire.h spa-0.2/spa/param/audio/format-utils.h)
for a in "${archs[@]}"; do
    sysroot="$root/build/sysroot-$a" stale=0
    if [ -d "$sysroot/usr/include" ]; then
        for h in "${needed[@]}"; do
            [ -e "$sysroot/usr/include/$h" ] || { echo "sysroot $a: no $h"; stale=1; }
        done
    else
        stale=1
    fi
    if [ "$stale" = 1 ] || [ "$refresh" = 1 ]; then
        echo "making the $a sysroot (Debian 11, downloads packages) ..."
        python3 "$root/tools/linux/make-sysroot.py" "$a" $([ "$a" = aarch64 ] && echo --qemu)
    else
        echo "sysroot $a: complete ($sysroot)"
    fi
done
echo "done; build with tools/linux/build-linux.sh --project <dir>"
