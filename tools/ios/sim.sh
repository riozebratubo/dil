#!/usr/bin/env bash
# Simulator helpers for the iOS tools.
#
#   tools/ios/sim.sh boot "iPhone 17 Pro"      boot a simulator by name or UDID (a no-op when it is)
#   tools/ios/sim.sh udid "iPhone 17 Pro"      print its UDID
#   tools/ios/sim.sh shot "iPhone 17 Pro" f.png  a screenshot
#   tools/ios/sim.sh shutdown                    shut every simulator down
set -euo pipefail
die() { echo "sim.sh: $*" >&2; exit 1; }
udid_of() {
    local want="$1"
    if [[ "$want" =~ ^[0-9A-F-]{36}$ ]]; then echo "$want"; return; fi
    xcrun simctl list devices available | sed -n "s/^ *$want (\([0-9A-F-]*\)) .*/\1/p" | head -1
}
case "${1:-}" in
    boot)
        u="$(udid_of "${2:?device name}")"; [ -n "$u" ] || die "no simulator named '$2' (xcrun simctl list devices)"
        st="$(xcrun simctl list devices | grep "$u" | sed -En 's/.*\((Booted|Shutdown|Booting)\).*/\1/p')"
        [ "$st" = Booted ] || xcrun simctl boot "$u"
        xcrun simctl bootstatus "$u" -b >/dev/null
        ;;
    udid) udid_of "${2:?device name}" ;;
    shot) u="$(udid_of "${2:?device name}")"; xcrun simctl io "$u" screenshot "${3:?file.png}" ;;
    shutdown) xcrun simctl shutdown all ;;
    *) die "boot | udid | shot | shutdown" ;;
esac
