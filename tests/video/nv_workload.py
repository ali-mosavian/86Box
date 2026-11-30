#!/usr/bin/env python3
"""Run a guest workload on an NVIDIA VM to record it or to benchmark it.

The VM is copied first, so its disk stays as it was. The workload is a
batch file put in the copy's Windows StartUp folder, so it starts by itself
after boot and takes no keystrokes. The run lasts a fixed emulated time, so
each run feeds the guest the same inputs.

    nv_workload.py --emulator 86Box-headless --roms roms --vm <vm> \\
        --workload quake --record <prefix>
    nv_workload.py --emulator 86Box-headless --roms roms --vm <vm> \\
        --workload quake --runs 5 --backend vulkan

A benchmark reports how many emulated seconds ran per host second over the
run (higher is faster), as the median of the runs with their spread. Quake
III always runs the "four" timedemo, quits when it ends, and its logged
timedemo result is reported with each run.
"""
import argparse
import os
from pathlib import Path
import re
import shutil
import statistics
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "src/headless"))
from hl86 import Client, dos_get, dos_put  # noqa: E402

MTOOLS_OFFSET = 32256

STARTUP = "WINDOWS/Start Menu/Programs/StartUp/NVWORK.BAT"
# Quake III always runs the "four" timedemo from its own directory, logs its
# console and quits.
WORKLOADS = {
    "desktop": [r"START /MAX C:\WINDOWS\EXPLORER.EXE /n,/e,C:\WINDOWS"],
    "quake": ["C:", r"CD \QUAKE3", r"QUAKE3.EXE +set logfile 2 +set r_mode 3 +set r_glDriver opengl32 "
              r"+set timedemo 1 +set nextdemo quit +demo four"],
}
QUAKE_LOG = "QUAKE3/BASEQ3/QCONSOLE.LOG"


def timedemo_result(disk: Path) -> str:
    """The timedemo line Quake III logs, such as "1260 frames, 26.4 seconds: 47.7 fps"."""
    console = dos_get(disk, QUAKE_LOG).decode(errors="replace")
    results = re.findall(r"\d+ frames,? [\d.]+ seconds:? [\d.]+ fps", console)
    if not results:
        raise SystemExit(f"FAIL: the Quake III console log has no timedemo result:\n{console[-1500:]}")
    return results[-1]


def run_once(args, run: int, record: Path | None) -> dict:
    # Unix socket paths are short, so the socket lives apart from the VM copy.
    with tempfile.TemporaryDirectory(prefix="nv-workload-", dir=args.scratch) as directory, \
            tempfile.TemporaryDirectory(prefix="nvw-") as sockets:
        root = Path(directory)
        vm = root / "vm"
        shutil.copytree(args.vm, vm, copy_function=shutil.copy2)
        batch = root / "NVWORK.BAT"
        batch.write_bytes("\r\n".join(["@ECHO OFF", *WORKLOADS[args.workload], ""]).encode())
        dos_put(vm / "c.img", batch, STARTUP)
        if args.workload == "quake":
            # A result may only come from this run.
            subprocess.run(["mdel", "-i", f"{vm / 'c.img'}@@{MTOOLS_OFFSET}", f"::{QUAKE_LOG}"],
                           env=dict(os.environ, MTOOLS_SKIP_CHECK="1"), capture_output=True)
        socket = Path(sockets) / "control.sock"
        environment = dict(os.environ)
        if args.backend:
            environment["NV15_GFX3D"] = args.backend
        if record:
            environment["NV_TRACE_RECORD"] = str(record.resolve())
        command = [str(args.emulator.resolve()), "--vm", str(vm), "--roms", str(args.roms.resolve()),
                   "--socket", str(socket), "--unthrottled"]
        with (root / "console.log").open("wb") as log, \
                subprocess.Popen(command, stdout=log, stderr=log, env=environment) as emulator:
            deadline = time.monotonic() + 30
            while not socket.exists():
                if emulator.poll() is not None or time.monotonic() > deadline:
                    log.flush()
                    tail = (root / "console.log").read_text(errors="replace")[-2000:]
                    raise SystemExit(f"FAIL: the emulator did not open its control socket\n{tail}")
                time.sleep(0.05)
            with Client(socket, timeout=max(600.0, args.duration_ms / 100)) as guest:
                started = time.monotonic()
                guest.sleep(args.duration_ms)
                elapsed = time.monotonic() - started
                frame = args.output / f"{args.workload}-run{run}.png"
                guest.screenshot(frame)
                guest.quit()
            emulator.wait(timeout=120)
        score = timedemo_result(vm / "c.img") if args.workload == "quake" else ""
    return {"speed": args.duration_ms / 1000 / elapsed, "wall": elapsed, "frame": frame, "score": score}


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--emulator", type=Path, required=True)
    parser.add_argument("--roms", type=Path, required=True)
    parser.add_argument("--vm", type=Path, required=True, help="VM directory; it is copied, never modified")
    parser.add_argument("--workload", choices=WORKLOADS, required=True)
    parser.add_argument("--record", type=Path, help="NV_TRACE_RECORD prefix (one run)")
    parser.add_argument("--runs", type=int, default=1)
    parser.add_argument("--backend", choices=("software", "vulkan", "opengl", "metal"))
    parser.add_argument("--duration-ms", type=int, default=210000,
                        help="emulated time from power-on to the end; enough to boot, run the whole timedemo, "
                             "quit and let Windows write its disk cache")
    parser.add_argument("--output", type=Path, default=Path("."), help="directory for final-frame screenshots")
    parser.add_argument("--scratch", type=Path, help="directory for the VM copies (default: system temp)")
    args = parser.parse_args()
    if args.record and args.runs != 1:
        parser.error("--record takes a single run")
    args.output.mkdir(parents=True, exist_ok=True)

    results = [run_once(args, run, args.record) for run in range(args.runs)]
    speeds = [result["speed"] for result in results]
    for run, result in enumerate(results):
        score = f"; timedemo {result['score']}" if result["score"] else ""
        print(f"run {run}: {result['speed']:.4f} emulated s per host s over {result['wall']:.1f} s{score}; "
              f"{result['frame']}")
    spread = (max(speeds) - min(speeds)) / statistics.median(speeds) * 100 if len(speeds) > 1 else 0.0
    print(f"{args.workload}: median {statistics.median(speeds):.4f} emulated s per host s, spread {spread:.1f}% "
          f"over {len(speeds)} runs")
    return 0


if __name__ == "__main__":
    sys.exit(main())
