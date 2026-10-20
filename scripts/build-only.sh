#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
cmake -S "$root/firmware" -B "$root/build/firmware"
cmake --build "$root/build/firmware" --parallel "${BUILD_JOBS:-2}"
printf 'Built only: %s\nNo upload or execution was performed.\n' "$root/build/firmware/project"
