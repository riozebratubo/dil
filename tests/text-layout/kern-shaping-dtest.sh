#!/usr/bin/env bash
# Hand-written port of tests/text-layout/kern-shaping-dtest.ps1: kern-dtest with -Shaping (HarfBuzz as well).
DTEST_SHAPING=1 exec "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/kern-dtest.sh"
