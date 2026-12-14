#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
source_dir="${1:-$root/firmware}"
output_dir="${2:-$root/build/tests/results}"
mkdir -p "$output_dir"
g++ -std=c++17 -g -O1 -Wall -Wextra -Wno-unused-parameter -pthread -DCONTROL_OFFLINE_TEST \
    -fsanitize=address,undefined -fno-omit-frame-pointer \
    -I"$source_dir/app/inc" -I"$source_dir/driver/inc" \
    "$root/tests/image_steering_tests.cpp" \
    "$source_dir/app/src/image.cpp" "$source_dir/app/src/control.cpp" \
    "$source_dir/app/src/telemetry_ring.cpp" \
    $(pkg-config --cflags --libs opencv4) -o "$output_dir/image_steering_tests"
cd "$output_dir"
ASAN_OPTIONS=detect_leaks=1 ./image_steering_tests
