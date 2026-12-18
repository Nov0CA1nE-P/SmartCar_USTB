#!/usr/bin/env python3
"""Build the small public-safe telemetry derivative used by the deck."""
import csv
import json
from pathlib import Path

source = Path(__file__).parents[2] / "build-p1c650-full.csv"
target = Path(__file__).with_name("evidence.json")
rows = list(csv.DictReader(source.open(encoding="utf-8")))
drive = [row for row in rows if any(float(row[key]) != 0 for key in ("ref_l", "ref_r", "pwm_l", "pwm_r"))]
sample_count = 240
indices = [round(i * (len(drive) - 1) / (sample_count - 1)) for i in range(sample_count)]
fields = ("timestamp_us", "ref_l", "ref_r", "enc_l", "enc_r", "pwm_l", "pwm_r", "pulse", "center", "period_us", "exec_us", "corridor_state")
samples = []
for index in indices:
    row = drive[index]
    sample = {}
    for field in fields:
        value = float(row[field])
        sample[field] = round(value, 2) if field in {"enc_l", "enc_r"} else int(value)
    samples.append(sample)
out = {"source":"docs/logs/p1c-650-full-20261208/aicar_telemetry.bin","format":"AICRTEL1 v1","record_size_bytes":160,"queue_drops":0,"records_total":75038,"drive_records":4565,"period_us":{"mean":5000.771,"p50":4999,"p95":5033,"p99":5062,"max":5237},"exec_us_previous_callback":{"mean":57.731,"p95":112,"p99":139,"max":225},"samples":samples,"notes":["Derived from the local Windows archive and re-parsed with tests/analyze_interview_telemetry.py.","period_us is the start-to-start control interval.","exec_us belongs to the previous callback.","PWM is a controller command and encoder speed is firmware units.","TEL_DRIVE selection is not a lap detector."]}
target.write_text(json.dumps(out, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
print(f"wrote {len(samples)} public-safe samples to {target}")
