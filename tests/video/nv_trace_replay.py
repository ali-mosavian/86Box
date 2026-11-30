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
"""
import argparse
import configparser
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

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


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--emulator", type=Path, required=True)
    parser.add_argument("--roms", type=Path, required=True)
    parser.add_argument("--config", type=Path, required=True, help="86box.cfg of the recorded VM")
    parser.add_argument("--recording", type=Path, required=True, help="NV_TRACE_RECORD prefix")
    parser.add_argument("--timeout", type=float, default=3600.0)
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix="nv-replay-") as directory:
        root = Path(directory)
        (root / "86box.cfg").write_text(replay_config(args.config))
        log_path = root / "replay.log"
        environment = dict(os.environ, NV_TRACE_REPLAY=str(args.recording.resolve()))
        environment.pop("NV_TRACE_RECORD", None)
        command = [str(args.emulator.resolve()), "--vm", str(root), "--roms", str(args.roms.resolve()),
                   "--socket", str(root / "control.sock"), "--unthrottled"]
        with log_path.open("wb") as log:
            try:
                code = subprocess.run(command, stdout=log, stderr=log, env=environment,
                                      timeout=args.timeout).returncode
            except subprocess.TimeoutExpired:
                raise SystemExit(f"FAIL: replay did not finish within {args.timeout:.0f} s")
        output = log_path.read_text(errors="replace")

    verdicts = re.findall(r"^NV TRACE (?:PASS|FAIL).*$", output, re.M)
    for line in re.findall(r"^NV TRACE .*$", output, re.M):
        print(line)
    if not verdicts:
        print(output[-2000:], file=sys.stderr)
        raise SystemExit(f"FAIL: the replay reported no verdict (exit code {code})")
    return 0 if verdicts[-1].startswith("NV TRACE PASS") and code == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
