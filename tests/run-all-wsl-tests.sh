#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
if [[ "$#" -eq 0 ]]; then
    set -- button closed-loop ncnn-task p0-rt p0-vision-clean p1-replay p1-ff-pi p1-vision-fast p1-ncnn-cache
fi
for t in "$@"; do
    echo "=== WSL ASAN/UBSAN: $t ==="
    bash "$root/tests/run-$t-tests.sh"
done
echo "ALL_REQUESTED_WSL_PASS ($# suites)"
