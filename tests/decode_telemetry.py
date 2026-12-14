#!/usr/bin/env python3
import argparse
import csv
import math
from pathlib import Path
import struct


HEADER = struct.Struct("<8sIIQQ")
RECORD = struct.Struct("<QIIIffi6Iii4fii5fI6fd9B7x")
FIELDS = (
    "timestamp_us tick_seq period_us exec_us center pid_output pulse "
    "full_l full_r low_l low_r ctrl_l ctrl_r dir_l dir_r enc_l enc_r ref_l ref_r pwm_l pwm_r "
    "raw_l raw_r dist_l dist_r far_curve_error frame_id "
    "far_res min_clr slope raw_center target_col out_center error "
    "flags corridor_state reject obs_rows far_rows fresh_cnt held_cnt off_cnt encoder_flags"
).split()


def read_header(source):
    raw = source.read(HEADER.size)
    if len(raw) != HEADER.size:
        raise ValueError("truncated telemetry header")
    magic, version, record_size, drops, _ = HEADER.unpack(raw)
    if magic != b"AICRTEL1" or version != 1 or record_size != RECORD.size:
        raise ValueError(f"unsupported telemetry header: {magic!r}, version={version}, record_size={record_size}")
    return drops


def summarize(values, percentiles):
    if not values:
        return "no samples"
    values.sort()
    quantiles = " ".join(f"p{p}={values[math.ceil(len(values) * p / 100) - 1]}" for p in percentiles)
    return f"mean={sum(values) / len(values):.2f} {quantiles} max={values[-1]}"


def decode(source, writer):
    periods, executions = [], []
    ticks = 0
    for record in iter(lambda: source.read(RECORD.size), b""):
        if len(record) != RECORD.size:
            raise ValueError(f"truncated telemetry record after {ticks} complete records")
        values = RECORD.unpack(record)
        if values[2]:
            periods.append(values[2])
        if values[3] or ticks:
            executions.append(values[3])
        if writer is not None:
            writer.writerow(values)
        ticks += 1
    return ticks, periods, executions


def main():
    parser = argparse.ArgumentParser(description="Decode the little-endian AICRTEL1 control log.")
    parser.add_argument("path", nargs="?", type=Path, default=Path("/tmp/aicar_telemetry.bin"))
    parser.add_argument("--csv", type=Path, help="export all record fields to this file")
    args = parser.parse_args()
    try:
        with args.path.open("rb") as source:
            drops = read_header(source)
            if args.csv is not None:
                if args.csv.exists() and args.csv.samefile(args.path):
                    raise ValueError("CSV output must not overwrite the input")
                with args.csv.open("w", encoding="utf-8", newline="") as output:
                    writer = csv.writer(output)
                    writer.writerow(FIELDS)
                    ticks, periods, executions = decode(source, writer)
            else:
                ticks, periods, executions = decode(source, None)
    except (OSError, ValueError) as exc:
        parser.exit(1, f"{parser.prog}: {exc}\n")

    print(f"ticks={ticks} drops={drops}")
    print(f"period_us {summarize(periods, (50, 95, 99))}")
    print(f"exec_us {summarize(executions, (95,))}")


if __name__ == "__main__":
    main()
