#!/usr/bin/env bash
set -euo pipefail

tests_dir="$(cd "$(dirname "$0")" && pwd)"
source_dir="$(cd "${1:-$tests_dir/../firmware}" && pwd)"
build_dir="$(mktemp -d "${TMPDIR:-/tmp}/aicar-p0-vision.XXXXXXXX")"
binary="$build_dir/p0_vision_clean_tests.exe"
trap 'rm -f -- "$binary"; rmdir -- "$build_dir"' EXIT

flags=(-std=c++17 -O3 -Wall -Wextra -Werror -fno-math-errno -fno-trapping-math)
if [[ "${SANITIZE:-0}" == 1 ]]; then
    flags+=(-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
fi
"${CXX:-g++}" "${flags[@]}" -I"$source_dir/app/inc" \
    "$tests_dir/p0_vision_clean_tests.cpp" -o "$binary"
"$binary"

"${PYTHON:-python3}" - "$source_dir" <<'PY'
import re
import sys
from collections import defaultdict
from pathlib import Path


def require(condition, message):
    if not condition:
        sys.exit(f"FAIL: {message}")


root = Path(sys.argv[1])
cmake = (root / "CMakeLists.txt").read_text(encoding="utf-8")
for flag in ("highgui", "-ffast-math", "-mlsx", "-mlasx", "-march=la464"):
    require(flag not in cmake.lower(), f"forbidden CMake flag/component: {flag}")
require(not re.search(r"aux_source_directory\s*\(\s*ZF/", cmake), "ZF directory glob reintroduced")
match = re.search(r"\bset\s*\(\s*ZF_SRC\s+([^)]*)\)", cmake)
require(match is not None, "missing explicit ZF_SRC list")
entries = re.sub(r"#[^\n]*", "", match[1]).split()
require(entries and len(entries) == len(set(entries)), "empty or duplicate ZF_SRC entries")
listed = set(entries)
for entry in sorted(listed):
    require(re.fullmatch(r"ZF/(?:[\w.-]+/)+[\w.-]+\.cpp", entry) and (root / entry).is_file(),
            f"invalid or missing ZF_SRC file: {entry}")
require(re.search(r"add_executable\s*\([^)]*\$\{ZF_SRC\}[^)]*\)", cmake), "ZF_SRC not linked")
require(re.search(r"aux_source_directory\s*\(\s*app/src\s+SRC\s*\)", cmake) and
        re.search(r"add_executable\s*\([^)]*\$\{SRC\}[^)]*\)", cmake) and
        (root / "app/src/telemetry_ring.cpp").is_file(), "telemetry_ring.cpp not picked up")

non_code = re.compile(r"""/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|^[ \t]*\#.*?$""",
                      re.MULTILINE | re.DOTALL)
token_pattern = re.compile(r"\b[A-Za-z_]\w*\b")
function_definition = re.compile(
    r"^(?!static\b|extern\b)(?:[\w:*&]+[ \t]+)*(?:(\w+)::~?)?([A-Za-z_]\w*)[ \t]*"
    r"\([^{};]*\)\s*\{", re.MULTILINE)
data_definition = re.compile(
    r"^(?!static\b|extern\b)(?:[\w:]+[ \t]+)+[ *&]*([A-Za-z_]\w*)(?:\[[^\]\n]*\])*"
    r"((?:[ \t]*,[ \t]*[A-Za-z_]\w*)*)\s*[=;]", re.MULTILINE)


def code(path):
    return non_code.sub(lambda match: " " + "\n" * match[0].count("\n"),
                        path.read_text(encoding="utf-8", errors="replace"))


providers = defaultdict(set)
zf_code = {}
for path in sorted((root / "ZF").rglob("*.cpp")):
    entry = path.relative_to(root).as_posix()
    text = zf_code[entry] = code(path)
    for owner, name in function_definition.findall(text):
        providers[owner or name].add(entry)
    for name, other_names in data_definition.findall(text):
        for symbol in [name, *token_pattern.findall(other_names)]:
            providers[symbol].add(entry)

app_driver = sorted(path for subsystem in ("app", "driver")
                    for path in (root / subsystem / "src").glob("*.cpp"))
require(app_driver and listed <= zf_code.keys(), "incomplete application or ZF inventory")
referenced = set()
needed = set()
pending = [(path.relative_to(root).as_posix(), code(path)) for path in app_driver]
while pending:
    consumer, text = pending.pop()
    tokens = set(token_pattern.findall(text))
    unknown = {token for token in tokens if token.startswith("zf_")} - providers.keys()
    require(not unknown, f"{consumer}: unresolved zf_* references: {sorted(unknown)}")
    for symbol in tokens & providers.keys():
        if consumer in providers[symbol]:
            continue
        referenced.add(symbol)
        for provider in providers[symbol] - needed:
            needed.add(provider)
            pending.append((provider, zf_code[provider]))

require(needed <= listed, f"missing providers in ZF_SRC: {sorted(needed - listed)}")
require(listed <= needed, f"unused ZF_SRC entries: {sorted(listed - needed)}")
print(f"PASS: CMake/ZF static audit ({len(app_driver)} app/driver files, {len(listed)} ZF sources, "
      f"0 unresolved ZF references, telemetry included, no forbidden flags/components)")
print("ZF references: " + ", ".join(sorted(referenced)))
PY
