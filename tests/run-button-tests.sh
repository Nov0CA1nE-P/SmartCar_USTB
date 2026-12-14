#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
source_dir="${1:-$root/firmware}"
output_dir="${2:-$root/build/tests/button}"
mkdir -p "$output_dir"
g++ -std=c++17 -g -O1 -Wall -Wextra -Werror -pthread \
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all \
    -I"$source_dir/app/inc" "$root/tests/start_button_tests.cpp" \
    -o "$output_dir/start_button_tests"
ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 "$output_dir/start_button_tests"
if [[ -f "$(g++ -print-file-name=libtsan_preinit.o)" ]]; then
    g++ -std=c++17 -g -O1 -Wall -Wextra -Werror -pthread -fsanitize=thread \
        -I"$source_dir/app/inc" "$root/tests/start_button_tests.cpp" \
        -o "$output_dir/start_button_tsan"
    TSAN_OPTIONS=halt_on_error=1 "$output_dir/start_button_tsan"
else
    echo "SKIP: ThreadSanitizer runtime is not installed; concurrency cases above ran under ASan/UBSan."
fi
