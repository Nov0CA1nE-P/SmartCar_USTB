#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
source_dir="${1:-$root/firmware}"
output_dir="${2:-$root/build/tests/p1-ff-pi}"
mkdir -p "$output_dir"
compiler="${CXX:-g++}"

args=(-std=c++17 -g -O1 -Wall -Wextra -Werror -pthread -fno-omit-frame-pointer -DCONTROL_OFFLINE_TEST
    -I"$source_dir/app/inc" -I"$source_dir/driver/inc"
    "$root/tests/p1_ff_pi_tests.cpp"
    "$source_dir/app/src/control.cpp"
    "$source_dir/app/src/telemetry_ring.cpp"
    "$source_dir/driver/src/encoder_driver.cpp"
    "$source_dir/driver/src/protocol.cpp")

"$compiler" "${args[@]}" -fsanitize=address,undefined,float-cast-overflow -fno-sanitize-recover=all \
    -o "$output_dir/p1_ff_pi_tests"
ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 "$output_dir/p1_ff_pi_tests"
