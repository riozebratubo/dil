#!/usr/bin/env bash
# Step 3 / D7: the Android attach recipe (decision 9), by hand,
# with a given LLDB client. The app must be installed as a debug build.
#
#   tools/dil-debugger/d7/attach_probe.sh <lldb-bin-dir> [package] [file.dil] [line] [serial]
#
# 1. copy the NDK's lldb-server into the app's data dir (run-as)
# 2. setprop debug.dil.wait <package>, start the app: it holds in dil_debug_wait.h
# 3. start lldb-server platform as the app's user on a unix-abstract socket
# 4. lldb: platform select remote-android / platform connect / attach <pid> /
#    breakpoint / continue / bt / frame variable / next / detach
set -uo pipefail
export MSYS_NO_PATHCONV=1
LLDB_BIN="$1"
PKG="${2:-com.example.dil.calculator}"
DIL="${3:-calc_key.dil}"
LINE="${4:-233}"
export ANDROID_SERIAL="${5:-${ANDROID_SERIAL:-<serial>}}"
ROOT="$(cd "$(dirname "$0")/../../.." && pwd)"
SDK="${ANDROID_HOME:-$LOCALAPPDATA/Android/Sdk}"
export PATH="$SDK/platform-tools:$PATH"
NDK="$(ls -d "$SDK"/ndk/* | sort -V | tail -1)"
SERVER="$NDK/toolchains/llvm/prebuilt/windows-x86_64/lib/clang/18/lib/linux/aarch64/lldb-server"
APP="$(basename "${PKG##*.}")"
SYM="$(cygpath -w "$ROOT/out/$APP-debug-symbols/arm64-v8a")"
SOCK="$PKG-dildbg/platform.sock"

adb push "$(cygpath -w "$SERVER")" /data/local/tmp/lldb-server >/dev/null
adb shell "run-as $PKG sh -c 'cp /data/local/tmp/lldb-server ./lldb-server && chmod 700 ./lldb-server'"
adb shell am force-stop "$PKG"
adb shell "run-as $PKG sh -c 'pkill -f lldb-server'" 2>/dev/null
adb shell setprop debug.dil.wait "$PKG"
adb shell am start -a android.intent.action.MAIN -c android.intent.category.LAUNCHER -p "$PKG" >/dev/null
sleep 2
PID="$(adb shell pidof "$PKG" | tr -d '\r')"
echo "pid $PID"
adb shell "run-as $PKG ./lldb-server platform --server --listen unix-abstract:///$SOCK" > "$ROOT/tools/dil-debugger/d7/server.log" 2>&1 &
SERVER_PID=$!
sleep 1
"$LLDB_BIN/lldb.exe" --batch \
  -o "settings set plugin.jit-loader.gdb.enable off" \
  -o "platform select remote-android" \
  -o "platform connect unix-abstract-connect:///$SOCK" \
  -o "settings append target.exec-search-paths \"$SYM\"" \
  -o "attach $PID" \
  -o "process handle -p true -s false -n false SIGSEGV SIGBUS SIGPWR SIGXCPU SIG33 SIG35" \
  -o "image list libmain.so" \
  -o "breakpoint set -f $DIL -l $LINE" \
  -o "continue" \
  -o "bt 5" \
  -o "frame variable this->label_" \
  -o "next" \
  -o "frame info" \
  -o "detach" 2>&1 | grep -v "^\s*$" | grep -v "No LZMA support"
adb shell setprop debug.dil.wait "''"
kill $SERVER_PID 2>/dev/null
