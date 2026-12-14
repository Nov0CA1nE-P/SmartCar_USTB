#!/usr/bin/env python3
"""Inspect or export AICRROI1 raw 160x97 grayscale ROI recordings."""

import argparse
from pathlib import Path
import struct
import sys

FILE_MAGIC = b"AICRROI1"
FILE_HEADER_FMT = "<8sIHHIIQ"
FRAME_HEADER_FMT = "<QIBBBBffhhhH"
FILE_HEADER_SIZE = struct.calcsize(FILE_HEADER_FMT)
FRAME_HEADER_SIZE = struct.calcsize(FRAME_HEADER_FMT)

FLAG_ZEBRA = 1 << 0
FLAG_RING = 1 << 1
FLAG_OBSTACLE = 1 << 2
FLAG_CORRIDOR = 1 << 3
FLAG_VALID = 1 << 4


def inspect_recording(path: Path, export_dir: Path | None, start: int, count: int) -> int:
    data = path.read_bytes()
    if len(data) < FILE_HEADER_SIZE:
        raise ValueError(f"File too small for RoiFileHeader: {len(data)} bytes")

    magic, version, width, height, frame_hdr_sz, pixel_bytes, drops = struct.unpack_from(
        FILE_HEADER_FMT, data, 0
    )
    if magic != FILE_MAGIC:
        raise ValueError(f"Invalid magic: {magic!r}")
    if version != 1 or frame_hdr_sz != FRAME_HEADER_SIZE:
        raise ValueError(f"Unsupported version/header size: v={version}, hdr={frame_hdr_sz}")
    if pixel_bytes != width * height:
        raise ValueError(f"Pixel byte mismatch: {pixel_bytes} != {width}*{height}")

    record_size = frame_hdr_sz + pixel_bytes
    payload_bytes = len(data) - FILE_HEADER_SIZE
    if payload_bytes % record_size != 0:
        raise ValueError(
            f"Truncated trailing bytes: payload={payload_bytes}, record_size={record_size}"
        )
    total_frames = payload_bytes // record_size

    first_ts = None
    last_ts = None
    ring_frames = 0
    zebra_frames = 0
    corridor_frames = 0

    if export_dir is not None:
        export_dir.mkdir(parents=True, exist_ok=True)

    for idx in range(total_frames):
        offset = FILE_HEADER_SIZE + idx * record_size
        (
            ts_us,
            frame_id,
            bin_th,
            cor_state,
            cor_reject,
            flags,
            center_f,
            far_err,
            ring_row,
            ring_col,
            zebra_near,
            _reserved,
        ) = struct.unpack_from(FRAME_HEADER_FMT, data, offset)

        if first_ts is None:
            first_ts = ts_us
        last_ts = ts_us
        if flags & FLAG_RING:
            ring_frames += 1
        if flags & FLAG_ZEBRA:
            zebra_frames += 1
        if flags & FLAG_CORRIDOR:
            corridor_frames += 1

        if export_dir is not None and idx >= start and (count <= 0 or idx < start + count):
            pixels = data[offset + frame_hdr_sz : offset + record_size]
            pgm_path = export_dir / f"frame_{idx:05d}_id{frame_id}.pgm"
            header = (
                f"P5\n# ts_us={ts_us} th={bin_th} center={center_f:.2f} "
                f"cor={cor_state}/{cor_reject} ring=({ring_row},{ring_col}) znear={zebra_near}\n"
                f"{width} {height}\n255\n"
            ).encode("ascii")
            pgm_path.write_bytes(header + pixels)

    duration_s = ((last_ts - first_ts) / 1e6) if (total_frames >= 2 and last_ts >= first_ts) else 0.0
    avg_fps = ((total_frames - 1) / duration_s) if duration_s > 0.0 else 0.0

    print(
        f"frames={total_frames} drops={drops} size={width}x{height} "
        f"duration_s={duration_s:.3f} avg_fps={avg_fps:.2f} "
        f"ring_frames={ring_frames} zebra_frames={zebra_frames} corridor_frames={corridor_frames}"
    )
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description="Inspect AICRROI1 raw ROI recordings.")
    parser.add_argument("recording", type=Path, help="Path to AICRROI1 binary file")
    parser.add_argument("--export-pgm", type=Path, default=None, help="Directory to export PGM frames")
    parser.add_argument("--start", type=int, default=0, help="First frame index to export")
    parser.add_argument("--count", type=int, default=0, help="Number of frames to export (0=all)")
    args = parser.parse_args()
    try:
        return inspect_recording(args.recording, args.export_pgm, args.start, args.count)
    except Exception as exc:  # noqa: BLE001
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
