#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
source_dir="${1:-$root/firmware}"
output_dir="${2:-$root/build/tests/results}"
mkdir -p "$output_dir"
g++ -std=c++17 -g -O1 -Wall -Wextra -Werror -Wno-unused-parameter \
    -DCONTROL_OFFLINE_TEST -DNCNN_TASK_OFFLINE_TEST \
    -fsanitize=address,undefined -fno-omit-frame-pointer \
    -I"$source_dir/app/inc" -I"$source_dir/driver/inc" \
    $(pkg-config --cflags opencv4) \
    "$root/tests/vision_elements_tests.cpp" \
    "$source_dir/app/src/ring_tracker.cpp" \
    "$source_dir/app/src/zebra_finish.cpp" \
    "$source_dir/app/src/control.cpp" \
    "$source_dir/app/src/telemetry_ring.cpp" \
    "$source_dir/app/src/ncnn_task.cpp" \
    -lpthread -o "$output_dir/vision_elements_tests"
cd "$output_dir"
ASAN_OPTIONS=detect_leaks=1 ./vision_elements_tests
