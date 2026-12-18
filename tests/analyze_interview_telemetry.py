#!/usr/bin/env python3
"""Export auditable time-series columns and period summaries from AICRTEL1."""

import argparse
import csv
import json
import math
from pathlib import Path
import struct


HEADER = struct.Struct("<8sIIQQ")
RECORD = struct.Struct("<QIIIffi6Iii4fii5fI6fd9B7x")
FIELDS = (
    "timestamp_us tick_seq period_us exec_us center pid_output pulse "
    "full_l full_r low_l low_r ctrl_l ctrl_r dir_l dir_r enc_l enc_r ref_l ref_r "
    "pwm_l pwm_r raw_l raw_r dist_l dist_r far_curve_error frame_id far_res min_clr "
    "slope raw_center target_col out_center error flags corridor_state reject obs_rows "
    "far_rows fresh_cnt held_cnt off_cnt encoder_flags"
).split()
SELECTED = (
    "timestamp_us tick_seq period_us exec_us center ref_l ref_r enc_l enc_r "
    "pwm_l pwm_r pulse frame_id flags corridor_state"
).split()
DRIVE_FLAG = 1


def percentile(values, p):
    ordered = sorted(values)
    if not ordered:
        return None
    return ordered[max(0, math.ceil(len(ordered) * p / 100) - 1)]


def summarize(records):
    periods = [r["period_us"] for r in records if r["period_us"] > 0]
    executions = [r["exec_us"] for r in records]
    return {
        "records": len(records),
        "period_us": {
            "mean": round(sum(periods) / len(periods), 3) if periods else None,
            "p50": percentile(periods, 50),
            "p95": percentile(periods, 95),
            "p99": percentile(periods, 99),
            "max": max(periods) if periods else None,
        },
        "exec_us_previous_callback": {
            "mean": round(sum(executions) / len(executions), 3) if executions else None,
            "p95": percentile(executions, 95),
            "p99": percentile(executions, 99),
            "max": max(executions) if executions else None,
        },
    }


def read_records(path):
    with path.open("rb") as source:
        raw_header = source.read(HEADER.size)
        if len(raw_header) != HEADER.size:
            raise ValueError("truncated AICRTEL1 header")
        magic, version, record_size, drops, _ = HEADER.unpack(raw_header)
        if magic != b"AICRTEL1" or version != 1 or record_size != RECORD.size:
            raise ValueError(
                f"unsupported format: magic={magic!r}, version={version}, record_size={record_size}"
            )
        payload = source.read()
    if len(payload) % RECORD.size:
        raise ValueError(f"truncated record: payload has {len(payload) % RECORD.size} trailing bytes")

    records = []
    for offset in range(0, len(payload), RECORD.size):
        values = RECORD.unpack_from(payload, offset)
        record = dict(zip(FIELDS, values))
        records.append(record)
    return drops, records


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=Path, help="AICRTEL1 binary file")
    parser.add_argument("--csv", required=True, type=Path, help="time-series CSV output")
    parser.add_argument("--summary", required=True, type=Path, help="JSON summary output")
    args = parser.parse_args()
    if args.input.resolve() in (args.csv.resolve(), args.summary.resolve()):
        parser.error("output paths must not overwrite the input")
    if args.csv.resolve() == args.summary.resolve():
        parser.error("CSV and summary outputs must be different files")
    try:
        drops, records = read_records(args.input)
    except (OSError, ValueError) as exc:
        parser.exit(1, f"{parser.prog}: {exc}\n")

    drive = [r for r in records if r["flags"] & DRIVE_FLAG]
    with args.csv.open("w", encoding="utf-8", newline="") as output:
        writer = csv.DictWriter(output, fieldnames=SELECTED)
        writer.writeheader()
        writer.writerows({name: row[name] for name in SELECTED} for row in records)
    result = {
        "format": "AICRTEL1 v1",
        "record_size_bytes": RECORD.size,
        "telemetry_queue_drops": drops,
        "all_records": summarize(records),
        "drive_records": summarize(drive),
        "notes": [
            "period_us is measured start-to-start interval for this record.",
            "exec_us describes the previous control callback, not this record's aligned sample.",
            "drive_records are selected using TEL_DRIVE (flags bit 0); this is not a complete lap detector.",
            "PWM values are controller commands, not calibrated duty cycle or motor voltage.",
            "Speed fields are firmware encoder units, not SI speed unless separately calibrated.",
        ],
    }
    args.summary.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(json.dumps({k: result[k] for k in ("format", "record_size_bytes", "telemetry_queue_drops", "all_records", "drive_records")}, indent=2))


if __name__ == "__main__":
    main()
