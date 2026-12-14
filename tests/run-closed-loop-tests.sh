#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
source_dir="${1:-$root/firmware}"
output_dir="${2:-$root/build/tests/closed-loop}"
mkdir -p "$output_dir"
compiler="${CXX:-g++}"
args=(-std=c++17 -g -O1 -Wall -Wextra -Werror -pthread -fno-omit-frame-pointer -DCONTROL_OFFLINE_TEST
    -I"$source_dir/app/inc" -I"$source_dir/driver/inc"
    "$root/tests/closed_loop_tests.cpp"
    "$source_dir/app/src/control.cpp" "$source_dir/app/src/telemetry_ring.cpp" "$source_dir/driver/src/protocol.cpp"
    "$source_dir/driver/src/encoder_driver.cpp" "$source_dir/driver/src/encoder.cpp"
    "$source_dir/driver/src/gpio.cpp"
    -Wl,--wrap=_Z9Gpio_InitP4Gpioi -Wl,--wrap=_Z17Gpio_SetDirectionP4GpioPKc -Wl,--wrap=_Z10Gpio_CloseP4Gpio)
"$compiler" "${args[@]}" -fsanitize=address,undefined,float-cast-overflow -fno-sanitize-recover=all \
    -o "$output_dir/closed_loop_tests"
ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 "$output_dir/closed_loop_tests"
if [[ "${RUN_TSAN:-0}" == 1 ]]; then
    "$compiler" "${args[@]}" -fsanitize=thread -o "$output_dir/closed_loop_tsan"
    TSAN_OPTIONS=halt_on_error=1 "$output_dir/closed_loop_tsan"
fi
