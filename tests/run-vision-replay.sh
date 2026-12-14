#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
source_dir="${1:-$root/firmware}"
recording="${2:?Usage: run-vision-replay.sh <source_dir> <aicar_frames.bin>}"
output_dir="$root/build/tests/results"
mkdir -p "$output_dir"
g++ -std=c++17 -O2 -Wall -Wextra -Wno-unused-parameter -pthread -DCONTROL_OFFLINE_TEST \
    -I"$source_dir/app/inc" -I"$source_dir/driver/inc" \
    "$root/tests/replay_vision_lap.cpp" \
    "$source_dir/app/src/image.cpp" "$source_dir/app/src/control.cpp" \
    "$source_dir/app/src/telemetry_ring.cpp" "$source_dir/app/src/ring_tracker.cpp" \
    "$source_dir/app/src/zebra_finish.cpp" \
    $(pkg-config --cflags --libs opencv4) -o "$output_dir/replay_vision_lap"
"$output_dir/replay_vision_lap" "$recording"
