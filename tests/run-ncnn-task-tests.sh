#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
source_dir="${1:-$root/original/car-source}"
output_dir="${2:-$root/tests/ncnn-task-results}"
mkdir -p "$output_dir"
compiler="${CXX:-g++}"
"$compiler" -std=c++17 -g -O1 -Wall -Wextra -Werror -pthread -fno-omit-frame-pointer \
    -DNCNN_TASK_OFFLINE_TEST \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I"$source_dir/app/inc" -I"$source_dir/driver/inc" \
    "$root/tests/ncnn_task_tests.cpp" \
    "$source_dir/app/src/ncnn_task.cpp" \
    -o "$output_dir/ncnn_task_tests"
ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 "$output_dir/ncnn_task_tests"
