#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
bash "$root/tests/run-button-tests.sh" "$root/firmware" "$root/build/tests/button"
bash "$root/tests/run-image-tests.sh" "$root/firmware" "$root/build/tests/image"
bash "$root/tests/run-closed-loop-tests.sh" "$root/firmware" "$root/build/tests/closed-loop"
bash "$root/tests/run-ncnn-task-tests.sh" "$root/firmware" "$root/build/tests/ncnn-task"
