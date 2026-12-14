#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
source_dir="${1:-$root/firmware}"
output_dir="${2:-$root/build/tests/p0-rt}"
mkdir -p "$output_dir"
compiler="${CXX:-g++}"
fixture="$(mktemp -d /tmp/aicar-p0-rt.XXXXXXXX)"
cleanup() {
    local resolved
    resolved="$(realpath -e -- "$fixture")" || return
    if [[ "$resolved" == "$fixture" && "$resolved" == /tmp/aicar-p0-rt.???????? ]]; then
        rm -rf -- "$resolved"
    fi
}
trap cleanup EXIT

args=(-std=c++17 -g -O1 -Wall -Wextra -Werror -pthread -fno-omit-frame-pointer -fsanitize=address,undefined,float-cast-overflow -fno-sanitize-recover=all
    -I"$source_dir/app/inc" -I"$source_dir/driver/inc" -I"$source_dir/ZF/zf_driver" -I"$source_dir/ZF/zf_common"
    "$root/tests/p0_rt_tests.cpp"
    "$source_dir/app/src/control.cpp" "$source_dir/app/src/telemetry_ring.cpp"
    "$source_dir/driver/src/protocol.cpp" "$source_dir/driver/src/encoder_driver.cpp"
    "$source_dir/driver/src/pwm_controller.cpp" "$source_dir/driver/src/motor_driver.cpp" "$source_dir/driver/src/servo_driver.cpp"
    "$source_dir/driver/src/periodic_timer.cpp" "$source_dir/ZF/zf_driver/zf_driver_pit.cpp"
    -Wl,--wrap=open,--wrap=close,--wrap=fopen,--wrap=stat,--wrap=write,--wrap=clock_nanosleep
    -Wl,--wrap=_Z14Telemetry_PushRK15TelemetryRecord)

mkdir "$fixture/asan"
"$compiler" "${args[@]}" \
    -o "$output_dir/p0_rt_tests"
ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 "$output_dir/p0_rt_tests" "$fixture/asan" | tee "$output_dir/p0_rt_tests.log"

python3 "$root/tests/decode_telemetry.py" "$fixture/asan/telemetry.bin" --csv "$output_dir/telemetry.csv" | tee "$output_dir/decode.log"
grep -Fxq 'ticks=100 drops=0' "$output_dir/decode.log"
grep -Fxq 'center:90 error:+10 pid:5.5 pulse:1594 run:1 mode=OP full=123/0 low=0/0 ctrl=0/0 dir=-1/0 valid=0/1 ready=1/0 enc=0.00/0.00 ref=0.00/0.00 pwm_cmd=-250/0 raw=0.00/0.00 stall=1/0 dist=0.00/0.00 hold=1 slow=1 far=0 str=7/5/8 rej=0 obs=0 frows=0 fres=0.0 clr=0.0 k=0.00 raw_c=0.0 cor_c=0.0 out_c=0.0 f=7' "$output_dir/p0_rt_tests.log"
[[ "$(grep -c '^center:' "$output_dir/p0_rt_tests.log")" == 1 ]]
python3 - "$output_dir/telemetry.csv" <<'PY'
import csv
import sys

with open(sys.argv[1], newline="", encoding="utf-8") as source:
    rows = list(csv.DictReader(source))
assert len(rows) == 100
assert [int(row["tick_seq"]) for row in rows] == list(range(1, 101))
for row in rows:
    for name, expected in {
        "frame_id": 42, "center": 92.25, "error": 12.25, "pid_output": 12.25, "pulse": 1588,
        "dir_l": 0, "dir_r": 1, "encoder_flags": 15, "raw_l": 100, "raw_r": 100,
        "far_curve_error": 51, "flags": 9, "corridor_state": 0, "reject": 9, "obs_rows": 42, "far_rows": 10,
        "far_res": 92.75, "min_clr": 0.25, "slope": -0.5, "raw_center": 91.25,
        "target_col": 93.25, "out_center": 92.25, "fresh_cnt": 0, "held_cnt": 0, "off_cnt": 1,
    }.items():
        assert float(row[name]) == expected, (name, row[name], expected)
assert int(rows[0]["period_us"]) == 0 and int(rows[0]["exec_us"]) == 0
print("PASS: Python CSV field parity and exact 10 Hz legacy log format")
PY

if [[ "${RUN_TSAN:-0}" == 1 ]]; then
    mkdir "$fixture/tsan"
    "$compiler" "${args[@]}" -fsanitize=thread -o "$output_dir/p0_rt_tsan"
    TSAN_OPTIONS=halt_on_error=1 "$output_dir/p0_rt_tsan" "$fixture/tsan"
fi
