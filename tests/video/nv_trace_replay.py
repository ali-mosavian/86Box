#!/usr/bin/env python3
"""Replay an NVIDIA device recording and check every digest.

Record a workload by running any NVIDIA VM, probe or guest with
NV_TRACE_RECORD=<prefix>. Replay it with the same board and machine:

    nv_trace_replay.py --emulator 86Box-headless --roms roms \\
        --config <vm>/86box.cfg --recording <prefix>

The replay copies the [Machine] and [Video] sections of the recorded VM's
configuration, attaches no disks, and feeds the recording to the device
without running the guest. It passes when every VRAM and system-memory
digest matches, and reports the host time the replay took.

With --frames DIR the replay goes on past a digest that does not match and
writes what it shows into DIR as PNG images, NNNNN-scanout.png and
NNNNN-target.png for digest NNNNN: the frame scanout shows and the color
surface 3D drew to last. --frames-at OTHER also writes them at the digests
OTHER holds images of, as a replay on another emulator wrote them, so the
two can be compared frame by frame.

--rebaseline writes the recording's device stream anew: its DMA reads as
recorded and the digests this emulator takes. The old stream is kept as
<prefix>.device.gz.orig.
"""
import argparse
import configparser
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

SECTIONS = ("Machine", "Video")


def replay_config(recorded: Path) -> str:
    parser = configparser.ConfigParser(interpolation=None, strict=False)
    parser.optionxform = str
    parser.read(recorded)
    lines = ["[General]", "confirm_exit = 0"]
    for section in SECTIONS:
        if not parser.has_section(section):
            raise SystemExit(f"{recorded} has no [{section}] section")
        lines.append(f"[{section}]")
        lines += [f"{key} = {value}" for key, value in parser.items(section)]
    lines += ["[Floppy and CD-ROM drives]", "fdd_01_type = none", "fdd_02_type = none", ""]
    return "\n".join(lines)


def ppm_to_png(ppm: Path) -> None:
    """Rewrites a binary PPM image as a PNG beside it."""
    data = ppm.read_bytes()
    fields = data.split(maxsplit=4)
    width, height = int(fields[1]), int(fields[2])
    pixels = fields[4][: width * height * 3]
    rows = b"".join(b"\0" + pixels[y * width * 3:(y + 1) * width * 3] for y in range(height))

    def chunk(kind: bytes, body: bytes) -> bytes:
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))

    png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
           chunk(b"IDAT", zlib.compress(rows, 6)) + chunk(b"IEND", b""))
    ppm.with_suffix(".png").write_bytes(png)
    ppm.unlink()


def frame_digests(directory: Path) -> str:
    """The digests a --frames directory holds images of, as NV_TRACE_FRAMES_AT lists them."""
    numbers = {int(path.name.split("-")[0]) for path in directory.glob("*.png") if path.name[:5].isdigit()}
    return ",".join(str(number) for number in sorted(numbers))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--emulator", type=Path, required=True)
    parser.add_argument("--roms", type=Path, required=True)
    parser.add_argument("--config", type=Path, required=True, help="86box.cfg of the recorded VM")
    parser.add_argument("--recording", type=Path, required=True, help="NV_TRACE_RECORD prefix")
    parser.add_argument("--timeout", type=float, default=3600.0)
    parser.add_argument("--frames", type=Path, help="write the frames of digests that differ here, and go on")
    parser.add_argument("--frames-at", type=Path, help="with --frames, also at the digests this directory has")
    parser.add_argument("--rebaseline", action="store_true", help="write the digests anew from this emulator")
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix="nv-replay-") as directory:
        root = Path(directory)
        (root / "86box.cfg").write_text(replay_config(args.config))
        log_path = root / "replay.log"
        environment = dict(os.environ, NV_TRACE_REPLAY=str(args.recording.resolve()))
        environment.pop("NV_TRACE_RECORD", None)
        if args.frames:
            args.frames.mkdir(parents=True, exist_ok=True)
            environment["NV_TRACE_FRAMES"] = str(args.frames.resolve())
            if args.frames_at:
                environment["NV_TRACE_FRAMES_AT"] = frame_digests(args.frames_at)
        if args.rebaseline:
            environment["NV_TRACE_REBASELINE"] = str(root / "rebaselined")
        command = [str(args.emulator.resolve()), "--vm", str(root), "--roms", str(args.roms.resolve()),
                   "--socket", str(root / "control.sock"), "--unthrottled"]
        with log_path.open("wb") as log:
            try:
                code = subprocess.run(command, stdout=log, stderr=log, env=environment,
                                      timeout=args.timeout).returncode
            except subprocess.TimeoutExpired:
                raise SystemExit(f"FAIL: replay did not finish within {args.timeout:.0f} s")
        output = log_path.read_text(errors="replace")
        passed = re.findall(r"^NV TRACE (?:PASS|FAIL).*$", output, re.M)
        rebaselined = root / "rebaselined.device.gz"
        if (args.rebaseline and passed and passed[-1].startswith("NV TRACE PASS") and code == 0 and
                rebaselined.exists() and rebaselined.stat().st_size):
            device = Path(f"{args.recording}.device.gz")
            shutil.copy2(device, Path(f"{device}.orig"))
            shutil.move(str(rebaselined), device)
            print(f"NV TRACE REBASELINED: {device}")

    if args.frames:
        for ppm in sorted(args.frames.glob("*.ppm")):
            ppm_to_png(ppm)
    verdicts = re.findall(r"^NV TRACE (?:PASS|FAIL).*$", output, re.M)
    for line in re.findall(r"^NV TRACE .*$", output, re.M):
        print(line)
    if not verdicts:
        print(output[-2000:], file=sys.stderr)
        raise SystemExit(f"FAIL: the replay reported no verdict (exit code {code})")
    return 0 if verdicts[-1].startswith("NV TRACE PASS") and code == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
