#!/usr/bin/env bash
# ctest's emulator for the iOS simulator (tests/dil-test.sh --platform ios-sim): runs a program inside a booted simulator
# with `simctl spawn`, keeping the working directory ctest chose (the suite's goldens are relative to it: the spawned process
# starts elsewhere, so DIL_TEST_CWD tells dil_test_main to go back).
#   tools/ios/sim-spawn.sh <udid> <program> [args...]
udid="$1"; shift
SIMCTL_CHILD_DIL_TEST_CWD="$PWD" exec xcrun simctl spawn "$udid" "$@"
