#!/usr/bin/env python3
"""Run a guest workload on an NVIDIA VM to record it or to benchmark it.

The VM is copied first, so its disk stays as it was. The workload is a
batch file put in the copy's Windows StartUp folder (FAT through mtools,
NTFS through ntfs-3g), so it starts by itself after boot and takes no
keystrokes; other StartUp batch files on the copy are disabled. The run
lasts a fixed emulated time, so each run feeds the guest the same inputs.

    nv_workload.py --emulator 86Box-headless --roms roms --vm <vm> \\
        --workload quake --record <prefix>
    nv_workload.py --emulator old/86Box-headless --emulator new/86Box-headless \\
        --roms roms --vm <vm> --workload quake --runs 5

A benchmark reports how many emulated seconds ran per host second (higher
is faster): the median of the runs and their spread for each emulator. With
two emulators the runs alternate between them, so host load affects both
alike, and the ratio of their medians is reported. Quake III always runs
the "four" timedemo, quits when it ends, and its logged timedemo result is
reported with each run.
"""
import argparse
import json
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
from hl86 import Client  # noqa: E402

SECTOR = 512
NTFS_TYPES = {"7"}
STARTUP = {
    "fat": "WINDOWS/Start Menu/Programs/StartUp",
    "ntfs": "Documents and Settings/All Users/Start Menu/Programs/Startup",
}
QUAKE_DIRECTORIES = ("QUAKE3", "XPBENCH/QUAKE3")
QUAKE_ARGUMENTS = ("+set logfile 2 +set r_mode 3 +set r_glDriver opengl32 +set timedemo 1 "
                   "+set nextdemo quit +demo four")


class FatVolume:
    """The first partition of a disk image, through mtools."""

    kind = "fat"

    def __init__(self, image: Path, start: int, size: int, work: Path) -> None:
        self.target = f"{image}@@{start * SECTOR}"
        self.environment = dict(os.environ, MTOOLS_SKIP_CHECK="1")

    def _run(self, *command: str, data: bytes | None = None) -> subprocess.CompletedProcess:
        return subprocess.run([command[0], "-i", self.target, *command[1:]], input=data,
                              env=self.environment, capture_output=True)

    def names(self, directory: str) -> list[str]:
        listing = self._run("mdir", "-b", f"::{directory}")
        return [Path(line).name for line in listing.stdout.decode(errors="replace").splitlines() if line.strip()]

    def read(self, path: str) -> bytes:
        return self._run("mtype", f"::{path}").stdout

    def write(self, path: str, data: bytes) -> None:
        with tempfile.NamedTemporaryFile() as source:
            source.write(data)
            source.flush()
            self._run("mcopy", "-o", source.name, f"::{path}").check_returncode()

    def close(self) -> None:
        pass


class NtfsVolume:
    """The first partition of a disk image, copied out for ntfs-3g and written back on close."""

    kind = "ntfs"

    def __init__(self, image: Path, start: int, size: int, work: Path) -> None:
        self.image, self.offset, self.length = image, start * SECTOR, size * SECTOR
        self.partition = work / "partition.img"
        self.dirty = False
        self._copy(self.image, self.partition, f"skip={self.offset}", "iflag=skip_bytes,count_bytes",
                   f"count={self.length}")

    @staticmethod
    def _copy(source: Path, destination: Path, *options: str) -> None:
        subprocess.run(["dd", f"if={source}", f"of={destination}", "bs=4M", "conv=sparse,notrunc",
                        "status=none", *options], check=True)

    def names(self, directory: str) -> list[str]:
        listing = subprocess.run(["ntfsls", "-f", "-p", f"/{directory}", str(self.partition)], capture_output=True)
        return [name for name in listing.stdout.decode(errors="replace").splitlines() if name not in (".", "..")]

    def read(self, path: str) -> bytes:
        return subprocess.run(["ntfscat", "-f", str(self.partition), f"/{path}"], capture_output=True).stdout

    def write(self, path: str, data: bytes) -> None:
        with tempfile.NamedTemporaryFile() as source:
            source.write(data)
            source.flush()
            subprocess.run(["ntfscp", "-f", str(self.partition), source.name, f"/{path}"], check=True,
                           capture_output=True)
        self.dirty = True

    def close(self) -> None:
        if self.dirty:
            self._copy(self.partition, self.image, f"seek={self.offset}", "oflag=seek_bytes")
        self.partition.unlink(missing_ok=True)


def open_volume(image: Path, work: Path):
    table = json.loads(subprocess.run(["/usr/sbin/sfdisk", "-J", str(image)], capture_output=True,
                                      check=True).stdout)["partitiontable"]
    partition = table["partitions"][0]
    volume = NtfsVolume if partition["type"].lower() in NTFS_TYPES else FatVolume
    return volume(image, partition["start"], partition["size"], work)


def find(volume, directory: str, name: str) -> str | None:
    """The path of `name` in `directory`, matched case-insensitively, or None."""
    for entry in volume.names(directory):
        if entry.casefold() == name.casefold():
            return f"{directory}/{entry}"
    return None


def quake_directory(volume) -> str:
    for directory in QUAKE_DIRECTORIES:
        if find(volume, directory, "quake3.exe"):
            return directory
    raise SystemExit(f"FAIL: no Quake III in {', '.join(QUAKE_DIRECTORIES)}")


def prepare(volume, workload: str) -> str | None:
    """Puts the workload in StartUp; returns the Quake III console log path, if any."""
    startup = STARTUP[volume.kind]
    for name in volume.names(startup):
        if name.upper().endswith(".BAT"):
            volume.write(f"{startup}/{name}", b"@ECHO OFF\r\n")
    log = None
    if workload == "quake":
        directory = quake_directory(volume)
        lines = ["C:", "CD \\" + directory.replace("/", "\\"), f"QUAKE3.EXE {QUAKE_ARGUMENTS}"]
        baseq3 = find(volume, directory, "baseq3") or f"{directory}/baseq3"
        log = find(volume, baseq3, "qconsole.log") or f"{baseq3}/qconsole.log"
        volume.write(log, b"")  # a result may only come from this run
    else:
        lines = [r"START /MAX C:\WINDOWS\EXPLORER.EXE /n,/e,C:\WINDOWS"]
    volume.write(f"{startup}/NVWORK.BAT", "\r\n".join(["@ECHO OFF", *lines, ""]).encode())
    return log


def timedemo_result(volume, log: str) -> str:
    """The timedemo line Quake III logs, such as "1260 frames, 26.4 seconds: 47.7 fps"."""
    console = volume.read(log).decode(errors="replace")
    results = re.findall(r"\d+ frames,? [\d.]+ seconds:? [\d.]+ fps", console)
    if not results:
        raise SystemExit(f"FAIL: the Quake III console log has no timedemo result:\n{console[-1500:]}")
    return results[-1]


def run_once(args, index: int, run: int) -> dict:
    emulator = args.emulator[index]
    # Unix socket paths are short, so the socket lives apart from the VM copy.
    with tempfile.TemporaryDirectory(prefix="nv-workload-", dir=args.scratch) as directory, \
            tempfile.TemporaryDirectory(prefix="nvw-") as sockets:
        root = Path(directory)
        vm = root / "vm"
        vm.mkdir()
        for item in args.vm.iterdir():
            if item.is_dir():
                shutil.copytree(item, vm / item.name)
            else:
                subprocess.run(["cp", "--sparse=always", str(item), str(vm / item.name)], check=True)
        volume = open_volume(vm / "c.img", root)
        log = prepare(volume, args.workload)
        volume.close()

        socket = Path(sockets) / "control.sock"
        environment = dict(os.environ)
        if args.backend:
            environment["NV15_GFX3D"] = args.backend
        if args.record:
            environment["NV_TRACE_RECORD"] = str(args.record.resolve())
        command = [str(emulator.resolve()), "--vm", str(vm), "--roms", str(args.roms.resolve()),
                   "--socket", str(socket), "--unthrottled"]
        with (root / "console.log").open("wb") as console, \
                subprocess.Popen(command, stdout=console, stderr=console, env=environment) as process:
            deadline = time.monotonic() + 30
            while not socket.exists():
                if process.poll() is not None or time.monotonic() > deadline:
                    console.flush()
                    tail = (root / "console.log").read_text(errors="replace")[-2000:]
                    raise SystemExit(f"FAIL: the emulator did not open its control socket\n{tail}")
                time.sleep(0.05)
            with Client(socket, timeout=max(600.0, args.duration_ms / 100)) as guest:
                started = time.monotonic()
                guest.sleep(args.duration_ms)
                elapsed = time.monotonic() - started
                frame = args.output / f"{args.workload}-emulator{index}-run{run}.png"
                guest.screenshot(frame)
                guest.quit()
            process.wait(timeout=120)
        score = ""
        if log:
            volume = open_volume(vm / "c.img", root)
            score = timedemo_result(volume, log)
            volume.close()
    return {"speed": args.duration_ms / 1000 / elapsed, "wall": elapsed, "frame": frame, "score": score}


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--emulator", type=Path, action="append", required=True,
                        help="86Box-headless binary; give two to compare them in alternating runs")
    parser.add_argument("--roms", type=Path, required=True)
    parser.add_argument("--vm", type=Path, required=True, help="VM directory; it is copied, never modified")
    parser.add_argument("--workload", choices=("desktop", "quake"), required=True)
    parser.add_argument("--record", type=Path, help="NV_TRACE_RECORD prefix (one run, one emulator)")
    parser.add_argument("--runs", type=int, default=1, help="runs per emulator")
    parser.add_argument("--backend", choices=("software", "vulkan", "opengl", "metal"))
    parser.add_argument("--duration-ms", type=int, default=210000,
                        help="emulated time from power-on to the end; enough to boot, run the whole timedemo, "
                             "quit and let Windows write its disk cache")
    parser.add_argument("--output", type=Path, default=Path("."), help="directory for final-frame screenshots")
    parser.add_argument("--scratch", type=Path, help="directory for the VM copies (default: system temp)")
    args = parser.parse_args()
    if len(args.emulator) > 2:
        parser.error("compare at most two emulators")
    if args.record and (args.runs != 1 or len(args.emulator) != 1):
        parser.error("--record takes a single run of one emulator")
    args.output.mkdir(parents=True, exist_ok=True)

    results = {emulator: [] for emulator in args.emulator}
    for run in range(args.runs):
        for index, emulator in enumerate(args.emulator):
            result = run_once(args, index, run)
            results[emulator].append(result)
            score = f"; timedemo {result['score']}" if result["score"] else ""
            print(f"{emulator} run {run}: {result['speed']:.4f} emulated s per host s over {result['wall']:.1f} s"
                  f"{score}; {result['frame']}", flush=True)
    medians = []
    for emulator, runs in results.items():
        speeds = [result["speed"] for result in runs]
        median = statistics.median(speeds)
        spread = (max(speeds) - min(speeds)) / median * 100 if len(speeds) > 1 else 0.0
        medians.append(median)
        print(f"{args.workload} on {emulator}: median {median:.4f} emulated s per host s, spread {spread:.1f}% "
              f"over {len(speeds)} runs")
    if len(medians) == 2:
        print(f"{args.workload}: second emulator runs at {medians[1] / medians[0]:.3f}x the first")
    return 0


if __name__ == "__main__":
    sys.exit(main())
