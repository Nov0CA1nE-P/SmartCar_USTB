#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
source_dir="${1:-$root/firmware}"
output_dir="${2:-$root/build/tests/p1-ncnn-cache}"
mkdir -p "$output_dir"
compiler="${CXX:-g++}"
fixture="$(mktemp -d /tmp/aicar-p1-ncnn.XXXXXXXX)"
cleanup() {
    local resolved
    resolved="$(realpath -e -- "$fixture")" || return
    if [[ "$resolved" == "$fixture" && "$resolved" == /tmp/aicar-p1-ncnn.???????? ]]; then
        rm -rf -- "$resolved"
    fi
}
trap cleanup EXIT

mkdir -p "$fixture/inc/opencv2"
cat > "$fixture/inc/opencv2/core.hpp" <<'EOF'
#pragma once
namespace cv { class Mat {}; }
EOF

args=(-std=c++17 -g -O1 -Wall -Wextra -Werror -pthread -fno-omit-frame-pointer -fsanitize=address,undefined,float-cast-overflow -fno-sanitize-recover=all
    -DNCNN_TASK_OFFLINE_TEST
    -I"$source_dir/app/inc" -I"$source_dir/driver/inc" -I"$fixture/inc"
    "$root/tests/p1_ncnn_cache_tests.cpp"
    "$source_dir/app/src/ncnn_task.cpp"
    "$source_dir/app/src/ring_tracker.cpp")

"$compiler" "${args[@]}" \
    -o "$output_dir/p1_ncnn_cache_tests"
ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 "$output_dir/p1_ncnn_cache_tests"
