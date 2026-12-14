#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
source_dir="${1:-$root/firmware}"
output_dir="${2:-$root/build/tests/p1-replay}"
mkdir -p "$output_dir"
compiler="${CXX:-g++}"
fixture="$(mktemp -d /tmp/aicar-p1-replay.XXXXXXXX)"
cleanup() {
    local resolved
    resolved="$(realpath -e -- "$fixture")" || return
    if [[ "$resolved" == "$fixture" && "$resolved" == /tmp/aicar-p1-replay.???????? ]]; then
        rm -rf -- "$resolved"
    fi
}
trap cleanup EXIT

mkdir -p "$fixture/inc/opencv2"
cat > "$fixture/inc/opencv2/core.hpp" <<'EOF'
#pragma once
namespace cv { class Mat {}; }
EOF

args=(-std=c++17 -g -O1 -Wall -Wextra -Werror -pthread -fno-omit-frame-pointer -DCONTROL_OFFLINE_TEST
    -I"$source_dir/app/inc" -I"$source_dir/driver/inc" -I"$fixture/inc"
    "$root/tests/p1_replay_tests.cpp"
    "$source_dir/app/src/roi_recorder.cpp"
    "$source_dir/app/src/telemetry_ring.cpp"
    "$source_dir/app/src/control.cpp"
    "$source_dir/app/src/ring_tracker.cpp"
    "$source_dir/app/src/zebra_finish.cpp"
    "$source_dir/driver/src/encoder_driver.cpp"
    "$source_dir/driver/src/protocol.cpp"
    -Wl,--wrap=_Z14Telemetry_PushRK15TelemetryRecord)

"$compiler" "${args[@]}" -fsanitize=address,undefined,float-cast-overflow -fno-sanitize-recover=all \
    -o "$output_dir/p1_replay_tests"
ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 "$output_dir/p1_replay_tests" "$fixture"

python3 "$root/tests/inspect_roi_recording.py" "$fixture/aicar_frames.bin" \
    --export-pgm "$fixture/pgm" --start 295 --count 3 | tee "$output_dir/inspect.log"
grep -q 'frames=1200 drops=0 size=160x97' "$output_dir/inspect.log"
[[ -f "$fixture/pgm/frame_00295_id295.pgm" && -f "$fixture/pgm/frame_00297_id297.pgm" ]]
echo "PASS: inspect_roi_recording.py verified 1200 frames and PGM export"
